@echo off
rem Restarts both local test clients (host first, the client a few seconds later) and a
rem helper that places the windows side by side and raises both games' priority.
call "%~dp0stop_test.bat"
timeout /t 2 /nobreak >nul
set PY=python
where py >nul 2>nul && set PY=py -3
start "multiplayer-extension windows" /min cmd /k %PY% "%~dp0tools\test_windows.py" "%~dp0..\game" "%~dp0..\game2"
call "%~dp0test_game.bat" "%~dp0..\game" host
timeout /t 6 /nobreak >nul
call "%~dp0test_game.bat" "%~dp0..\game2" client
