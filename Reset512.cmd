@echo off
reg.exe add "HKCU\Software\ModernSharedASIO" /v PreferredFramesV4 /t REG_DWORD /d 512 /f
if errorlevel 1 (echo Could not reset preferences.) else (echo Preferred ASIO block restored to 512. Restart Cubase.)
pause
