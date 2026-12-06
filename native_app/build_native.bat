@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo [ERROR] Visual Studio 2022 BuildTools vcvars64.bat not found!
    exit /b 1
)
cd /d "%~dp0"
if not exist build mkdir build

echo [1/4] Compiling app icon resource (app.rc to build\app.res)...
rc.exe /nologo /fo build\app.res app.rc
if errorlevel 1 exit /b 1

echo [2/4] Building OmniKVMNative.exe ...
cl.exe /nologo /std:c++17 /O2 /EHsc /utf-8 /W3 /DUNICODE /D_UNICODE main.cpp build\app.res /Fe:build\OmniKVMNative.exe /Fo:build\ /link /SUBSYSTEM:WINDOWS
if errorlevel 1 exit /b 1

echo [3/4] Building standalone OmniKVMTargetAgent.exe (/MT static CRT for any Windows Target PC)...
cl.exe /nologo /std:c++17 /O2 /MT /EHsc /utf-8 /W3 /DUNICODE /D_UNICODE target_agent.cpp build\app.res /Fe:build\OmniKVMTargetAgent.exe /Fo:build\ /link /SUBSYSTEM:CONSOLE ole32.lib
if errorlevel 1 exit /b 1

echo [4/4] Bundling cross-platform omnikvm_sync_agent.py into portable build folder...
if exist "..\software\omnikvm_sync_agent.py" copy /Y "..\software\omnikvm_sync_agent.py" "build\omnikvm_sync_agent.py" >nul

echo.
echo [SUCCESS] Portable OmniKVM distribution ready in %~dp0build\:
dir "%~dp0build\OmniKVMNative.exe" "%~dp0build\OmniKVMTargetAgent.exe" "%~dp0build\omnikvm_sync_agent.py"
