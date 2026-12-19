# ClickDarkMode

<p align="center">
  <img src="assets/program-icon.png" alt="ClickDarkMode Logo" width="128" height="128" /><br/>
  <strong>Lightweight, modern Windows 11 system tray dark and light mode switcher utility</strong><br/><br/>
  <img src="https://img.shields.io/badge/Platform-Windows%2011%20%7C%2010-0078D4" alt="Platform" />
  <img src="https://img.shields.io/badge/Framework-WinUI%203-0078D4" alt="Framework" />
  <img src="https://img.shields.io/badge/Architecture-x64%20%7C%20ARM64-success" alt="Architecture" />
  <img src="https://img.shields.io/badge/License-MIT-lightgrey" alt="License" />
  <img src="https://img.shields.io/badge/Made%20With-Vibecoding-purple" alt="Vibecoded" />
</p>

> **Note:** This is a vibecoded application (built and refined with AI assistance).

<p align="center">
  <a href="#overview">Overview</a> •
  <a href="#screenshots">Screenshots</a> •
  <a href="#features">Features</a> •
  <a href="#building-from-source">Building</a> •
  <a href="#packaging--distribution">Packaging</a> •
  <a href="#license">License</a>
</p>

---

## Overview

**ClickDarkMode** is a native, ultra-lightweight Windows 11 system tray utility designed to effortlessly switch between **Dark and Light mode** for Applications and the Windows System UI (Taskbar, Start Menu, Shell).

Built with **C++20 / C++/WinRT** and **WinUI 3** (Windows App SDK), it features a modern Windows 11 Fluent Settings interface with Mica backdrops, custom tray icons, global keyboard shortcuts, On-Screen Display (OSD) notification banners, automated scheduling (Custom Times & offline NOAA Solar Sunrise/Sunset calculation).

---

## Screenshots

### Settings Window
*Fluent WinUI 3 configuration interface with Mica backdrop, instant search, custom tray icons, hotkey assignment, and offline solar scheduling.*

| Dark Mode | Light Mode |
| :---: | :---: |
| ![Settings Window (Dark Mode)](assets/SettingsDarkMode.png) | ![Settings Window (Light Mode)](assets/SettingsLightMode.png) |

### System Tray
*Direct taskbar switching with mode-adaptive tray icons and native WinUI 3 flyout menu.*

| Dark Mode | Light Mode |
| :---: | :---: |
| ![System Tray (Dark Mode)](assets/TrayIconMoon.png) | ![System Tray (Light Mode)](assets/TrayIconSun.png) |

### On-Screen Display (OSD)
*Modern Windows 11 floating banner with smooth animations for real-time mode transitions.*

| Dark Mode | Light Mode |
| :---: | :---: |
| ![OSD Banner (Dark Mode)](assets/OSDDarkMode.png) | ![OSD Banner (Light Mode)](assets/OSDLightMode.png) |

---

## Features

### 1. Fluent WinUI 3 Settings (ClickBrightness Design)
- Modern Windows 11 Mica backdrop (`transparencyEnabled`) with automatic dark/light mode adaptation and solid color fallbacks.
- Custom draggable title bar with navigation toggle button, embedded application icon, title, and responsive instant search box (`SettingsSearchBox`).
- Adaptive Fluent `NavigationView` (`Expanded`, `Compact`, and `Minimal` overlay modes with a `500×400` DIP minimum window size) organized into 5 intuitive pages:
  - **General:** Language selection, Application Color Mode (Follow Windows, Dark, Light), Tray Menu Mode, Mica transparency toggle, Mode Switch Target (Both, Apps Only, Windows Only), double-click cooldown delay, OSD settings (auto-hide duration, theme, slide animation toggle, Do Not Disturb suppression), Start with Windows toggle (disabled by default, available when installed in Program Files), and factory reset.
  - **Tray Icon:** Tray Icon Mode ComboBox (Follow Windows [System] by default, Custom, Disabled [Use Program Icon]), Separate Light & Dark icon mode toggle, Show OSD banner on tray click (enabled by default), and unified Custom Icon cards with `Browse...` (`.ico`/`.dll`/`.exe`) and colored preset ComboBoxes (Sun variants including Black, Red, Orange, Green, Teal, Blue, Purple, Pink, Gray, Star, Monitor; Moon variants including Yellow, Red, Orange, Green, Teal, Purple, Pink, Gray, Monitor Dark).
  - **Shortcuts:** Independent **Enable Shortcut** (Toggle, default `Ctrl + Alt + T`) and **Force Dark / Light Shortcuts** (`Ctrl + Alt + D` / `Ctrl + Alt + L`) toggles, interactive key combination capture buttons, separate **Show On-Screen Display (OSD)** toggles for Toggle vs. Force shortcuts, conflict detection, and **Reset Hotkeys**.
  - **Schedule:** Automated dark/light mode transitions with 3 modes:
    - *Disabled (Manual only)*
    - *Custom Time Schedule:* Independent 24-hour TimePickers for Light Mode Start Time and Dark Mode Start Time.
    - *Sunrise / Sunset Sync:* Calculates local solar sunrise and sunset times based on coordinates with 100% offline NOAA astronomical zenith mathematics (including polar day/night handling). Includes one-click Auto-Detect via Windows Location API, global city preset ComboBox (30 major world cities), sunrise/sunset minute offsets, and live today's solar preview.
    - *Show OSD On Scheduled Switch* & *Defer in Fullscreen / Presentation* (enabled by default, delaying automatic switches while a fullscreen app, game, or presentation is active): Automatically hidden when scheduling is disabled.
    - *Power & Battery:* Optional rules to automatically switch to dark mode on battery or when Windows Energy Saver is enabled.
  - **About:** Version info, application description, technology stack details, and license.

