@echo off
rem Like test_both.bat for the Russian 1.02 copies: host ..\test-field\ru\game, client
rem ..\test-field\ru\game2 (deploy_test_field_debug.bat puts the build there).
set RU=%~dp0..\test-field\ru
call "%~dp0stop_test.bat"
timeout /t 2 /nobreak >nul
set PY=python
where py >nul 2>nul && set PY=py -3
start "multiplayer-extension windows" /min cmd /k %PY% "%~dp0tools\test_windows.py" "%RU%\game" "%RU%\game2"
call "%~dp0test_game.bat" "%RU%\game" host
timeout /t 6 /nobreak >nul
call "%~dp0test_game.bat" "%RU%\game2" client
