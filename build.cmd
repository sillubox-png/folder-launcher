@echo off
setlocal
cd /d "%~dp0"
if not defined VSCMD_ARG_TGT_ARCH (
    for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "FOLDER_LAUNCHER_VS=%%i"
    if not defined FOLDER_LAUNCHER_VS (
        echo Install Visual Studio Build Tools with Desktop development with C++.
        exit /b 1
    )
)
if defined FOLDER_LAUNCHER_VS call "%FOLDER_LAUNCHER_VS%\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1
if not exist build mkdir build
if not exist release mkdir release
rc /nologo /fo build\Launcher.res src\Launcher.rc
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /W4 /O2 /MT /utf-8 /DUNICODE /D_UNICODE /Fo"build\\" src\Main.cpp src\Shortcut.cpp src\Icon.cpp src\MenuIcons.cpp src\OpenWith.cpp src\Popup.cpp build\Launcher.res /link /OUT:release\FolderLauncher.exe /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:src\Launcher.manifest user32.lib gdi32.lib comctl32.lib ole32.lib shell32.lib shlwapi.lib propsys.lib uuid.lib shcore.lib icu.lib delayimp.lib /DELAYLOAD:icu.dll
if errorlevel 1 exit /b 1
if /i not "%~1"=="test" exit /b 0
cl /nologo /std:c++17 /EHsc /W4 /O2 /MT /utf-8 /DUNICODE /D_UNICODE /Fo"build\\Smoke.obj" tests\Smoke.cpp /link /OUT:build\Smoke.exe /MANIFEST:EMBED /MANIFESTINPUT:src\Launcher.manifest user32.lib ole32.lib shell32.lib shlwapi.lib uuid.lib
if errorlevel 1 exit /b 1
build\Smoke.exe
exit /b %errorlevel%
