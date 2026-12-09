@echo off
rem Builds EngineProtocol and multiplayer-extension.dll, Debug (diagnostics and test aids), and copies
rem them and the engine data (the CMake "deploy" target) into the test field: every game folder of
rem ..\test-field\en (two 1.03 copies), ..\test-field\ru (two 1.02 copies) and
rem ..\test-field\multi-version (a 1.03 and a 1.02 copy) and ..\test-field\com-patch (two Community
rem Remaster 1.14 copies) that has hta.exe. A copy without
rem input_di8.dll.orig (the game's own DLL kept) is prepared first, the way ..\game was: the game's input_di8.dll and
rem dxrender9.dll kept as *.orig, their test copies made by tools\patch_input.py and
rem tools\patch_render.py (two games side by side on one PC). Every debug setting is switched on in
rem each one's settings files (tools\enable_debug_settings.py). Each one's override folder is made the repo's
rem (src\game_files\override): the files that differ are copied, every other file there is removed (the deploy
rem itself copies, it never removes). Close the games first.
setlocal
cd /d "%~dp0"
if not exist "%~dp0engine-protocol\CMakeLists.txt" (
    echo engine-protocol ^(git submodule^) is missing: run  git submodule update --init  here.
    exit /b 1
)
call "%~dp0engine-protocol\cmake\find_tools.bat" || exit /b 1
set PY=python
where py >nul 2>nul && set PY=py -3
set FIELD=%~dp0..\test-field
set ENGINE_PROTOCOL_DEPLOY_DIRECTORIES=
for %%G in ("%FIELD%\en\game" "%FIELD%\en\game2" "%FIELD%\ru\game" "%FIELD%\ru\game2" "%FIELD%\multi-version\game" "%FIELD%\multi-version\game2" "%FIELD%\com-patch\game" "%FIELD%\com-patch\game2") do (
    if exist "%%~G\hta.exe" (
        if not exist "%%~G\input_di8.dll.orig" (
            echo Preparing %%~G
            if not exist "%%~G\input_di8.dll.orig" copy /y "%%~G\input_di8.dll" "%%~G\input_di8.dll.orig" >nul || exit /b 1
            if not exist "%%~G\dxrender9.dll.orig" copy /y "%%~G\dxrender9.dll" "%%~G\dxrender9.dll.orig" >nul || exit /b 1
            %PY% "%~dp0tools\patch_input.py" "%%~G\input_di8.dll.orig" "%%~G\input_di8_orig.dll" || exit /b 1
            %PY% "%~dp0tools\patch_render.py" "%%~G\dxrender9.dll.orig" "%%~G\dxrender9.dll" || exit /b 1
        )
        robocopy "%~dp0src\game_files\override" "%%~G\data\extensions\multiplayer-extension\override" /MIR /NJH /NJS /NFL /NDL /NP >nul
        if errorlevel 8 (
            echo The override folder of %%~G was NOT made the repo's.
            exit /b 1
        )
        call set "ENGINE_PROTOCOL_DEPLOY_DIRECTORIES=%%ENGINE_PROTOCOL_DEPLOY_DIRECTORIES%%%%~G;"
    )
)
if "%ENGINE_PROTOCOL_DEPLOY_DIRECTORIES%"=="" (
    echo No game in %FIELD%: copy the games into en\game, en\game2, ru\game, ru\game2, multi-version\game, multi-version\game2, com-patch\game, com-patch\game2.
    exit /b 1
)
rem configure (from scratch) if there is no build folder yet or it was made without vcpkg
findstr /c:"VCPKG_TARGET_TRIPLET" CMakeCache.txt >nul 2>nul || (
    %CMAKE_EXE% --preset visual-studio-win32 --fresh || exit /b 1
)
rem the deploy's copy script takes its game folders from this variable for this build
%CMAKE_EXE% --build . --config Debug --target deploy || (
    echo ===== The build or the copy FAILED: the test field is not up to date =====
    pause
    exit /b 1
)
rem after the copy: a game new to the field has its settings files only then
%PY% "%~dp0tools\enable_debug_settings.py" "%ENGINE_PROTOCOL_DEPLOY_DIRECTORIES%" || echo ===== The debug settings were NOT switched on =====
rem the tests' build output goes to session-test-build.log: a test that does not compile writes no new test log
%CMAKE_EXE% --build . --config Debug --target run-session-test >session-test-build.log 2>&1 || echo ===== A test FAILED or did not build: see session-test-build.log, session-test.log, scheduler-test.log =====
@pause
