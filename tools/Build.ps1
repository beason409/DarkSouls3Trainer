[CmdletBinding()]
param([string]$ZigPath = $env:DS3_TRAINER_ZIG, [switch]$RunChecks, [switch]$DebugBuild, [switch]$LaunchDebug)

$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
if ($LaunchDebug -and !$DebugBuild) { throw '-LaunchDebug requires -DebugBuild.' }
if (!$ZigPath) {
    $siblingZig = Join-Path (Split-Path -Parent $project) 'VampireSurvivorsTrainer/dependencies/native-tools/zig-x86_64-windows-0.15.2/zig.exe'
    $ZigPath = if (Test-Path -LiteralPath $siblingZig -PathType Leaf) { $siblingZig }
               else { (Get-Command zig.exe -CommandType Application -ErrorAction SilentlyContinue).Source }
}
if (!$ZigPath -or !(Test-Path -LiteralPath $ZigPath -PathType Leaf)) {
    throw 'Provide the Zig 0.15.2 executable through -ZigPath or DS3_TRAINER_ZIG.'
}
$ZigPath = (Resolve-Path -LiteralPath $ZigPath).Path
$version = & $ZigPath version
if ($LASTEXITCODE -ne 0 -or $version -ne '0.15.2') { throw 'The native build requires Zig 0.15.2.' }

function Invoke-Zig([string[]]$Arguments) {
    & $ZigPath @Arguments
    if ($LASTEXITCODE -ne 0) { throw ('Native build failed during ' + $Arguments[0] + '.') }
}

function Close-DebugWindow([string]$Path) {
    $old = @(Get-Process -Name ([IO.Path]::GetFileNameWithoutExtension($Path)) -ErrorAction SilentlyContinue |
        Where-Object { $_.Path -ieq $Path })
    foreach ($process in $old) {
        if (!$process.CloseMainWindow() -and (Get-Process -Id $process.Id -ErrorAction SilentlyContinue)) {
            throw "The old debug window cannot receive a normal close request (PID $($process.Id))."
        }
    }
    $deadline = (Get-Date).AddSeconds(12)
    foreach ($process in $old) {
        while ((Get-Process -Id $process.Id -ErrorAction SilentlyContinue).Path -ieq $Path) {
            if ((Get-Date) -ge $deadline) { throw 'The old debug window did not close. The new build has not been activated.' }
            Start-Sleep -Milliseconds 200
        }
    }
}

