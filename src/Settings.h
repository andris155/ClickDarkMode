#pragma once

#include <string>
#include <windows.h>

struct AppSettings {
    std::wstring language = L"default";
    int appTheme = 0; // 0 = Follow Windows (app), 1 = Dark, 2 = Light
    int trayMenuTheme = 0; // 0 = Follow Windows (system), 1 = Dark, 2 = Light
    bool transparencyEnabled = true;

    std::wstring target = L"Both"; // "Both", "Apps", "System"
    int toggleDelayMs = 500;
    bool darkOnBattery = false;       // Switch to dark mode when running on battery only
    bool darkOnEnergySaver = false;   // Switch to dark mode when Energy Saver is enabled

    // Auto Updater (GitHub Releases)
    bool autoCheckUpdates = true;
    long long lastUpdateCheckUnix = 0;
    std::wstring skippedUpdateVersion;
    std::wstring cliSimulateVersionOverride;

    int trayIconMode = 0;             // 0 = Follow Windows (system) [Default], 1 = Custom, 2 = Disabled (program icon)
    bool dualIcons = true;
    std::wstring iconFile = L"sun.ico";
    int iconNumber = 1;
    std::wstring darkIconFile = L"moon.ico";
    int darkIconNumber = 1;

    bool hotkeyEnabled = false;
    bool forceHotkeysEnabled = false;
    std::wstring hotkey = L"^!t";
    std::wstring darkHotkey = L"^!d";
    std::wstring lightHotkey = L"^!l";

    bool osdHotkeyEnabled = true;      // Show OSD banner on toggle shortcut (default: true)
    bool osdForceHotkeyEnabled = true; // Show OSD banner on force dark/light shortcut (default: true)
    bool osdIconClickEnabled = true;  // Show OSD banner on tray icon click (default: true)
    int osdTimeoutMs = 2000;          // OSD banner duration in ms (default: 2000)
    int osdTheme = 0;                 // 0 = Follow the theme (default), 1 = Dark, 2 = Light
    bool osdSuppressOnDnd = false;    // Suppress OSD banner when Windows Do Not Disturb is active (default: false)
    bool osdAnimationEnabled = true;  // Show OSD pop-in/pop-out slide animation (default: true)
    bool osdAboveWindowsOsd = false;  // Position OSD above the default Windows 11 OSD location (default: false)

    // Schedule
    int scheduleMode = 0;             // 0 = Disabled, 1 = Custom Time, 2 = Sunrise / Sunset
    int scheduleSunSource = 0;        // 0 = Location service, 1 = Geographic coordinates
    int scheduleLightHour = 7;
    int scheduleLightMinute = 0;
    int scheduleDarkHour = 20;
    int scheduleDarkMinute = 0;
    double scheduleLatitude = 47.4979; // Default: Budapest
    double scheduleLongitude = 19.0402;
    int scheduleSunriseOffset = 0;    // Sunrise offset in minutes (-180 to +180, default: 0)
    int scheduleSunsetOffset = 0;     // Sunset offset in minutes (-180 to +180, default: 0)
    bool scheduleShowOsd = true;      // Show OSD banner on scheduled switch
    bool scheduleDeferFullscreen = true; // Defer scheduled switch in fullscreen/presentation mode

    // Settings Window Placement & Runtime State
    bool settingsWindowHasPlacement = false;
    int settingsWindowX = 0;
    int settingsWindowY = 0;
    int settingsWindowWidth = 0;
    int settingsWindowHeight = 0;
    bool settingsWindowMaximized = false;
    bool restoreColorPrevalenceOnDark = false;

    void Load();
    void Save();
    void ResetToDefaults();
    bool ExportToFile(const std::wstring& filePath) const;
    bool ImportFromFile(const std::wstring& filePath);
};

extern AppSettings g_Settings;

namespace Config {
    std::wstring GetIniFilePath();
    bool IsInstalledInProgramFiles();
    bool IsStartWithWindowsEnabled();
    bool SetStartWithWindows(bool enable);
}
