#Requires -Version 5.1
[CmdletBinding(DefaultParameterSetName = 'WorkingTree')]
param(
    [Parameter(Mandatory, ParameterSetName = 'Staged')][switch]$Staged,
    [Parameter(Mandatory, ParameterSetName = 'PrePush')][switch]$PrePush
)

$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
$allowlist = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
$utf8 = [Text.UTF8Encoding]::new($false, $true)
$oid = '[0-9a-f]{40}(?:[0-9a-f]{24})?'
$maximumFileSize = 100MB
$gitEmailSuffix = '@users.noreply.github.com'
$localRuleFile = Join-Path $project '.publish-private-patterns'
$localPatterns = if (Test-Path -LiteralPath $localRuleFile -PathType Leaf) {
    Get-Content -LiteralPath $localRuleFile -Encoding UTF8 | Where-Object { $_.Trim() }
}
$privacyPatterns = [ordered]@{
    'local absolute path' = '(?<![\w])[a-z]:[\\/]|/(?:Users|home)/[A-Za-z0-9_.-]+[\\/]|(?<![\w}\\])\\\\[A-Z0-9_.-]+\\+[A-Z0-9$_.-]+'
    'GitHub credential' = '\b(?:github_pat_[A-Za-z0-9_]{22,}|gh[pousr]_[A-Za-z0-9]{24,})\b'
    'other service credential' = '\b(?:AKIA|ASIA)[A-Z0-9]{16}\b|\bxox[baprs]-[A-Za-z0-9-]{15,}\b|\bAIza[A-Za-z0-9_-]{35}\b|\bsk-(?:proj-)?[A-Za-z0-9_-]{20,}\b'
    'private key' = '-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY-----'
    'credential in URL' = '(?i)https?://[^\s/@:]+:[^\s/@]+@'
    'credential in a setting' = '(?im)^\s*(?:["'']?)(?:password|passwd|client_secret|api_key|access_token)(?:["'']?)\s*[:=]\s*["''][^"''\r\n]{8,}'
}

foreach ($path in Get-Content -LiteralPath (Join-Path $PSScriptRoot 'publish-files.txt')) {
    if ($path -cnotmatch '^[A-Za-z0-9_./-]+$' -or $path.StartsWith('/') -or $path.Contains('//') -or
        $path -match '(?:^|/)\.{1,2}(?:/|$)|^(?:artifacts|backups|\.reference|\.git)(?:/|$)|^assets/items\.tsv$|^VALIDATION\.md$|^\.publish-private-patterns$' -or
        $path -match '(?:^|/)\.env(?:\.|$)|\.(?:exe|dll|pdb|sl2|log|dmp|lnk|zip|7z|key|pem|p12|pfx)$') {
        throw 'The publication allowlist contains an unsafe path.'
    }
    if (!$allowlist.Add($path)) { throw 'The publication allowlist contains a duplicate path.' }
}
if (!$allowlist.Count) { throw 'The publication allowlist is empty.' }

function Assert-PrivacyText([string]$Text, [string]$Label) {
    foreach ($rule in $privacyPatterns.Keys) {
        if ($Text -match $privacyPatterns[$rule]) { throw "Publication check: $rule found in $Label." }
    }
    foreach ($pattern in $localPatterns) {
        if ($Text -match $pattern) { throw "Publication check: a local privacy rule matched in $Label." }
    }
    foreach ($email in [regex]::Matches($Text, '[A-Z0-9._%+-]+@[A-Z0-9.-]+\.[A-Z]{2,}', 'IgnoreCase')) {
        if (!$email.Value.EndsWith($gitEmailSuffix, [StringComparison]::OrdinalIgnoreCase)) {
            throw "Publication check: email address requires review in $Label."
        }
    }
}

function Test-DocumentationJpeg([byte[]]$Bytes) {
    if ($Bytes.Length -lt 20 -or $Bytes[0] -ne 255 -or $Bytes[1] -ne 216) { return $false }
    for ($offset = 2; $offset + 4 -lt $Bytes.Length; $offset += 2 + $length) {
        if ($Bytes[$offset] -ne 255) { return $false }
        $marker = $Bytes[$offset + 1]
        $length = $Bytes[$offset + 2] * 256 + $Bytes[$offset + 3]
        if ($length -lt 2 -or $offset + 2 + $length -gt $Bytes.Length) { return $false }
        if ($marker -eq 224) {
            if ($length -ne 16 -or [Text.Encoding]::ASCII.GetString($Bytes, $offset + 4, 5) -cne ('JFIF' + [char]0) -or
                $Bytes[$offset + 16] -or $Bytes[$offset + 17]) { return $false }
        } elseif ($marker -eq 218) {
            $next = $offset + 2 + $length
            while (($next = [Array]::IndexOf($Bytes, [byte]255, $next)) -ge 0 -and $next + 1 -lt $Bytes.Length) {
                $after = $Bytes[$next + 1]
                if ($after -eq 217) { return ($next + 2 -eq $Bytes.Length) }
                if ($after -ne 0 -and ($after -lt 208 -or $after -gt 215)) { return $false }
                $next += 2
            }
            return $false
        } elseif ($marker -notin 192, 196, 219, 221) { return $false }
    }
    return $false
}

