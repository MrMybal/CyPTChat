@echo off
rem Configure a Ninja build in a Visual Studio developer environment.
setlocal
if not defined VSINSTALLDIR call "%ProgramFiles%\Microsoft Visual Studio\2022\Community\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
if errorlevel 1 exit /b 1
set VSLANG=1033
cmake -S "%~dp0.." -B "%~dp0..\build\ninja" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PROJECT_INCLUDE="%~dp0MSVCDependencyPrefix.cmake" -DCYPTCHAT_WARNINGS_AS_ERRORS=ON %*
if errorlevel 1 exit /b 1
if defined CYPTCHAT_FORCE_CLEAN (cmake --build "%~dp0..\build\ninja" --clean-first --parallel 4) else (cmake --build "%~dp0..\build\ninja" --parallel 4)
if errorlevel 1 exit /b 1
ctest --test-dir "%~dp0..\build\ninja" --output-on-failure
