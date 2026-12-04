@echo off
setlocal
title PrefNeko - Android Performance Monitor
set "app=%~dp0PrefNeko.exe"
if not exist "%app%" set "app=%~dp0..\dist\PrefNeko-windows-x64\PrefNeko.exe"
if not exist "%app%" set "app=%~dp0..\build\windows-x64\bin\Release\PrefNeko.exe"
if not exist "%app%" (
    echo PrefNeko.exe was not found. Run scripts\build.ps1 -Install first.
    pause
    exit /b 1
)
"%app%" %*
set "code=%errorlevel%"
if not "%code%"=="0" pause
exit /b %code%
