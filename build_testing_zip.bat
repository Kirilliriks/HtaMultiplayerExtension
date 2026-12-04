@echo off
rem The build build_zip.bat makes, with the settings for testing: [coop] all-player-admins = true
rem and [test] detailed-logs = true in multiplayer-extension.toml, [server] sync-inspector = "Enabled"
rem in coop-mode.toml, packed into ..\build_testing.zip.
rem Usage: build_testing_zip.bat [debug]
call "%~dp0build_zip.bat" %* testing
