@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
set "PATH=C:\Program Files\CMake\bin;C:\Users\samue\AppData\Local\Microsoft\WinGet\Packages\Ninja-build.Ninja_Microsoft.Winget.Source_8wekyb3d8bbwe;C:\Qt\5.15.2\msvc2019_64\bin;%PATH%"
cd /d "C:\Users\samue\Documents\Ts3 Soundboard RP\TS3-RP-Soundboard-Ultimate"
where cmake
where ninja
cmake -S . -B build_msvc_qt5 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:\Qt\5.15.2\msvc2019_64 -DRPSU_MAKE_PLUGIN_FILE=ON
if errorlevel 1 exit /b 1
cmake --build build_msvc_qt5 --config Release
if errorlevel 1 exit /b 1
cmake --install build_msvc_qt5 --config Release --prefix build_msvc_qt5\install
if errorlevel 1 exit /b 1
