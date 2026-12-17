@echo off
setlocal
cd /d "%~dp0"
where cl.exe >nul 2>nul || (
    echo Use a Visual Studio Developer Command Prompt for x64.
    exit /b 1
)
if not defined VSCMD_ARG_TGT_ARCH (
    echo Use a Visual Studio Developer Command Prompt for x64.
    exit /b 1
)
if /I not "%VSCMD_ARG_TGT_ARCH%"=="x64" (
    echo Open the x64 Developer Command Prompt.
    exit /b 1
)
set "OT_BUILD=%~1"
if not defined OT_BUILD set "OT_BUILD=%CD%\build-native"
for %%I in ("%OT_BUILD%") do set "OT_BUILD=%%~fI"
if not exist "%OT_BUILD%" mkdir "%OT_BUILD%" || exit /b 2
if exist "%OT_BUILD%\ODDTAKE.exe" (
    echo The destination already contains ODDTAKE.exe. Use a fresh build directory.
    exit /b 2
)
if exist "%OT_BUILD%\scene-preparation.exe" (
    echo The destination already contains scene-preparation.exe. Use a fresh build directory.
    exit /b 2
)
cl /nologo /utf-8 /std:c++20 /EHsc /W3 /O2 /MT /Fo:"%OT_BUILD%\scene-preparation.obj" /Fe:"%OT_BUILD%\scene-preparation.exe" native\scene-preparation\main.cpp /link /SUBSYSTEM:CONSOLE windowsapp.lib bcrypt.lib ole32.lib || exit /b 3
cl /nologo /utf-8 /std:c++20 /EHsc /W3 /O2 /MT /Fo:"%OT_BUILD%\oddtake.obj" /Fe:"%OT_BUILD%\ODDTAKE.exe" gui\cast.cpp /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib gdiplus.lib winmm.lib dwmapi.lib windowsapp.lib ole32.lib comdlg32.lib comctl32.lib shell32.lib || exit /b 4
echo Native development build: %OT_BUILD%
exit /b 0
