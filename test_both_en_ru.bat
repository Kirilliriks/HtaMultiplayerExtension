@echo off
rem Like test_both.bat for one game of each version: host ..\test-field\multi-version\game2 (EN
rem 1.03), client ..\test-field\multi-version\game (RU 1.02) (deploy_test_field_debug.bat puts the
rem build there).
set MULTI=%~dp0..\test-field\multi-version
call "%~dp0stop_test.bat"
timeout /t 2 /nobreak >nul
set PY=python
where py >nul 2>nul && set PY=py -3
start "multiplayer-extension windows" /min cmd /k %PY% "%~dp0tools\test_windows.py" "%MULTI%\game2" "%MULTI%\game"
call "%~dp0test_game.bat" "%MULTI%\game2" host
timeout /t 6 /nobreak >nul
call "%~dp0test_game.bat" "%MULTI%\game" client