function Switch-DebugDirectory([string]$Candidate, [string]$Destination, [string]$Previous, [string]$DebugRoot) {
    foreach ($path in $Candidate, $Destination, $Previous) {
        if (![IO.Path]::GetFullPath($path).StartsWith($DebugRoot + '\', [StringComparison]::OrdinalIgnoreCase) -or
            (Split-Path -Parent $path) -ine $DebugRoot) { throw 'Debug workspace path mismatch.' }
        $directory = Get-Item -LiteralPath $path -ErrorAction SilentlyContinue
        if ($directory -and ($directory.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Cannot switch a linked debug directory: $path."
        }
    }
    if (Test-Path -LiteralPath $Destination) { [IO.Directory]::Move($Destination, $Previous) }
    try {
        [IO.Directory]::Move($Candidate, $Destination)
    } catch {
        if ((Test-Path -LiteralPath $Previous) -and !(Test-Path -LiteralPath $Destination)) {
            [IO.Directory]::Move($Previous, $Destination)
        }
        throw
    }
}

$source = Join-Path $project 'src'
$assets = Join-Path $project 'assets'
$output = if ($DebugBuild) { Join-Path $project 'artifacts/debug/win-x64' }
          else { Join-Path $project 'artifacts/1.1/win-x64' }
$build = Join-Path $project 'artifacts/build'
$switchLock = $null
$compileOutput = $output
if ($LaunchDebug) {
    $debugRoot = [IO.Directory]::CreateDirectory((Split-Path -Parent $output)).FullName
    if ((Get-Item -LiteralPath $debugRoot).Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw 'Cannot launch from a linked debug workspace.'
    }
    $id = [Guid]::NewGuid().ToString('N')
    $compileOutput = Join-Path $debugRoot "staging-$id"
    $previousDebug = Join-Path $debugRoot "previous-$id"
    $switchLock = [IO.File]::Open((Join-Path $debugRoot 'launch.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
}
$resource = if ($LaunchDebug) { Join-Path $compileOutput 'app.res' }
            else { Join-Path $build $(if ($DebugBuild) { 'app.debug.res' } else { 'app.res' }) }
$exeName = 'DarkSouls3Trainer-Beason.exe'
$symbolsName = 'DarkSouls3Trainer-Beason.pdb'
$executable = Join-Path $output $exeName
$staged = if ($DebugBuild) { Join-Path $compileOutput $exeName }
          else { Join-Path $build $exeName }
$previousGlobalCache = $env:ZIG_GLOBAL_CACHE_DIR
$previousLocalCache = $env:ZIG_LOCAL_CACHE_DIR
Push-Location -LiteralPath $source
try {
    foreach ($directory in @($compileOutput, $build)) { [IO.Directory]::CreateDirectory($directory) | Out-Null }
    $env:ZIG_GLOBAL_CACHE_DIR = Join-Path $build 'zig-global'
    $env:ZIG_LOCAL_CACHE_DIR = Join-Path $build 'zig-local'
    $resourceArguments = @('rc', '/c', '65001', '/:auto-includes', 'gnu', '/i', $source, '/fo', $resource)
    if (!(Test-Path -LiteralPath (Join-Path $assets 'items.tsv') -PathType Leaf)) {
        $resourceArguments += @('/d', 'DS3_NO_ITEM_CATALOG')
        Write-Warning 'Local assets/items.tsv is missing. The catalog will contain the built-in gestures only.'
    }
    Invoke-Zig ($resourceArguments + 'app.rc')
    $compilation = @('c++', '-target', 'x86_64-windows-gnu', '-std=c++20',
                     '-DUNICODE', '-D_UNICODE', '-DNOMINMAX', '-DWIN32_LEAN_AND_MEAN', '-D_WIN32_WINNT=0x0a00',
                     '-Wall', '-Wextra', '-municode', '-Wl,--subsystem,windows',
                     '-Wl,--dynamicbase,--nxcompat,--high-entropy-va', '-static')
    if ($DebugBuild) {
        $symbols = Join-Path $compileOutput $symbolsName
        $compilation += @('-Og', '-g', '-gcodeview', '-DDS3_ITEM_TIMING')
    } else {
        $compilation += @('-O2', '-g0', '-s')
    }
    $sources = @(Get-ChildItem -LiteralPath $source -File | Where-Object Extension -In '.cpp','.S' |
        Sort-Object Name | ForEach-Object FullName)
    $libraries = @('-luser32', '-lgdi32', '-lcomctl32', '-ldwmapi', '-lbcrypt', '-lshell32', '-lole32',
                   '-loleaut32', '-luiautomationcore', '-ladvapi32')
    Invoke-Zig ($compilation + $sources + @($resource) + $libraries + @('-o', $staged))
    if ($RunChecks) {
        $checks = Join-Path $build 'Ds3OverrideChecks.exe'
        Invoke-Zig @('c++', '-target', 'x86_64-windows-gnu', '-std=c++20', '-O2', '-g0', '-static', '-s',
                     '-Wall', '-Wextra', '-DWIN32_LEAN_AND_MEAN', '-DNOMINMAX', '-I', $source,
                     (Join-Path $PSScriptRoot 'OverrideChecks.cpp'), '-o', $checks)
        & $checks
        if ($LASTEXITCODE -ne 0) { throw 'Override checks failed.' }
        $hitChecks = Join-Path $build 'Ds3HitProtectionChecks.exe'
        Invoke-Zig @('c++', '-target', 'x86_64-windows-gnu', '-std=c++20', '-O2', '-g0', '-static', '-s',
                     '-Wall', '-Wextra', '-DWIN32_LEAN_AND_MEAN', '-DNOMINMAX',
                     (Join-Path $PSScriptRoot 'HitProtectionFixture.cpp'),
                     (Join-Path $source 'hit_protection_stub.S'), '-o', $hitChecks)
        & $hitChecks
        if ($LASTEXITCODE -ne 0) { throw 'God Mode hit dispatch checks failed.' }
        $speedChecks = Join-Path $build 'Ds3ActionSpeedChecks.exe'
        Invoke-Zig @('c++', '-target', 'x86_64-windows-gnu', '-std=c++20', '-O2', '-g0', '-static', '-s',
                     '-Wall', '-Wextra', '-DWIN32_LEAN_AND_MEAN', '-DNOMINMAX',
                     (Join-Path $PSScriptRoot 'ActionSpeedFixture.cpp'), (Join-Path $PSScriptRoot 'ActionSpeedFixture.S'),
                     (Join-Path $source 'action_speed_stub.S'), '-o', $speedChecks)
        & $speedChecks
        if ($LASTEXITCODE -ne 0) { throw 'Action speed checks failed.' }
        $searchChecks = Join-Path $build 'Ds3CatalogSearchChecks.exe'
        Invoke-Zig @('c++', '-target', 'x86_64-windows-gnu', '-std=c++20', '-O2', '-g0', '-static', '-s',
                     '-Wall', '-Wextra', '-DWIN32_LEAN_AND_MEAN', '-DNOMINMAX', '-I', $source,
                     (Join-Path $PSScriptRoot 'CatalogSearchFixture.cpp'), (Join-Path $source 'catalog_search.cpp'),
                     '-luser32', '-o', $searchChecks)
        & $searchChecks
        if ($LASTEXITCODE -ne 0) { throw 'Catalog search checks failed.' }
        $gestureChecks = Join-Path $build 'Ds3GestureUnlockChecks.exe'
        Invoke-Zig @('c++', '-target', 'x86_64-windows-gnu', '-std=c++20', '-O2', '-g0', '-static', '-s',
                     '-Wall', '-Wextra', '-DWIN32_LEAN_AND_MEAN', '-DNOMINMAX',
                     (Join-Path $PSScriptRoot 'GestureUnlockFixture.cpp'), (Join-Path $source 'gesture_unlock_stub.S'),
                     '-o', $gestureChecks)
        & $gestureChecks
        if ($LASTEXITCODE -ne 0) { throw 'Gesture unlock checks failed.' }
        $saleChecks = Join-Path $build 'Ds3InventorySaleChecks.exe'
        Invoke-Zig @('c++', '-target', 'x86_64-windows-gnu', '-std=c++20', '-O2', '-g0', '-static', '-s',
                     '-Wall', '-Wextra', '-DWIN32_LEAN_AND_MEAN', '-DNOMINMAX', '-I', $source,
                     (Join-Path $PSScriptRoot 'InventorySaleFixture.cpp'),
                     (Join-Path $source 'inventory_sale.cpp'), (Join-Path $source 'inventory_sale_stub.S'),
                     (Join-Path $source 'process.cpp'), '-lbcrypt', '-o', $saleChecks)
        & $saleChecks
        if ($LASTEXITCODE -ne 0) { throw 'Inventory sale checks failed.' }
    }
    if ($DebugBuild) {
        if (!(Test-Path -LiteralPath $symbols -PathType Leaf)) { throw 'Debug symbols were not generated.' }
        if ($LaunchDebug) {
            Close-DebugWindow (Join-Path $output 'DarkSouls3Trainer.exe')
            Close-DebugWindow $executable
            Switch-DebugDirectory $compileOutput $output $previousDebug $debugRoot
            $window = Start-Process -FilePath $executable -WorkingDirectory $project -WindowStyle Normal -PassThru
            $deadline = (Get-Date).AddSeconds(15)
            do {
                $window.Refresh()
                if ($window.HasExited) { throw 'The new debug process exited before displaying its window.' }
                if ($window.MainWindowHandle -ne 0) { break }
                Start-Sleep -Milliseconds 200
            } while ((Get-Date) -lt $deadline)
            if ($window.MainWindowHandle -eq 0) { throw 'The debug process is running but its window did not open.' }
            Write-Host "Debug window ready (PID $($window.Id)): $($window.MainWindowTitle)"
            $symbols = Join-Path $output $symbolsName
        }
        Get-Item -LiteralPath $executable, $symbols
        return
    }
    $zigDirectory = Split-Path -Parent $ZigPath
    $licensePaths = @('LICENSE', 'lib/libc/mingw/COPYING', 'lib/libcxx/LICENSE.TXT',
                      'lib/libcxxabi/LICENSE.TXT', 'lib/libunwind/LICENSE.TXT')
    $licenseSections = foreach ($license in $licensePaths) {
        "===== Zig 0.15.2 / $license =====`r`n" + (Get-Content -LiteralPath (Join-Path $zigDirectory $license) -Raw)
    }
    Move-Item -LiteralPath $staged -Destination $executable -Force
    Copy-Item -LiteralPath (Join-Path $assets 'items-source.md') -Destination $output -Force
    [IO.File]::WriteAllText((Join-Path $output 'ThirdPartyNotices.txt'), ($licenseSections -join "`r`n"),
                            [Text.UTF8Encoding]::new($false))
    Get-Item -LiteralPath $executable
}
finally {
    Pop-Location
    $env:ZIG_GLOBAL_CACHE_DIR = $previousGlobalCache
    $env:ZIG_LOCAL_CACHE_DIR = $previousLocalCache
    if ($switchLock) { $switchLock.Dispose() }
}
