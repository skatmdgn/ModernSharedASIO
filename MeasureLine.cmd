@echo off
setlocal
cd /d "%~dp0build-v03\Release" || exit /b 1
modern_asio_host_smoke.exe "%cd%\ModernSharedASIO.dll" --measure-line
pause
