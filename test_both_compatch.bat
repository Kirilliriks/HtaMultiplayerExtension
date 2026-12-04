@echo off
rem Like test_both.bat for the Community Remaster 1.14: host ..\test-field\com-patch\game, client
rem ..\test-field\com-patch\game2 (deploy_test_field_debug.bat puts the build there).
set COM=%~dp0..\test-field\com-patch
call "%~dp0stop_test.bat"
timeout /t 2 /nobreak >nul
set PY=python
where py >nul 2>nul && set PY=py -3
start "multiplayer-extension windows" /min cmd /k %PY% "%~dp0tools\test_windows.py" "%COM%\game" "%COM%\game2"
call "%~dp0test_game.bat" "%COM%\game" host
timeout /t 6 /nobreak >nul
call "%~dp0test_game.bat" "%COM%\game2" client
