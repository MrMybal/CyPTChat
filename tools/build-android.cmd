@echo off
setlocal
if not defined VSINSTALLDIR call "%ProgramFiles%\Microsoft Visual Studio\2022\Community\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
if errorlevel 1 exit /b 1
if not defined ANDROID_NDK_HOME set "ANDROID_NDK_HOME=%ANDROID_HOME%\ndk\27.2.12479018"
cmake -S "%~dp0.." -B "%~dp0..\build\android-arm64" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="%ANDROID_NDK_HOME%\build\cmake\android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 -DCYPTCHAT_BUILD_TESTS=OFF -DCYPTCHAT_BUILD_EXAMPLES=OFF -DCYPTCHAT_WARNINGS_AS_ERRORS=ON
if errorlevel 1 exit /b 1
cmake --build "%~dp0..\build\android-arm64" --parallel 4
