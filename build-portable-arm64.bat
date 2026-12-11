@echo off
setlocal
cd /d "%~dp0"

echo ===================================================
echo Packaging ClickDarkMode ARM64 Portable ZIP
echo ===================================================
echo.

:: Ensure ARM64 binary exists
if not exist "%~dp0bin\ARM64\Release\ClickDarkMode.exe" (
    echo [INFO] ARM64 binary not found. Building ARM64 project first...
    call "%~dp0build-arm64.bat" --no-pause
    if not exist "%~dp0bin\ARM64\Release\ClickDarkMode.exe" (
        echo [ERROR] ARM64 build failed. Cannot generate portable package.
        if not "%~1"=="--no-pause" pause
        exit /b 1
    )
)

call "%~dp0build-portable.bat" arm64 %*

endlocal
