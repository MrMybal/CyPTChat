@echo off
setlocal
if not defined VSINSTALLDIR call "%ProgramFiles%\Microsoft Visual Studio\2022\Community\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
if errorlevel 1 exit /b 1
set VSLANG=1033
cmake -S "%~dp0.." -B "%~dp0..\build\clang" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PROJECT_INCLUDE="%~dp0MSVCDependencyPrefix.cmake" -DCMAKE_C_COMPILER="%VSINSTALLDIR%VC\Tools\Llvm\x64\bin\clang-cl.exe" -DCMAKE_CXX_COMPILER="%VSINSTALLDIR%VC\Tools\Llvm\x64\bin\clang-cl.exe" -DCYPTCHAT_WARNINGS_AS_ERRORS=ON
if errorlevel 1 exit /b 1
cmake --build "%~dp0..\build\clang" --parallel 4
if errorlevel 1 exit /b 1
ctest --test-dir "%~dp0..\build\clang" --output-on-failure