### 2. Modern On-Screen Display (OSD)
- Displays a sleek, non-intrusive floating Fluent banner on the Windows main display confirming mode transitions (Dark/Light) and target scope.
- Configurable auto-hide timeout (500 ms to 5000 ms, default 2000 ms), theme (`Follow the theme`, `Dark`, `Light`), slide animation toggle (enabled by default), and Do Not Disturb suppression.
- Independent visibility toggles for Tray Click, Toggle Shortcut, Force Dark/Light Shortcuts, and Scheduled switches.

### 3. Native WinUI 3 Tray Menu
- Uses a borderless 1×1 topmost anchor window to display a native WinUI 3 `MenuFlyout` positioned above the taskbar icon.
- Left-click directly toggles between Dark and Light mode (guarded by an accidental double-click cooldown).
- Right-click opens the menu:
  - **Toggle Mode** (shows `(Mixed)` when Apps and Windows are out of sync)
  - **Mode** submenu (**Dark Mode** / **Light Mode** with active mode checkmark)
  - **Target** submenu (**Apps & Windows** / **Apps Only** / **Windows Only**)
  - Separator
  - **Settings...**
  - Separator
  - **ClickDarkMode version**
  - **Exit**

### 4. Multi-Architecture Support (x64 & ARM64)
- Native 64-bit Intel/AMD (`x64`) build.
- Native 64-bit ARM (`ARM64`) build optimized for Qualcomm Snapdragon X Elite, Microsoft Surface Pro, and Windows on ARM devices.

### 5. Full Multilingual Localization
- Built-in dynamic localization supporting English (`en-US`) and Hungarian (`hu-HU`).
- Switchable on the fly without restarting the application.

### 6. Portable Mode & Safe Autorun
- When running from a portable folder (or when `portable.txt` is present), settings (`settings.ini`) are stored directly in the application folder rather than in `%LocalAppData%`.
- Automatically prevents broken autorun registry entries when running portably; *Start with Windows* is safely enabled when installed in `Program Files`.

### 7. Command-Line Interface (CLI)
ClickDarkMode supports deterministic command-line switches for scripting, automation, Stream Deck buttons, and Task Scheduler:

| Option | Shorthand | Description |
| :--- | :--- | :--- |
| `--dark` | `-d` | Switch explicitly to Dark Mode |
| `--light` | `-l` | Switch explicitly to Light Mode |
| `--toggle` | `-t` | Toggle between Dark and Light Mode |
| `--no-osd` | `-no-osd`, `/no-osd` | Suppress the OSD banner for the CLI action (`--dark`, `--light`, `--toggle`) |
| `--status` | — | Show current theme and schedule status |
| `--settings` | `-s` | Open the Settings window |
| `--exit` | `-e` | Close any running ClickDarkMode instance |
| `--help` | `-h`, `/?` | Display command-line usage dialog |

*All commands work both from a cold start (launching the utility into the tray) and while already running (signaled via low-latency inter-process communication).*

---

## Building from Source

### Prerequisites
- Windows 10 (1809+) or Windows 11
- Visual Studio 2022 (or higher) with the following workloads:
  - **Desktop development with C++**
  - **C++ (v143 / v145) Universal Windows Platform tools**
  - **Windows 11 SDK** (10.0.26100.0 or higher)
  - **MSVC v143/v145 - VS 2022 C++ ARM64 build tools** (optional, for ARM64 builds)
- Optional: NuGet CLI (`winget install Microsoft.NuGet`, or `nuget.exe` in the repo root / `PATH`) for CLI builds — `nuget.exe` and `packages/` are not included in the repository
- Optional: .NET SDK / WiX Toolset v7 (if creating MSI installers; `build-installer.bat` can install WiX v7.0.1 automatically; requires accepting the OSMF EULA via `wix eula accept wix7`)

