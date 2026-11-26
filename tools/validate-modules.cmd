@echo off
setlocal
if not defined VSINSTALLDIR call "%ProgramFiles%\Microsoft Visual Studio\2022\Community\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
if errorlevel 1 exit /b 1
cmake -S "%~dp0.." -B "%~dp0..\build\core-only" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PROJECT_INCLUDE="%~dp0MSVCDependencyPrefix.cmake" -DCYPTCHAT_BUILD_SYNC=OFF -DCYPTCHAT_BUILD_FRONTEND_BRIDGE=OFF -DCYPTCHAT_BUILD_ATTACHMENTS=OFF -DCYPTCHAT_BUILD_RTC=OFF -DCYPTCHAT_BUILD_TESTS=ON -DCYPTCHAT_BUILD_EXAMPLES=OFF -DCYPTCHAT_WARNINGS_AS_ERRORS=ON
if errorlevel 1 exit /b 1
cmake --build "%~dp0..\build\core-only" --parallel 4
if errorlevel 1 exit /b 1
ctest --test-dir "%~dp0..\build\core-only" --output-on-failure
if errorlevel 1 exit /b 1
cmake --install "%~dp0..\build\core-only" --prefix "%~dp0..\build\core-install"
if errorlevel 1 exit /b 1
cmake -S "%~dp0..\tests\core-package" -B "%~dp0..\build\core-consumer" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PROJECT_INCLUDE="%~dp0MSVCDependencyPrefix.cmake" -DCMAKE_PREFIX_PATH="%~dp0..\build\core-install"
if errorlevel 1 exit /b 1
cmake --build "%~dp0..\build\core-consumer"
if errorlevel 1 exit /b 1
"%~dp0..\build\core-consumer\consumer.exe"
if errorlevel 1 exit /b 1
cmake -S "%~dp0.." -B "%~dp0..\build\ui-only" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PROJECT_INCLUDE="%~dp0MSVCDependencyPrefix.cmake" -DCYPTCHAT_BUILD_SYNC=OFF -DCYPTCHAT_BUILD_FRONTEND_BRIDGE=ON -DCYPTCHAT_BUILD_ATTACHMENTS=OFF -DCYPTCHAT_BUILD_RTC=OFF -DCYPTCHAT_BUILD_TESTS=OFF -DCYPTCHAT_BUILD_EXAMPLES=ON -DCYPTCHAT_WARNINGS_AS_ERRORS=ON
if errorlevel 1 exit /b 1
cmake --build "%~dp0..\build\ui-only" --parallel 4
if errorlevel 1 exit /b 1
"%~dp0..\build\ui-only\examples\cyptchat_demo.exe"
if errorlevel 1 exit /b 1
rem Discovery and failover need only Core, CyTransport and CyPSend, never Sync/UI/RTC.
cmake -S "%~dp0.." -B "%~dp0..\build\attachments-only" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PROJECT_INCLUDE="%~dp0MSVCDependencyPrefix.cmake" -DCYPTCHAT_BUILD_SYNC=OFF -DCYPTCHAT_BUILD_FRONTEND_BRIDGE=OFF -DCYPTCHAT_BUILD_ATTACHMENTS=ON -DCYPTCHAT_BUILD_RTC=OFF -DCYPTCHAT_BUILD_TESTS=OFF -DCYPTCHAT_BUILD_EXAMPLES=OFF -DCYPTCHAT_WARNINGS_AS_ERRORS=ON
if errorlevel 1 exit /b 1
cmake --build "%~dp0..\build\attachments-only" --parallel 4
