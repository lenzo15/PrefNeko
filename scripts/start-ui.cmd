@echo off
setlocal
set "app=%~dp0PrefNekoUI.exe"
if not exist "%app%" set "app=%~dp0..\dist\PrefNeko-windows-x64\PrefNekoUI.exe"
if not exist "%app%" set "app=%~dp0..\build\windows-x64\bin\Release\PrefNekoUI.exe"
if not exist "%app%" (
    echo PrefNekoUI.exe was not found. Run scripts\build.ps1 -Install first.
    pause
    exit /b 1
)
start "" "%app%" %*
