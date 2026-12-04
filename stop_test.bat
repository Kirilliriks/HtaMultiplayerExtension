@echo off
rem Stops the local test games and the window helper: only the hta.exe of the folders the test
rem scripts start, ..\game, ..\game2 and ..\test-field (never another copy of the game).
setlocal
set "SANDBOX=%~dp0.."
powershell -NoProfile -Command "$s=(Resolve-Path '%SANDBOX%').Path; $roots=@('game','game2','test-field') | ForEach-Object { (Join-Path $s $_) + '\' }; Get-Process hta -ErrorAction SilentlyContinue | Where-Object { $p=$_.Path; $p -and ($roots | Where-Object { $p.StartsWith($_, 'OrdinalIgnoreCase') }) } | Stop-Process -Force; Get-CimInstance Win32_Process -Filter \"Name like 'py%%.exe'\" | Where-Object { $_.CommandLine -match 'test_windows\.py' } | ForEach-Object { Stop-Process -Id $_.ProcessId -Force }"
