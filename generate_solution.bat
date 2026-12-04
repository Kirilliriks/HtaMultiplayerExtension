@echo off
rem Generates the Visual Studio solution ExMachinaMultiplayerExtension.sln in this folder (32-bit):
rem the co-op and EngineProtocol (the engine-protocol submodule) in one solution. Open it in Rider
rem or Visual Studio. Run again after adding source files.
rem The first run also lets vcpkg install the libraries from vcpkg.json (pugixml, toml++, imgui).
cd /d "%~dp0"
if not exist "%~dp0engine-protocol\CMakeLists.txt" (
    echo engine-protocol ^(git submodule^) is missing: run  git submodule update --init  here.
    pause
    exit /b 1
)
call "%~dp0engine-protocol\cmake\find_tools.bat" || (pause & exit /b 1)
rem --fresh: configure from scratch, so the vcpkg toolchain is always used
%CMAKE_EXE% --preset visual-studio-win32 --fresh
if errorlevel 1 (
    pause
    exit /b 1
)
echo.
echo Open ExMachinaMultiplayerExtension.sln in Rider. Compiled DLLs go to .cmake\bin.
pause
