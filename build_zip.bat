@echo off
rem Builds the mod (input_di8.dll, engine-protocol.dll, multiplayer-extension.dll) and packs what a
rem player puts into the game folder into build.zip next to this repository's folder (..\build.zip):
rem input_di8.dll (next to hta.exe), data\engine-protocol (engine-protocol.dll, the engine data,
rem the Options page's layouts) and data\extensions (the mod's DLL, texts, layouts, steam_api.dll).
rem The files are the "deploy" target's, copied into an empty staging folder instead of a game: the
rem default settings files too; no logs or ImGui files (each game writes its own).
rem Usage: build_zip.bat [debug] [testing]   - Release by default; "debug": the Debug build (the
rem ImGui window, the test aids), as deploy_test_field_debug.bat builds, without the test control
rem (multiplayer-extension-tests.dll, which takes commands from a local port: no zip has it); "testing": the settings file with
rem [coop] all-player-admins = true and [test] detailed-logs = true, and coop-mode.toml with
rem [server] sync-inspector = "Enabled", packed into build_testing.zip
rem (build_testing_zip.bat).
rem A player first renames the game's own input_di8.dll to input_di8_orig.dll (the loader forwards
rem to it), then unpacks the zip into the game folder.
setlocal
cd /d "%~dp0"
if not exist "%~dp0engine-protocol\CMakeLists.txt" (
    echo engine-protocol ^(git submodule^) is missing: run  git submodule update --init  here.
    exit /b 1
)
set "CONFIG=Release"
set "TESTING="
set "ZIPNAME=build.zip"
for %%A in (%*) do (
    if /i "%%~A"=="debug" set "CONFIG=Debug"
    if /i "%%~A"=="testing" set "TESTING=1"
)
if defined TESTING set "ZIPNAME=build_testing.zip"
call "%~dp0engine-protocol\cmake\find_tools.bat" || exit /b 1
rem configure (from scratch) if there is no build folder yet or it was made without vcpkg
findstr /c:"VCPKG_TARGET_TRIPLET" CMakeCache.txt >nul 2>nul || (
    %CMAKE_EXE% --preset visual-studio-win32 --fresh || exit /b 1
)
set "STAGING=%TEMP%\multiplayer-extension-package"
for %%I in ("%~dp0..") do set "ZIP=%%~fI\%ZIPNAME%"
if exist "%STAGING%" rmdir /s /q "%STAGING%"
mkdir "%STAGING%" || exit /b 1
rem the deploy copies only into a folder with hta.exe (a game): an empty stand-in, removed after
type nul > "%STAGING%\hta.exe"
set "ENGINE_PROTOCOL_DEPLOY_DIRECTORIES=%STAGING%"
%CMAKE_EXE% --build . --config %CONFIG% --target deploy
set "BUILD_RESULT=%ERRORLEVEL%"
set ENGINE_PROTOCOL_DEPLOY_DIRECTORIES=
del "%STAGING%\hta.exe"
if not "%BUILD_RESULT%"=="0" (
    echo The build failed: no %ZIPNAME%.
    exit /b 1
)
rem the test control runs any command a local program sends it (a Lua chunk too): never in a player's game
del /q "%STAGING%\data\extensions\multiplayer-extension-tests.dll" 2>nul
if exist "%STAGING%\data\extensions\multiplayer-extension-tests.dll" (
    echo multiplayer-extension-tests.dll could not be left out: no %ZIPNAME%.
    exit /b 1
)
set "SETTINGS=%STAGING%\data\extensions\multiplayer-extension\multiplayer-extension.toml"
set "SERVER_SETTINGS=%STAGING%\data\extensions\multiplayer-extension\coop-mode.toml"
if defined TESTING (
    powershell -NoProfile -Command "$f = $env:SETTINGS; $t = [IO.File]::ReadAllText($f); $t = $t -replace '(?m)^all-player-admins = false', 'all-player-admins = true' -replace '(?m)^detailed-logs = false', 'detailed-logs = true'; if ($t -notmatch '(?m)^all-player-admins = true' -or $t -notmatch '(?m)^detailed-logs = true') { exit 1 }; [IO.File]::WriteAllText($f, $t)" || (
        echo The staged settings file has no all-player-admins or detailed-logs key to switch on: no %ZIPNAME%.
        exit /b 1
    )
    powershell -NoProfile -Command "$f = $env:SERVER_SETTINGS; $t = [IO.File]::ReadAllText($f); $t = $t -replace '(?m)^sync-inspector = \"Disabled\"', 'sync-inspector = \"Enabled\"'; if ($t -notmatch '(?m)^sync-inspector = \"Enabled\"') { exit 1 }; [IO.File]::WriteAllText($f, $t)" || (
        echo The staged coop-mode.toml has no sync-inspector key to switch on: no %ZIPNAME%.
        exit /b 1
    )
)
if exist "%ZIP%" del "%ZIP%" 2>nul
if exist "%ZIP%" (
    echo %ZIP% is open in another program: close it, then run this again.
    exit /b 1
)
powershell -NoProfile -Command "Compress-Archive -Path '%STAGING%\*' -DestinationPath '%ZIP%'" || exit /b 1
rmdir /s /q "%STAGING%"
echo %CONFIG% build packed: %ZIP%
