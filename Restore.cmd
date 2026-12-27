@echo off
setlocal
cd /d "%~dp0"
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\setup.ps1" -Restore
set "result=%errorlevel%"
if not "%result%"=="0" echo Setup failed. See the error above.
pause
exit /b %result%
