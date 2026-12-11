@echo off
setlocal
cd /d "%~dp0"

echo ===================================================
echo Building ClickDarkMode (ARM64 Release)
echo ===================================================
echo.

call "%~dp0build.bat" Release ARM64 %*

endlocal
