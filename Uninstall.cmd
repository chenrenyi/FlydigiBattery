@echo off
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -File "%~dp0Launcher.ps1" -Mode Uninstall
if errorlevel 1 pause
