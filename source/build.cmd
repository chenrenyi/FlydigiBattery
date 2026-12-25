@echo off
rem Run in an x64 Native Tools Command Prompt with a Windows 10/11 SDK.
pushd "%~dp0"
cl /nologo /std:c++17 /EHsc /MT /O2 /utf-8 /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /DNOMINMAX service.cpp /Fe:..\FlydigiBatteryService.exe /link windowsapp.lib user32.lib advapi32.lib
if errorlevel 1 goto finish
cl /nologo /std:c++17 /EHsc /MT /O2 /utf-8 /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /DNOMINMAX tray.cpp /Fe:..\FlydigiBattery.exe /link /SUBSYSTEM:WINDOWS user32.lib advapi32.lib shell32.lib gdiplus.lib gdi32.lib
:finish
popd
rem Rebuilding changes file hashes. Update Install.ps1 before using the installer.