---

### Option A: Building with Batch Scripts (Recommended)

> **First-time build:** `nuget.exe` and `packages/` are not included in the repository. If `packages/` is missing, `build.bat` will automatically run `nuget restore ClickDarkMode.sln` when NuGet CLI is installed (e.g. `winget install Microsoft.NuGet`), or you can restore packages by building once in Visual Studio.

Run from a normal Command Prompt or double-click the script (no Developer Command Prompt required):

- **x64 Release (default):**
  ```cmd
  build.bat
  ```
- **ARM64 Release:**
  ```cmd
  build-arm64.bat
  ```
- **Common options:**
  ```cmd
  build.bat Debug x64 --no-pause
  build.bat Release ARM64 --clean --no-pause
  ```

`build.bat` automatically locates `MSBuild.exe` via `vswhere`, restores `packages\` with `nuget.exe` if missing, copies icons, and bundles the MSVC CRT DLLs into the output folder.

---

### Option B: Building with Visual Studio

1. Open `ClickDarkMode.sln` in **Visual Studio 2022** (or newer).
2. Select your desired build configuration and platform:
   - **Configuration:** `Release` (or `Debug`)
   - **Platform:** `x64` or `ARM64`
3. Visual Studio will automatically restore the required NuGet packages into `packages\` (defined in `packages.config`). If not, right-click the solution in Solution Explorer and select **Restore NuGet Packages**.
4. Press `Ctrl + Shift + B` (or select **Build > Build Solution**).

The compiled binary will be placed in:
- **x64:** `bin\x64\Release\ClickDarkMode.exe`
- **ARM64:** `bin\ARM64\Release\ClickDarkMode.exe`

---

### Option C: Building via Command Line (MSBuild)

Open **Developer Command Prompt for VS 2022** or **Developer PowerShell**, navigate to the project directory, and run:

1. **Restore NuGet packages:**
   ```cmd
   nuget restore ClickDarkMode.sln
   ```

2. **Compile the project:**
   - **For 64-bit Intel/AMD (x64):**
     ```cmd
     msbuild ClickDarkMode.sln /p:Configuration=Release /p:Platform=x64
     ```
   - **For 64-bit ARM (ARM64):**
     ```cmd
     msbuild ClickDarkMode.sln /p:Configuration=Release /p:Platform=ARM64
     ```
   - **Clean rebuild:**
     Add `/t:Rebuild` to any of the commands above.

---

### Post-Build Setup (Running Standalone / Portable)

When running the application directly from the build output directory (`bin\x64\Release\` or `bin\ARM64\Release\`), ensure the required language and resource files are present:

```cmd
:: Copy localization files and resources
xcopy /y /e /i lang bin\x64\Release\lang\
if not exist bin\x64\Release\resources mkdir bin\x64\Release\resources
xcopy /y /e /i resources bin\x64\Release\resources\
copy /y resources\*.ico bin\x64\Release\
copy /y bin\x64\Release\ClickDarkMode.pri bin\x64\Release\resources.pri
```

To enable **Portable Mode** (storing settings in the application folder instead of `%LocalAppData%`), create an empty `portable.txt` in the binary directory:
```cmd
type nul > bin\x64\Release\portable.txt
```

---

## Packaging & Distribution

### 1. Portable ZIP Package
Use the included batch scripts (after building the target architecture, or let `build-portable-arm64.bat` build ARM64 if missing):
- **x64 (default):**
  ```cmd
  build-portable.bat
  ```
- **ARM64:**
  ```cmd
  build-portable-arm64.bat
  ```
- **Both x64 & ARM64:**
  ```cmd
  build-portable.bat all
  ```

This generates `bin\ClickDarkMode-<version>-<arch>-portable.zip` with `portable.txt`, `lang\`, icons, `LICENSE`, and `README.md` included.

### 2. MSI Installer (WiX Toolset v7)
Use the included batch scripts (which automatically run an incremental build, install WiX v7.0.1 / extensions if missing, and build the MSI; first-time users must review https://wixtoolset.org/osmf/ and run `wix eula accept wix7`):
- **x64 (default):**
  ```cmd
  build-installer.bat
  ```
- **ARM64:**
  ```cmd
  build-installer-arm64.bat
  ```
- **Both x64 & ARM64:**
  ```cmd
  build-installer.bat all
  ```

The installer (`bin\ClickDarkMode-<version>-<arch>.msi`) features per-machine installation into `C:\Program Files\ClickDarkMode`, Start Menu and optional Desktop shortcuts, and running-process detection.

---

## License

This project is licensed under the [MIT License](LICENSE).
