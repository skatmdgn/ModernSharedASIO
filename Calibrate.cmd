@echo off
setlocal
cd /d "%~dp0build-v03\Release" || exit /b 1
echo Close Cubase first. This checks your current output silently for 12 seconds.
modern_asio_host_smoke.exe "%cd%\ModernSharedASIO.dll" --clock
pause
