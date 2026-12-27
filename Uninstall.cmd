@echo off
setlocal
cd /d "%~dp0"
echo Remove Modern Shared Audio for this PC, including installed versions,
echo your settings, timing profiles, debug log and local installer build files.
echo Close all audio hosts first. The source folder will be kept.
choice /C YN /N /M "Uninstall Modern Shared Audio? [Y/N] "
if not "%errorlevel%"=="1" exit /b 0
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\uninstall.ps1"
set "result=%errorlevel%"
if not "%result%"=="0" echo Removal incomplete. See the error above.
pause
exit /b %result%
