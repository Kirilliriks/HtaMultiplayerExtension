@echo off
rem collect_logs.bat - packs this game's logs and crash reports into one zip next to this file, for a player to send
rem with a bug report: the co-op's (logs\client, logs\server), every other extension's, EngineProtocol's
rem (data\engine-protocol\logs, loader.log), the game's own (the .log files next to hta.exe: exmachina.log, a Direct3D
rem wrapper's) and its crash reports (exceptions\: a dump and its logs per crash). Nothing is changed or removed.
rem It lies in the game's data\extensions\multiplayer-extension. Windows' own tar.exe (Windows 10 1803 and later)
rem makes the zip; an older Windows (7, 8, 8.1, 10 before 1803) has none, and its zip folders make it, through
rem PowerShell 2.0 or later.
setlocal
for %%I in ("%~dp0..\..\..") do set "GAME=%%~fI"
if not exist "%GAME%\hta.exe" (
    echo No hta.exe in "%GAME%": collect_logs.bat belongs in the game's data\extensions\multiplayer-extension folder.
    pause
    exit /b 1
)
set "STAMP="
for /f %%T in ('powershell -NoProfile -Command "Get-Date -Format yyyy-MM-dd_HH-mm-ss"') do set "STAMP=%%T"
if not defined STAMP set "STAMP=%RANDOM%"
set "ZIP=%~dp0logs_%STAMP%.zip"
set "LIST=%TEMP%\collect_logs_%RANDOM%.txt"
rem the paths relative to the game folder, only those that exist: tar stops at a missing one
(
    for %%F in ("%GAME%\*.log") do echo %%~nxF
    if exist "%GAME%\exceptions" echo exceptions
    if exist "%GAME%\data\engine-protocol\logs" echo data\engine-protocol\logs
    if exist "%GAME%\data\engine-protocol\loader.log" echo data\engine-protocol\loader.log
    for /d %%E in ("%GAME%\data\extensions\*") do if exist "%%E\logs" echo data\extensions\%%~nxE\logs
) > "%LIST%"
set "TAR=%SystemRoot%\System32\tar.exe"
if not exist "%TAR%" goto ShellZip
"%TAR%" -a -c -f "%ZIP%" -C "%GAME%" -T "%LIST%"
set "RESULT=%ERRORLEVEL%"
goto Packed

:ShellZip
rem The listed files are copied into a staging folder at their paths (a folder's files only: the zip folder refuses an
rem empty folder), and the staging folder's items into an empty zip through the Shell's zip folder. Its copy runs in
rem the background of this PowerShell, which waits until the zip has every item and nothing writes it any more.
set "STAGING=%TEMP%\collect_logs_%RANDOM%"
for /f "usebackq delims=" %%L in ("%LIST%") do (
    if exist "%GAME%\%%L\*" (
        robocopy "%GAME%\%%L" "%STAGING%\%%L" /s /r:0 /w:0 >nul
    ) else (
        for %%P in ("%STAGING%\%%L") do if not exist "%%~dpP" mkdir "%%~dpP"
        copy /y "%GAME%\%%L" "%STAGING%\%%L" >nul
    )
)
set "PS=$shell = New-Object -ComObject Shell.Application; $items = $shell.NameSpace($env:STAGING).Items(); $count = $items.Count;"
set "PS=%PS% [IO.File]::WriteAllBytes($env:ZIP, [byte[]](@(80, 75, 5, 6) + @(0) * 18));"
set "PS=%PS% $shell.NameSpace($env:ZIP).CopyHere($items, 4 + 16 + 1024); $deadline = (Get-Date).AddMinutes(30);"
set "PS=%PS% while ($shell.NameSpace($env:ZIP).Items().Count -lt $count) { if ((Get-Date) -gt $deadline) { exit 1 }; Start-Sleep -Milliseconds 500 }"
set "PS=%PS% while ($true) { try { [IO.File]::Open($env:ZIP, 'Open', 'ReadWrite', 'None').Close(); break }"
set "PS=%PS% catch { if ((Get-Date) -gt $deadline) { exit 1 }; Start-Sleep -Milliseconds 500 } }"
powershell -NoProfile -ExecutionPolicy Bypass -Command "%PS%"
set "RESULT=%ERRORLEVEL%"
rmdir /s /q "%STAGING%" 2>nul

:Packed
del "%LIST%"
if not "%RESULT%"=="0" (
    echo The logs could not be packed ^(error %RESULT%^).
    pause
    exit /b 1
)
echo The logs are packed into:
echo %ZIP%
echo Send this file with a description of what happened.
pause
