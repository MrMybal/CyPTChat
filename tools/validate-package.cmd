@echo off
setlocal
if not defined VSINSTALLDIR call "%ProgramFiles%\Microsoft Visual Studio\2022\Community\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
if errorlevel 1 exit /b 1
set VSLANG=1033
cmake --install "%~dp0..\build\ninja" --prefix "%~dp0..\build\install"
if errorlevel 1 exit /b 1
cmake -S "%~dp0..\tests\package" -B "%~dp0..\build\consumer" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PROJECT_INCLUDE="%~dp0MSVCDependencyPrefix.cmake" -DCMAKE_PREFIX_PATH="%~dp0..\build\install"
if errorlevel 1 exit /b 1
cmake --build "%~dp0..\build\consumer"
if errorlevel 1 exit /b 1
"%~dp0..\build\consumer\consumer.exe"
if errorlevel 1 exit /b 1
cmake -S "%~dp0..\tests\attachments-package" -B "%~dp0..\build\attachments-consumer" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PROJECT_INCLUDE="%~dp0MSVCDependencyPrefix.cmake" -DCMAKE_PREFIX_PATH="%~dp0..\build\install" -DCMAKE_DISABLE_FIND_PACKAGE_CyRTC=ON
if errorlevel 1 exit /b 1
cmake --build "%~dp0..\build\attachments-consumer"
if errorlevel 1 exit /b 1
"%~dp0..\build\attachments-consumer\attachments_consumer.exe" "%~dp0..\build\attachments-consumer"
if errorlevel 1 exit /b 1
rem Resolve CyLink dependencies entirely through their installed CONFIG packages.
cmake -S "%~dp0.." -B "%~dp0..\build\from-package" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PROJECT_INCLUDE="%~dp0MSVCDependencyPrefix.cmake" -DCMAKE_PREFIX_PATH="%~dp0..\build\install" -DCYPTCHAT_CYTRANSPORT_SOURCE_DIR= -DCYPTCHAT_CYPSEND_SOURCE_DIR= -DCYPTCHAT_CYRTC_SOURCE_DIR= -DCYPTCHAT_BUILD_TESTS=OFF -DCYPTCHAT_BUILD_EXAMPLES=ON -DCYPTCHAT_INSTALL=OFF -DCYPTCHAT_WARNINGS_AS_ERRORS=ON
if errorlevel 1 exit /b 1
cmake --build "%~dp0..\build\from-package" --parallel 4
if errorlevel 1 exit /b 1
"%~dp0..\build\from-package\examples\cyptchat_demo.exe"
