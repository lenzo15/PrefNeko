# Shared local tool discovery. No downloads or machine-specific installation paths.
function Resolve-BuildTool {
    param([string]$Requested, [ValidateSet("cmake", "ninja")][string]$Name)
    if ($Requested) {
        return (Get-Command $Requested -CommandType Application -ErrorAction Stop).Source
    }
    $programFiles = [Environment]::GetFolderPath("ProgramFilesX86")
    if ($programFiles) {
        $vswhere = Join-Path $programFiles "Microsoft Visual Studio/Installer/vswhere.exe"
        if (Test-Path $vswhere) {
            $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
            if ($LASTEXITCODE -eq 0 -and $vs) {
                $relative = if ($Name -eq "cmake") { "CMake/bin/cmake.exe" } else { "Ninja/ninja.exe" }
                $candidate = Join-Path $vs "Common7/IDE/CommonExtensions/Microsoft/CMake/$relative"
                if (Test-Path $candidate) { return $candidate }
            }
        }
    }
    return (Get-Command $Name -CommandType Application -ErrorAction Stop).Source
}
function Invoke-BuildCommand {
    param([string]$Executable, [string[]]$Arguments)
    & $Executable @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Executable exited with code $LASTEXITCODE"
    }
}
