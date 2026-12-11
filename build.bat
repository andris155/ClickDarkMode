@echo off
setlocal enabledelayedexpansion

echo ===================================================
echo Building ClickDarkMode (WinUI 3 C++ / Windows App SDK)
echo ===================================================

cd /d "%~dp0"

:: Defaults
set "CONFIG=Release"
set "PLATFORM=x64"
set "TARGET=Build"
set "NO_PAUSE=0"
set "DO_CLEAN=0"

:: Parse arguments
:parse_args
if "%~1"=="" goto done_args

if /i "%~1"=="Release" (
    set "CONFIG=Release"
) else if /i "%~1"=="Debug" (
    set "CONFIG=Debug"
) else if /i "%~1"=="x64" (
    set "PLATFORM=x64"
) else if /i "%~1"=="ARM64" (
    set "PLATFORM=ARM64"
) else if /i "%~1"=="clean" (
    set "TARGET=Rebuild"
    set "DO_CLEAN=1"
) else if /i "%~1"=="--clean" (
    set "TARGET=Rebuild"
    set "DO_CLEAN=1"
) else if /i "%~1"=="-c" (
    set "TARGET=Rebuild"
    set "DO_CLEAN=1"
) else if /i "%~1"=="rebuild" (
    set "TARGET=Rebuild"
    set "DO_CLEAN=1"
) else if /i "%~1"=="--rebuild" (
    set "TARGET=Rebuild"
    set "DO_CLEAN=1"
) else if /i "%~1"=="--no-pause" (
    set "NO_PAUSE=1"
) else if /i "%~1"=="-no-pause" (
    set "NO_PAUSE=1"
) else if /i "%~1"=="-h" (
    goto show_help
) else if /i "%~1"=="--help" (
    goto show_help
) else if /i "%~1"=="/?" (
    goto show_help
) else (
    echo [ERROR] Unknown argument: %~1
    echo Run "build.bat --help" for usage.
    exit /b 1
)
shift
goto parse_args

:show_help
echo Usage: build.bat [Configuration] [Platform] [Options]
echo.
echo Configurations:  Release (default), Debug
echo Platforms:       x64 (default), ARM64
echo.
echo Options:
echo   clean, -c, --clean, rebuild   Perform a clean rebuild (/t:Rebuild)
echo   --no-pause                    Do not pause at script completion
echo   -h, --help, /?                Display this help message
exit /b 0

:done_args
echo Configuration : %CONFIG%
echo Platform      : %PLATFORM%
echo Target        : %TARGET%
echo.

:: Locate MSBuild via vswhere (prefer 64-bit amd64 MSBuild)
set "MSBUILD="
set "VSWHERE="

if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" (
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
) else if exist "%ProgramFiles%\Microsoft Visual Studio\Installer\vswhere.exe" (
    set "VSWHERE=%ProgramFiles%\Microsoft Visual Studio\Installer\vswhere.exe"
)

if not "%VSWHERE%"=="" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\amd64\MSBuild.exe`) do (
        if exist "%%i" if "!MSBUILD!"=="" set "MSBUILD=%%i"
    )
    if "!MSBUILD!"=="" (
        for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe`) do (
            if exist "%%i" if "!MSBUILD!"=="" set "MSBUILD=%%i"
        )
    )
)

:: Check if msbuild is in PATH
if "%MSBUILD%"=="" (
    for /f "tokens=*" %%i in ('where msbuild 2^>nul') do (
        if exist "%%i" if "!MSBUILD!"=="" set "MSBUILD=%%i"
    )
)

:: Fallback check for known Visual Studio paths
if "%MSBUILD%"=="" (
    if exist "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\amd64\MSBuild.exe" (
        set "MSBUILD=C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\amd64\MSBuild.exe"
    ) else if exist "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe" (
        set "MSBUILD=C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe"
    ) else if exist "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\amd64\MSBuild.exe" (
        set "MSBUILD=C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\amd64\MSBuild.exe"
    ) else if exist "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe" (
        set "MSBUILD=C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe"
    ) else if exist "C:\Program Files\Microsoft Visual Studio\2022\Professional\MSBuild\Current\Bin\amd64\MSBuild.exe" (
        set "MSBUILD=C:\Program Files\Microsoft Visual Studio\2022\Professional\MSBuild\Current\Bin\amd64\MSBuild.exe"
    ) else if exist "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\MSBuild\Current\Bin\amd64\MSBuild.exe" (
        set "MSBUILD=C:\Program Files\Microsoft Visual Studio\2022\Enterprise\MSBuild\Current\Bin\amd64\MSBuild.exe"
    )
)

if "%MSBUILD%"=="" (
    echo [ERROR] MSBuild.exe could not be found.
    echo Please make sure Visual Studio 2022 or higher with C++ tools is installed.
    if "%NO_PAUSE%"=="0" pause
    exit /b 1
)

