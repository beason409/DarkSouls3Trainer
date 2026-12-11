#Requires -Version 5.1
[CmdletBinding()]
param([string]$ZigPath = $env:DS3_TRAINER_ZIG)

$ErrorActionPreference = 'Stop'
if ($env:OS -ne 'Windows_NT' -or ![Environment]::Is64BitOperatingSystem) {
    throw 'Build on Windows x64.'
}
$project = Split-Path -Parent $PSScriptRoot
$zig = & (Join-Path $PSScriptRoot 'Resolve-Zig.ps1') -ZigPath $ZigPath
$pin = Import-PowerShellDataFile -LiteralPath (Join-Path $PSScriptRoot 'Zig.psd1')
Write-Host "PowerShell $($PSVersionTable.PSVersion) | Zig $($pin.Version) | x86_64-windows-gnu"
foreach ($path in 'tools/Build.ps1', 'src/main.cpp', 'src/app.rc', 'src/app.manifest', 'assets/App.ico') {
    if (!(Test-Path -LiteralPath (Join-Path $project $path) -PathType Leaf)) { throw "Missing project file: $path" }
}
foreach ($path in 'lib/std/std.zig', 'lib/libc/include/any-windows-any/windows.h', 'lib/libcxx/include/vector') {
    if (!(Test-Path -LiteralPath (Join-Path (Split-Path -Parent $zig) $path) -PathType Leaf)) {
        throw "Incomplete Zig installation. Missing $path in the toolchain."
    }
}
if (Test-Path -LiteralPath (Join-Path $project 'assets/items.tsv') -PathType Leaf) {
    Write-Host 'Catalog: local items.tsv and built-in gestures.'
} else {
    Write-Host 'Catalog: built-in gestures only. Local items.tsv is optional.'
}
foreach ($command in 'git.exe', 'code.cmd', 'inkscape.com') {
    $status = if (Get-Command $command -CommandType Application -ErrorAction SilentlyContinue) { 'available' } else { 'not on PATH' }
    Write-Host "Optional: $command ($status)"
}
Write-Host 'Build prerequisites found. Run ./tools/Build.ps1 -DebugBuild -RunChecks to compile and test.'
