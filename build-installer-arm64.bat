@echo off
setlocal
cd /d "%~dp0"

echo ===================================================
echo Building ClickDarkMode ARM64 MSI Installer
echo ===================================================
echo.

call "%~dp0build-installer.bat" arm64 %*

endlocal