echo Using MSBuild : "%MSBUILD%"
echo.

set "OUTPUT_DIR=%~dp0bin\%PLATFORM%\%CONFIG%"
set "OUTPUT_EXE=%OUTPUT_DIR%\ClickDarkMode.exe"

:: Stop any running ClickDarkMode instance cleanly first to prevent file locking during link
tasklist /FI "IMAGENAME eq ClickDarkMode.exe" 2>nul | find /I "ClickDarkMode.exe" >nul
if %ERRORLEVEL% equ 0 (
    echo Stopping running ClickDarkMode instance...
    if exist "%OUTPUT_EXE%" "%OUTPUT_EXE%" --exit >nul 2>&1
    ping -n 2 127.0.0.1 >nul
    tasklist /FI "IMAGENAME eq ClickDarkMode.exe" 2>nul | find /I "ClickDarkMode.exe" >nul
    if !ERRORLEVEL! equ 0 (
        taskkill /F /IM ClickDarkMode.exe >nul 2>&1
        ping -n 2 127.0.0.1 >nul
    )
)

:: Restore NuGet packages if packages directory is missing
set "NEED_RESTORE=0"
if not exist "%~dp0packages" set "NEED_RESTORE=1"

if "%NEED_RESTORE%"=="1" (
    echo Restoring NuGet packages...
    if exist "%~dp0nuget.exe" (
        "%~dp0nuget.exe" restore "%~dp0ClickDarkMode.sln"
    ) else (
        where nuget >nul 2>&1
        if !ERRORLEVEL! equ 0 (
            nuget restore "%~dp0ClickDarkMode.sln"
        ) else (
            echo [WARNING] nuget.exe not found. Build may fail if packages are missing.
        )
    )
)

:: If clean/rebuild was requested, clean the target intermediate obj directory
if "%DO_CLEAN%"=="1" (
    set "INT_DIR=%~dp0obj\%PLATFORM%\%CONFIG%"
    if exist "!INT_DIR!" (
        echo Cleaning intermediate files in "!INT_DIR!"...
        rd /s /q "!INT_DIR!" 2>nul
    )
)

:: Build project
echo Starting build (%TARGET%)...
"%MSBUILD%" "%~dp0ClickDarkMode.vcxproj" /p:Configuration=%CONFIG% /p:Platform=%PLATFORM% /t:%TARGET% /m

if %ERRORLEVEL% neq 0 (
    echo.
    echo [ERROR] Build failed with exit code %ERRORLEVEL%.
    if "%NO_PAUSE%"=="0" pause
    exit /b %ERRORLEVEL%
)

:: Copy new or updated icons (lang files and resources.pri are handled by MSBuild targets)
xcopy /y /d "%~dp0resources\*.ico" "%OUTPUT_DIR%\" >nul

:: Copy MSVC Runtime DLLs app-locally only if missing, to keep the app self-contained without slowing incremental builds
if exist "%OUTPUT_DIR%\vcruntime140.dll" goto skip_crt
set "CDM_MSBUILD=%MSBUILD%"
set "CDM_PLATFORM=%PLATFORM%"
set "CDM_OUTPUT_DIR=%OUTPUT_DIR%"
powershell -NoProfile -ExecutionPolicy Bypass -Command "$redistRoots = @(); $p = Split-Path $env:CDM_MSBUILD -Parent; while ($p) { $cand = Join-Path $p 'VC\Redist\MSVC'; if (Test-Path $cand) { $redistRoots += Get-Item $cand; break }; $parent = Split-Path $p -Parent; if ($parent -eq $p) { break }; $p = $parent }; if (-not $redistRoots) { $redistRoots = Get-ChildItem 'C:\Program Files\Microsoft Visual Studio\*\*\VC\Redist\MSVC' -Directory -ErrorAction SilentlyContinue }; foreach ($r in $redistRoots) { $crt = Get-ChildItem $r.FullName -Directory | Where-Object { $_.Name -match '^14\.' } | ForEach-Object { Get-ChildItem (Join-Path $_.FullName $env:CDM_PLATFORM) -Directory -Filter '*CRT*' } | Where-Object { Test-Path $_.FullName -and $_.FullName -notmatch 'debug' } | Select-Object -First 1; if ($crt) { Copy-Item (Join-Path $crt.FullName '*.dll') $env:CDM_OUTPUT_DIR -Force; break } }" >nul 2>&1
:skip_crt

echo.
echo ===================================================
echo [SUCCESS] Build completed successfully!
echo Binary located at:
echo "%OUTPUT_EXE%"
echo ===================================================

:: Check if launched from Explorer (interactive double-click)
set "CMDLINE_SAFE=!cmdcmdline:"=!"
echo "!CMDLINE_SAFE!" | findstr /i /c:"/c" >nul
if %ERRORLEVEL% equ 0 if "%NO_PAUSE%"=="0" (
    echo.
    pause
)

endlocal
exit /b 0