function Assert-PublicFile([string]$Path, [byte[]]$Bytes) {
    if ($Path -cmatch '^docs/images/(?:attributes|collections|combat|inventory|items|resources)-(?:en|zh-CN)\.jpg$') {
        if (!(Test-DocumentationJpeg $Bytes)) { throw "Publication check: unexpected JPEG metadata or structure in $Path." }
        return
    }
    if ($Path -ceq 'assets/App.ico') {
        if ($Bytes.Length -lt 22 -or [BitConverter]::ToUInt32($Bytes, 0) -ne 0x10000) {
            throw 'The approved icon is missing a valid ICO header.'
        }
        Assert-PrivacyText ([Text.Encoding]::GetEncoding(28591).GetString($Bytes)) $Path
        return
    }
    try { $text = $utf8.GetString($Bytes) }
    catch { throw "Publication check: $Path must be UTF-8 text." }
    if ($text -match '[\x00-\x08\x0b\x0c\x0e-\x1f]') { throw "Publication check: unexpected binary content in $Path." }
    Assert-PrivacyText $text $Path
}

if (!$Staged -and !$PrePush) {
    foreach ($path in $allowlist) {
        $file = Get-Item -LiteralPath (Join-Path $project $path)
        if ($file.PSIsContainer -or ($file.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Publication check: expected an ordinary file at $path."
        }
        if ($file.Length -gt $maximumFileSize) { throw "Publication check: $path exceeds GitHub's file size limit." }
        Assert-PublicFile $path ([IO.File]::ReadAllBytes($file.FullName))
    }
    Write-Output "Working-tree publication check passed for $($allowlist.Count) allowlisted files."
    return
}

$git = (Get-Command git -CommandType Application | Select-Object -First 1).Source
$seenBlobs = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
$seenCommits = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)

function Read-Git([string[]]$Arguments) {
    $lines = & $git -C $project @Arguments
    if ($LASTEXITCODE -ne 0) { throw "Publication check: git $($Arguments[0]) failed." }
    $lines
}

function Read-Blob([string]$Object) {
    if ($Object -cnotmatch "^$oid$") { throw 'Publication check: invalid blob ID.' }
    if ([long](Read-Git @('cat-file', '-s', $Object)) -gt $maximumFileSize) {
        throw "Publication check: an outgoing file exceeds GitHub's file size limit."
    }
    $start = [Diagnostics.ProcessStartInfo]::new($git)
    $start.WorkingDirectory = $project
    $start.UseShellExecute = $false
    $start.RedirectStandardOutput = $true
    $start.Arguments = 'cat-file blob ' + $Object
    $process = [Diagnostics.Process]::Start($start)
    $bytes = [IO.MemoryStream]::new()
    try {
        $process.StandardOutput.BaseStream.CopyTo($bytes)
        $process.WaitForExit()
        if ($process.ExitCode -ne 0) { throw 'Publication check: unable to read a Git blob.' }
        return ,$bytes.ToArray()
    } finally {
        $bytes.Dispose()
        $process.Dispose()
    }
}

function Test-GitFiles([string[]]$Lines, [string]$Pattern) {
    foreach ($line in $Lines) {
        if ($line -cnotmatch $Pattern -or !$allowlist.Contains($Matches.path)) {
            throw 'Publication check: an unapproved path or file type was found in Git. Inspect the staged or outgoing file list.'
        }
        $path = $Matches.path
        $blob = $Matches.blob
        if ($seenBlobs.Add("$path $blob")) { Assert-PublicFile $path (Read-Blob $blob) }
    }
}

if ($Staged) {
    $index = @(Read-Git @('-c', 'core.quotePath=true', 'ls-files', '--stage'))
    if (!$index.Count) { throw 'Publication check: no tracked paths in the index.' }
    Test-GitFiles $index "^100(?:644|755) (?<blob>$oid) 0\t(?<path>.+)$"
    Write-Output "Staged publication check passed for $($seenBlobs.Count) files."
    return
}

while ($null -ne ($update = [Console]::In.ReadLine())) {
    if ($update -cnotmatch "^\S+ (?<local>$oid) \S+ (?<remote>$oid)$") { throw 'Publication check: invalid pre-push input.' }
    $local = $Matches.local
    $remote = $Matches.remote
    if ($local -match '^0+$') { continue }
    while ((Read-Git @('cat-file','-t',$local)) -eq 'tag') {
        $tag = @(Read-Git @('cat-file','-p',$local))
        Assert-PrivacyText ($tag -join "`n") 'an outgoing tag'
        if ($tag[0] -cnotmatch "^object ($oid)$") { throw 'Publication check: invalid tag target.' }
        $local = $Matches[1]
    }
    $revision = @(Read-Git @('rev-parse', '--verify', "${local}^{commit}"))
    $range = @('rev-list', $revision[0])
    if ($remote -notmatch '^0+$') {
        & $git -C $project cat-file -e "${remote}^{commit}" 2>$null
        if ($LASTEXITCODE -eq 0) { $range += "^$remote" }
    }
    foreach ($commit in (Read-Git $range)) {
        if (!$seenCommits.Add($commit)) { continue }
        $metadata = @(Read-Git @('show', '-s', '--format=%ae%n%ce%n%an%n%cn%n%B', $commit))
        if ($metadata.Count -lt 4 -or !$metadata[0].EndsWith($gitEmailSuffix, [StringComparison]::OrdinalIgnoreCase) -or
            !$metadata[1].EndsWith($gitEmailSuffix, [StringComparison]::OrdinalIgnoreCase)) {
            throw 'Publication check: use a GitHub noreply address for both author and committer.'
        }
        Assert-PrivacyText ($metadata -join "`n") 'an outgoing commit'
        Test-GitFiles @(Read-Git @('-c','core.quotePath=true','ls-tree','-r','--full-tree',$commit)) "^100(?:644|755) blob (?<blob>$oid)\t(?<path>.+)$"
    }
}
Write-Output "Pre-push publication check passed for $($seenCommits.Count) commits and $($seenBlobs.Count) file versions."
