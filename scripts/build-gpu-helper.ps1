param(
    [Parameter(Mandatory=$true)][string]$Ndk,
    [string]$CMake,
    [string]$Ninja
)
$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "cmake-tools.ps1")
$root = Split-Path $PSScriptRoot -Parent
$build = Join-Path $root "build/android-gpu"
$toolchain = Join-Path $Ndk "build/cmake/android.toolchain.cmake"
if (-not (Test-Path $toolchain)) { throw "Android NDK toolchain not found: $toolchain" }
$cmakeExe = Resolve-BuildTool -Requested $CMake -Name cmake
$ninjaExe = Resolve-BuildTool -Requested $Ninja -Name ninja
Invoke-BuildCommand $cmakeExe @("-S", "$root/android", "-B", $build, "-G", "Ninja",
    "-DCMAKE_MAKE_PROGRAM=$ninjaExe", "-DCMAKE_TOOLCHAIN_FILE=$toolchain",
    "-DANDROID_ABI=arm64-v8a", "-DANDROID_PLATFORM=android-28", "-DANDROID_STL=c++_static", "-DCMAKE_BUILD_TYPE=Release")
Invoke-BuildCommand $cmakeExe @("--build", $build, "--parallel")
$dest = Join-Path $root "tools/android/arm64-v8a"
New-Item -ItemType Directory -Force $dest | Out-Null
Copy-Item "$build/prefneko-gpu" "$dest/prefneko-gpu" -Force
Write-Host "Updated prebuilt helper: $dest/prefneko-gpu"
Write-Host "Update tools/android/README.md with the SHA-256 and NDK version before committing."
