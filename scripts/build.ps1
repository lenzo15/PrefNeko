param(
    [ValidateSet("Release", "Debug")][string]$Configuration = "Release",
    [string]$CMake,
    [switch]$SkipTests,
    [switch]$Install
)
$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "cmake-tools.ps1")
$root = Split-Path $PSScriptRoot -Parent
$cmakeExe = Resolve-BuildTool -Requested $CMake -Name cmake
$ctestExe = Join-Path (Split-Path $cmakeExe -Parent) "ctest.exe"
$preset = "windows-" + $Configuration.ToLowerInvariant()
Push-Location $root
try {
    Invoke-BuildCommand $cmakeExe @("--preset", "windows-x64")
    Invoke-BuildCommand $cmakeExe @("--build", "--preset", $preset, "--parallel")
    if (-not $SkipTests) {
        Invoke-BuildCommand $ctestExe @("--preset", $preset)
    }
    if ($Install) {
        Invoke-BuildCommand $cmakeExe @("--install", "build/windows-x64", "--config", $Configuration)
        Write-Host "Portable application: $root/dist/PrefNeko-windows-x64"
    }
} finally {
    Pop-Location
}
