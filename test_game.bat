@echo off
rem Starts a test game: test_game.bat <game folder> host^|client (test_both*.bat call it).
rem host: the host-role player: main menu, Multiplayer, Host Cooperative, Load (start_save) or Start a
rem new game starts the dedicated server (hta.exe -mode=coop of this folder, UDP port 27015) and joins
rem it; Start caravan adventure in the lobby, then drive.
rem client: connects to the host on this PC at start (auto-connect, Debug builds) and waits until the
rem server is up. Do not load a game here: it gets its truck next to the host.
set "GAME=%~1"
if "%GAME%"=="" (
    echo Usage: test_game.bat ^<game folder^> host^|client
    exit /b 1
)
if /i "%~2"=="host" (
    set "PLAYER=Host"
    set "ADMINS=true"
    set "CONNECT="
    set "CONTROL=27401"
    set "SERVER_CONTROL=27411"
) else if /i "%~2"=="client" (
    set "PLAYER=Client"
    set "ADMINS=false"
    set "CONNECT=127.0.0.1:27015"
    set "CONTROL=27402"
    set "SERVER_CONTROL=27412"
) else (
    echo Usage: test_game.bat ^<game folder^> host^|client
    exit /b 1
)
if not exist "%GAME%\data\extensions\multiplayer-extension" mkdir "%GAME%\data\extensions\multiplayer-extension"
rem Only what differs from the default settings file (src\game_files\multiplayer-extension.toml).
(
    echo # Multiplayer Extension settings, written by test_game.bat. A missing key takes its default.
    echo [coop]
    echo player-name = "%PLAYER%"
    echo all-player-admins = %ADMINS%
    echo.
    echo [test]
    echo frame-rate-limit = 60
    echo auto-connect = "%CONNECT%"
)> "%GAME%\data\extensions\multiplayer-extension\multiplayer-extension.toml"
rem Extra [test] settings (e.g. puppet-drive = "engine"), if the file exists: appended after [test].
if exist "%~dp0multiplayer-extension_extra.toml" type "%~dp0multiplayer-extension_extra.toml" >> "%GAME%\data\extensions\multiplayer-extension\multiplayer-extension.toml"
rem Every debug setting on, also in the dedicated server's coop-mode.toml.
set PY=python
where py >nul 2>nul && set PY=py -3
%PY% "%~dp0tools\enable_debug_settings.py" "%GAME%" || echo ===== The debug settings were NOT switched on =====
rem The test control (multiplayer-extension-tests.dll, Debug deploys only): tools\game_control.py
rem --port with this game's control port drives it, with its server's the dedicated server it starts.
if not exist "%GAME%\data\extensions\multiplayer-extension-tests" mkdir "%GAME%\data\extensions\multiplayer-extension-tests"
(
    echo # The test control's ports on 127.0.0.1, written by test_game.bat ^(0 = off^).
    echo [control]
    echo port = %CONTROL%
    echo server-port = %SERVER_CONTROL%
)> "%GAME%\data\extensions\multiplayer-extension-tests\multiplayer-extension-tests.toml"
rem A test copy runs in a window (two games side by side, placed by tools\test_windows.py): the
rem game's own fullscreen and cursor clipping are switched off in its config.cfg (its other bytes kept),
rem and a resolution wider than 1280 becomes 1280 wide in its aspect (a 2560 x 1440 one 1280 x 720).
powershell -NoProfile -Command "$p='%GAME%\data\config.cfg'; $e=[Text.Encoding]::GetEncoding(28591); $t=$e.GetString([IO.File]::ReadAllBytes($p)); $q=[char]34; $n=$t.Replace('r_fullScreen='+$q+'true'+$q, 'r_fullScreen='+$q+'false'+$q).Replace('clipCursorWithinRenderWnd='+$q+'true'+$q, 'clipCursorWithinRenderWnd='+$q+'false'+$q); $w=[regex]::Match($n, 'r_width='+$q+'(\d+)'+$q); $h=[regex]::Match($n, 'r_height='+$q+'(\d+)'+$q); if ($w.Success -and $h.Success -and [int]$w.Groups[1].Value -gt 1280) { $height=[math]::Round([int]$h.Groups[1].Value * 1280 / [int]$w.Groups[1].Value); $n=$n.Replace($w.Value, 'r_width='+$q+'1280'+$q).Replace($h.Value, 'r_height='+$q+$height+$q) }; if ($n -ne $t) { [IO.File]::WriteAllBytes($p, $e.GetBytes($n)) }"
rem The original hta.exe: the Debug build patches the test aids into it while it runs.
start "" /D "%GAME%" "%GAME%\hta.exe"
