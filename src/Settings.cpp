#include "pch.h"
#include "Settings.h"
#include "LocalizationManager.h"
#include <cmath>

AppSettings g_Settings;

namespace Config {

std::wstring GetIniFilePath() {
    // If running in portable mode (settings.ini or portable.txt exists next to exe), keep settings app-local
    wchar_t exePath[MAX_PATH] = { 0 };
    DWORD len = GetModuleFileNameW(NULL, exePath, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        std::wstring exeDir(exePath);
        size_t slash = exeDir.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            exeDir = exeDir.substr(0, slash);
        }
        std::wstring localIni = exeDir + L"\\settings.ini";
        std::wstring portableMarker = exeDir + L"\\portable.txt";

        if (GetFileAttributesW(portableMarker.c_str()) != INVALID_FILE_ATTRIBUTES ||
            (!IsInstalledInProgramFiles() &&
             GetFileAttributesW(localIni.c_str()) != INVALID_FILE_ATTRIBUTES)) {
            return localIni;
        }
    }

    PWSTR pKnownPath = NULL;
    std::wstring appDataDir;

    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, NULL, &pKnownPath))) {
        appDataDir = std::wstring(pKnownPath) + L"\\ClickDarkMode";
        CoTaskMemFree(pKnownPath);
    } else {
        wchar_t envBuf[MAX_PATH] = { 0 };
        DWORD envLen = GetEnvironmentVariableW(L"LOCALAPPDATA", envBuf, MAX_PATH);
        if (envLen > 0 && envLen < MAX_PATH && envBuf[0] != L'\0') {
            appDataDir = std::wstring(envBuf) + L"\\ClickDarkMode";
        } else {
            appDataDir = L".";
        }
    }

    CreateDirectoryW(appDataDir.c_str(), NULL);
    return appDataDir + L"\\settings.ini";
}

bool IsInstalledInProgramFiles() {
    wchar_t exePath[MAX_PATH] = { 0 };
    DWORD len = GetModuleFileNameW(NULL, exePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return false;

    auto checkFolder = [&](REFKNOWNFOLDERID rfid) -> bool {
        PWSTR pPath = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(rfid, 0, NULL, &pPath)) && pPath) {
            std::wstring folder = pPath;
            CoTaskMemFree(pPath);
            if (!folder.empty() && folder.back() != L'\\') folder += L'\\';
            if (folder.length() <= wcslen(exePath) && _wcsnicmp(exePath, folder.c_str(), folder.length()) == 0) {
                return true;
            }
        }
        return false;
    };

    if (checkFolder(FOLDERID_ProgramFiles)) return true;
    if (checkFolder(FOLDERID_ProgramFilesX86)) return true;
    if (checkFolder(FOLDERID_ProgramFilesX64)) return true;

    // Fallback: check environment variables ProgramFiles, ProgramFiles(x86), ProgramW6432
    auto checkEnvFolder = [&](const wchar_t* envName) -> bool {
        wchar_t envBuf[MAX_PATH] = { 0 };
        DWORD envLen = GetEnvironmentVariableW(envName, envBuf, MAX_PATH);
        if (envLen > 0 && envLen < MAX_PATH && envBuf[0] != L'\0') {
            std::wstring pf = envBuf;
            if (!pf.empty() && pf.back() != L'\\') pf += L'\\';
            if (!pf.empty() && pf.length() <= wcslen(exePath) && _wcsnicmp(exePath, pf.c_str(), pf.length()) == 0) {
                return true;
            }
        }
        return false;
    };
    if (checkEnvFolder(L"ProgramFiles")) return true;
    if (checkEnvFolder(L"ProgramFiles(x86)")) return true;
    if (checkEnvFolder(L"ProgramW6432")) return true;

    // Also recognize custom MSI install directories recorded by the installer.
    auto checkInstalledRegDir = [&](REGSAM viewFlag) -> bool {
        HKEY hKey = NULL;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"Software\\andris155\\ClickDarkMode", 0, KEY_READ | viewFlag, &hKey) != ERROR_SUCCESS) {
            return false;
        }
        DWORD type = 0;
        DWORD size = 0;
        LONG res = RegQueryValueExW(hKey, L"InstallDir", NULL, &type, NULL, &size);
        if (res != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || size < sizeof(wchar_t)) {
            RegCloseKey(hKey);
            return false;
        }
        std::wstring installDir(size / sizeof(wchar_t), L'\0');
        res = RegQueryValueExW(hKey, L"InstallDir", NULL, &type, reinterpret_cast<LPBYTE>(installDir.data()), &size);
        RegCloseKey(hKey);
        if (res != ERROR_SUCCESS) {
            return false;
        }
        while (!installDir.empty() && installDir.back() == L'\0') installDir.pop_back();
        if (installDir.empty()) return false;
        if (installDir.back() != L'\\' && installDir.back() != L'/') installDir += L'\\';

        std::wstring exeDir(exePath, len);
        size_t slash = exeDir.find_last_of(L"\\/");
        if (slash == std::wstring::npos) return false;
        exeDir.resize(slash + 1);
        return (_wcsicmp(exeDir.c_str(), installDir.c_str()) == 0);
    };
    if (checkInstalledRegDir(KEY_WOW64_64KEY)) return true;
    if (checkInstalledRegDir(0)) return true;

    return false;
}

bool IsStartWithWindowsEnabled() {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        wchar_t path[MAX_PATH] = { 0 };
        DWORD size = sizeof(path);
        DWORD type = REG_SZ;
        LONG res = RegQueryValueExW(hKey, L"ClickDarkMode", NULL, &type, (LPBYTE)path, &size);
        RegCloseKey(hKey);
        return (res == ERROR_SUCCESS && wcslen(path) > 0);
    }
    return false;
}

bool SetStartWithWindows(bool enable) {
    if (!IsInstalledInProgramFiles()) {
        return false;
    }

    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS) {
        if (enable) {
            wchar_t exePath[MAX_PATH] = { 0 };
            DWORD exeLen = GetModuleFileNameW(NULL, exePath, MAX_PATH);
            if (exeLen == 0 || exeLen >= MAX_PATH) {
                RegCloseKey(hKey);
                return false;
            }
            std::wstring quoted = L"\"" + std::wstring(exePath) + L"\"";
            LONG res = RegSetValueExW(hKey, L"ClickDarkMode", 0, REG_SZ,
                (const BYTE*)quoted.c_str(), (DWORD)((quoted.length() + 1) * sizeof(wchar_t)));
            RegCloseKey(hKey);
            return (res == ERROR_SUCCESS);
        } else {
            LONG res = RegDeleteValueW(hKey, L"ClickDarkMode");
            RegCloseKey(hKey);
            return (res == ERROR_SUCCESS || res == ERROR_FILE_NOT_FOUND);
        }
    }
    return false;
}

} // namespace Config

namespace {

std::wstring g_lastSavedIniPath;
std::wstring g_lastSavedIniContent;

struct IniSections {
    bool hasSettings = false;
    bool hasSchedule = false;
};

IniSections GetRecognizedIniSections(const std::wstring& iniPath) {
    IniSections result;
    WritePrivateProfileStringW(NULL, NULL, NULL, iniPath.c_str()); // Flush cache
    wchar_t sections[4096] = { 0 };
    DWORD chars = GetPrivateProfileSectionNamesW(sections, 4096, iniPath.c_str());
    if (chars == 0) {
        return result;
    }

    const wchar_t* p = sections;
    while (*p != L'\0') {
        if (_wcsicmp(p, L"Settings") == 0) {
            result.hasSettings = true;
        } else if (_wcsicmp(p, L"Schedule") == 0) {
            result.hasSchedule = true;
        }
        p += wcslen(p) + 1;
    }
    return result;
}

std::wstring SerializeIni(const AppSettings& s, bool includeState) {
    std::wstring content;
    content.reserve(1024);
    content += L"\xFEFF"; // UTF-16LE BOM for GetPrivateProfile* Unicode support
    content += L"[Settings]\r\n";
    content += L"Language=" + s.language + L"\r\n";
    content += L"AppTheme=" + std::to_wstring(s.appTheme) + L"\r\n";
    content += L"TrayMenuTheme=" + std::to_wstring(s.trayMenuTheme) + L"\r\n";
    content += L"TransparencyEnabled=" + std::wstring(s.transparencyEnabled ? L"1" : L"0") + L"\r\n";
    content += L"Target=" + s.target + L"\r\n";
    content += L"ToggleDelayMs=" + std::to_wstring(s.toggleDelayMs) + L"\r\n";
    content += L"TrayIconMode=" + std::to_wstring(s.trayIconMode) + L"\r\n";
    content += L"DualIcons=" + std::wstring(s.dualIcons ? L"1" : L"0") + L"\r\n";
    content += L"IconFile=" + s.iconFile + L"\r\n";
    content += L"IconNumber=" + std::to_wstring(s.iconNumber) + L"\r\n";
    content += L"DarkIconFile=" + s.darkIconFile + L"\r\n";
    content += L"DarkIconNumber=" + std::to_wstring(s.darkIconNumber) + L"\r\n";
    content += L"Hotkey=" + s.hotkey + L"\r\n";
    content += L"DarkHotkey=" + s.darkHotkey + L"\r\n";
    content += L"LightHotkey=" + s.lightHotkey + L"\r\n";
    content += L"HotkeyEnabled=" + std::wstring(s.hotkeyEnabled ? L"1" : L"0") + L"\r\n";
    content += L"ForceHotkeysEnabled=" + std::wstring(s.forceHotkeysEnabled ? L"1" : L"0") + L"\r\n";
    content += L"ShowOsdOnHotkey=" + std::wstring(s.osdHotkeyEnabled ? L"1" : L"0") + L"\r\n";
    content += L"ShowOsdOnForceHotkey=" + std::wstring(s.osdForceHotkeyEnabled ? L"1" : L"0") + L"\r\n";
    content += L"ShowOsdOnTrayClick=" + std::wstring(s.osdIconClickEnabled ? L"1" : L"0") + L"\r\n";
    content += L"OsdTimeoutMs=" + std::to_wstring(s.osdTimeoutMs) + L"\r\n";
    content += L"OsdTheme=" + std::to_wstring(s.osdTheme) + L"\r\n";
    content += L"SuppressOsdOnDoNotDisturb=" + std::wstring(s.osdSuppressOnDnd ? L"1" : L"0") + L"\r\n";
    content += L"ShowOsdAnimation=" + std::wstring(s.osdAnimationEnabled ? L"1" : L"0") + L"\r\n";
    content += L"DarkOnBattery=" + std::wstring(s.darkOnBattery ? L"1" : L"0") + L"\r\n";
    content += L"DarkOnEnergySaver=" + std::wstring(s.darkOnEnergySaver ? L"1" : L"0") + L"\r\n";
    content += L"StartWithWindows=" + std::wstring(s.startWithWindows ? L"1" : L"0") + L"\r\n";
    content += L"AutoCheckUpdates=" + std::wstring(s.autoCheckUpdates ? L"1" : L"0") + L"\r\n";
    content += L"LastUpdateCheck=" + std::to_wstring(s.lastUpdateCheckUnix) + L"\r\n";
    content += L"SkippedUpdateVersion=" + s.skippedUpdateVersion + L"\r\n";
    content += L"\r\n[Schedule]\r\n";
    content += L"Mode=" + std::to_wstring(s.scheduleMode) + L"\r\n";
    content += L"SunSource=" + std::to_wstring(s.scheduleSunSource) + L"\r\n";
    content += L"LightHour=" + std::to_wstring(s.scheduleLightHour) + L"\r\n";
    content += L"LightMinute=" + std::to_wstring(s.scheduleLightMinute) + L"\r\n";
    content += L"DarkHour=" + std::to_wstring(s.scheduleDarkHour) + L"\r\n";
    content += L"DarkMinute=" + std::to_wstring(s.scheduleDarkMinute) + L"\r\n";
    content += L"Latitude=" + std::to_wstring(s.scheduleLatitude) + L"\r\n";
    content += L"Longitude=" + std::to_wstring(s.scheduleLongitude) + L"\r\n";
    content += L"SunriseOffset=" + std::to_wstring(s.scheduleSunriseOffset) + L"\r\n";
    content += L"SunsetOffset=" + std::to_wstring(s.scheduleSunsetOffset) + L"\r\n";
    content += L"ShowOsd=" + std::wstring(s.scheduleShowOsd ? L"1" : L"0") + L"\r\n";
    content += L"DeferFullscreen=" + std::wstring(s.scheduleDeferFullscreen ? L"1" : L"0") + L"\r\n";

    if (includeState) {
        content += L"\r\n[State]\r\n";
        content += L"SettingsWindowHasPlacement=" + std::wstring(s.settingsWindowHasPlacement ? L"1" : L"0") + L"\r\n";
        content += L"SettingsWindowX=" + std::to_wstring(s.settingsWindowX) + L"\r\n";
        content += L"SettingsWindowY=" + std::to_wstring(s.settingsWindowY) + L"\r\n";
        content += L"SettingsWindowWidth=" + std::to_wstring(s.settingsWindowWidth) + L"\r\n";
        content += L"SettingsWindowHeight=" + std::to_wstring(s.settingsWindowHeight) + L"\r\n";
        content += L"SettingsWindowMaximized=" + std::wstring(s.settingsWindowMaximized ? L"1" : L"0") + L"\r\n";
        content += L"RestoreColorPrevalenceOnDark=" + std::wstring(s.restoreColorPrevalenceOnDark ? L"1" : L"0") + L"\r\n";
    }

    return content;
}

void LoadFromIniPath(AppSettings& s, const std::wstring& ini, bool includeState, bool loadSettings = true, bool loadSchedule = true, bool isImport = false) {
    wchar_t buf[MAX_PATH] = { 0 };

    if (loadSettings) {
    // Language
    GetPrivateProfileStringW(L"Settings", L"Language", L"default", buf, MAX_PATH, ini.c_str());
    s.language = (wcslen(buf) > 0) ? buf : L"default";

    // AppTheme (0 = Follow Windows (app), 1 = Dark, 2 = Light)
    s.appTheme = (int)GetPrivateProfileIntW(L"Settings", L"AppTheme", 0, ini.c_str());
    if (s.appTheme < 0 || s.appTheme > 2) s.appTheme = 0;

    // TrayMenuTheme (0 = Follow Windows (system), 1 = Dark, 2 = Light)
    s.trayMenuTheme = (int)GetPrivateProfileIntW(L"Settings", L"TrayMenuTheme", 0, ini.c_str());
    if (s.trayMenuTheme < 0 || s.trayMenuTheme > 2) s.trayMenuTheme = 0;

    // TransparencyEnabled (default: 1)
    s.transparencyEnabled = (GetPrivateProfileIntW(L"Settings", L"TransparencyEnabled", 1, ini.c_str()) != 0);

    // Target ("Both", "Apps", "System")
    GetPrivateProfileStringW(L"Settings", L"Target", L"Both", buf, MAX_PATH, ini.c_str());
    if (_wcsicmp(buf, L"Apps") == 0) {
        s.target = L"Apps";
    } else if (_wcsicmp(buf, L"System") == 0) {
        s.target = L"System";
    } else {
        s.target = L"Both";
    }

    // ToggleDelayMs
    int delay = (int)GetPrivateProfileIntW(L"Settings", L"ToggleDelayMs", 500, ini.c_str());
    s.toggleDelayMs = (std::clamp)(delay, 0, 3000);

    // StartWithWindows
    bool regStartup = Config::IsStartWithWindowsEnabled();
    if (Config::IsInstalledInProgramFiles() && !isImport) {
        s.startWithWindows = regStartup;
    } else {
        int iniStartup = (int)GetPrivateProfileIntW(L"Settings", L"StartWithWindows", -1, ini.c_str());
        s.startWithWindows = (iniStartup != -1) ? (iniStartup == 1) : regStartup;
    }

    // TrayIconMode
    s.trayIconMode = (int)GetPrivateProfileIntW(L"Settings", L"TrayIconMode", 0, ini.c_str());
    if (s.trayIconMode < 0 || s.trayIconMode > 2) s.trayIconMode = 0;

    // DualIcons
    s.dualIcons = (GetPrivateProfileIntW(L"Settings", L"DualIcons", 1, ini.c_str()) == 1);

    // IconFile & IconNumber
    GetPrivateProfileStringW(L"Settings", L"IconFile", L"sun.ico", buf, MAX_PATH, ini.c_str());
    s.iconFile = (wcslen(buf) > 0) ? buf : L"sun.ico";
    s.iconNumber = (int)GetPrivateProfileIntW(L"Settings", L"IconNumber", 1, ini.c_str());

    // DarkIconFile & DarkIconNumber
    GetPrivateProfileStringW(L"Settings", L"DarkIconFile", L"moon.ico", buf, MAX_PATH, ini.c_str());
    s.darkIconFile = (wcslen(buf) > 0) ? buf : L"moon.ico";
    s.darkIconNumber = (int)GetPrivateProfileIntW(L"Settings", L"DarkIconNumber", 1, ini.c_str());

    // Hotkey & HotkeyEnabled
    GetPrivateProfileStringW(L"Settings", L"Hotkey", L"^!t", buf, MAX_PATH, ini.c_str());
    s.hotkey = (wcslen(buf) > 0) ? buf : L"^!t";
    GetPrivateProfileStringW(L"Settings", L"DarkHotkey", L"^!d", buf, MAX_PATH, ini.c_str());
    s.darkHotkey = (wcslen(buf) > 0) ? buf : L"^!d";
    GetPrivateProfileStringW(L"Settings", L"LightHotkey", L"^!l", buf, MAX_PATH, ini.c_str());
    s.lightHotkey = (wcslen(buf) > 0) ? buf : L"^!l";
    s.hotkeyEnabled = (GetPrivateProfileIntW(L"Settings", L"HotkeyEnabled", 0, ini.c_str()) == 1);
    s.forceHotkeysEnabled = (GetPrivateProfileIntW(L"Settings", L"ForceHotkeysEnabled", 0, ini.c_str()) == 1);

    // OSD Settings
    s.osdHotkeyEnabled = (GetPrivateProfileIntW(L"Settings", L"ShowOsdOnHotkey", 1, ini.c_str()) == 1);
    s.osdForceHotkeyEnabled = (GetPrivateProfileIntW(L"Settings", L"ShowOsdOnForceHotkey", 1, ini.c_str()) == 1);
    s.osdIconClickEnabled = (GetPrivateProfileIntW(L"Settings", L"ShowOsdOnTrayClick", 1, ini.c_str()) == 1);
    s.osdTimeoutMs = (int)GetPrivateProfileIntW(L"Settings", L"OsdTimeoutMs", 2000, ini.c_str());
    if (s.osdTimeoutMs < 500 || s.osdTimeoutMs > 5000) s.osdTimeoutMs = 2000;
    s.osdTheme = (int)GetPrivateProfileIntW(L"Settings", L"OsdTheme", 0, ini.c_str());
    if (s.osdTheme < 0 || s.osdTheme > 2) s.osdTheme = 0;
    s.osdSuppressOnDnd = (GetPrivateProfileIntW(L"Settings", L"SuppressOsdOnDoNotDisturb", 0, ini.c_str()) == 1);
    s.osdAnimationEnabled = (GetPrivateProfileIntW(L"Settings", L"ShowOsdAnimation", 1, ini.c_str()) != 0);

    // Power & Battery
    s.darkOnBattery = (GetPrivateProfileIntW(L"Settings", L"DarkOnBattery", 0, ini.c_str()) == 1);
    s.darkOnEnergySaver = (GetPrivateProfileIntW(L"Settings", L"DarkOnEnergySaver", 0, ini.c_str()) == 1);

    // Auto Updater
    s.autoCheckUpdates = (GetPrivateProfileIntW(L"Settings", L"AutoCheckUpdates", 1, ini.c_str()) != 0);
    {
        wchar_t lastCheckBuf[64] = { 0 };
        GetPrivateProfileStringW(L"Settings", L"LastUpdateCheck", L"0", lastCheckBuf, 64, ini.c_str());
        wchar_t* endPtr = nullptr;
        long long parsed = _wcstoi64(lastCheckBuf, &endPtr, 10);
        s.lastUpdateCheckUnix = (endPtr != lastCheckBuf && parsed > 0) ? parsed : 0;
    }
    buf[0] = L'\0';
    GetPrivateProfileStringW(L"Settings", L"SkippedUpdateVersion", L"", buf, MAX_PATH, ini.c_str());
    s.skippedUpdateVersion = buf;
    }

    if (loadSchedule) {
    // Schedule Settings
    s.scheduleMode = (int)GetPrivateProfileIntW(L"Schedule", L"Mode", 0, ini.c_str());
    if (s.scheduleMode < 0 || s.scheduleMode > 2) s.scheduleMode = 0;
    s.scheduleSunSource = (int)GetPrivateProfileIntW(L"Schedule", L"SunSource", 0, ini.c_str());
    if (s.scheduleSunSource < 0 || s.scheduleSunSource > 1) s.scheduleSunSource = 0;
    s.scheduleLightHour = (int)GetPrivateProfileIntW(L"Schedule", L"LightHour", 7, ini.c_str());
    if (s.scheduleLightHour < 0 || s.scheduleLightHour > 23) s.scheduleLightHour = 7;
    s.scheduleLightMinute = (int)GetPrivateProfileIntW(L"Schedule", L"LightMinute", 0, ini.c_str());
    if (s.scheduleLightMinute < 0 || s.scheduleLightMinute > 59) s.scheduleLightMinute = 0;
    s.scheduleDarkHour = (int)GetPrivateProfileIntW(L"Schedule", L"DarkHour", 20, ini.c_str());
    if (s.scheduleDarkHour < 0 || s.scheduleDarkHour > 23) s.scheduleDarkHour = 20;
    s.scheduleDarkMinute = (int)GetPrivateProfileIntW(L"Schedule", L"DarkMinute", 0, ini.c_str());
    if (s.scheduleDarkMinute < 0 || s.scheduleDarkMinute > 59) s.scheduleDarkMinute = 0;

    wchar_t latBuf[64] = { 0 };
    GetPrivateProfileStringW(L"Schedule", L"Latitude", L"47.4979", latBuf, 64, ini.c_str());
    try { s.scheduleLatitude = std::stod(latBuf); } catch (...) { s.scheduleLatitude = 47.4979; }
    if (!std::isfinite(s.scheduleLatitude) || s.scheduleLatitude < -90.0 || s.scheduleLatitude > 90.0) s.scheduleLatitude = 47.4979;

    wchar_t lonBuf[64] = { 0 };
    GetPrivateProfileStringW(L"Schedule", L"Longitude", L"19.0402", lonBuf, 64, ini.c_str());
    try { s.scheduleLongitude = std::stod(lonBuf); } catch (...) { s.scheduleLongitude = 19.0402; }
    if (!std::isfinite(s.scheduleLongitude) || s.scheduleLongitude < -180.0 || s.scheduleLongitude > 180.0) s.scheduleLongitude = 19.0402;

    wchar_t offsetBuf[32] = { 0 };
    GetPrivateProfileStringW(L"Schedule", L"SunriseOffset", L"0", offsetBuf, 32, ini.c_str());
    try { s.scheduleSunriseOffset = std::stoi(offsetBuf); } catch (...) { s.scheduleSunriseOffset = 0; }
    if (s.scheduleSunriseOffset < -180 || s.scheduleSunriseOffset > 180) s.scheduleSunriseOffset = 0;

    GetPrivateProfileStringW(L"Schedule", L"SunsetOffset", L"0", offsetBuf, 32, ini.c_str());
    try { s.scheduleSunsetOffset = std::stoi(offsetBuf); } catch (...) { s.scheduleSunsetOffset = 0; }
    if (s.scheduleSunsetOffset < -180 || s.scheduleSunsetOffset > 180) s.scheduleSunsetOffset = 0;

    s.scheduleShowOsd = (GetPrivateProfileIntW(L"Schedule", L"ShowOsd", 1, ini.c_str()) != 0);
    s.scheduleDeferFullscreen = (GetPrivateProfileIntW(L"Schedule", L"DeferFullscreen", 1, ini.c_str()) != 0);
    }

    if (includeState) {
        s.settingsWindowHasPlacement = (GetPrivateProfileIntW(L"State", L"SettingsWindowHasPlacement", 0, ini.c_str()) != 0);
        s.settingsWindowX = static_cast<int>(GetPrivateProfileIntW(L"State", L"SettingsWindowX", 0, ini.c_str()));
        s.settingsWindowY = static_cast<int>(GetPrivateProfileIntW(L"State", L"SettingsWindowY", 0, ini.c_str()));
        s.settingsWindowWidth = static_cast<int>(GetPrivateProfileIntW(L"State", L"SettingsWindowWidth", 0, ini.c_str()));
        s.settingsWindowHeight = static_cast<int>(GetPrivateProfileIntW(L"State", L"SettingsWindowHeight", 0, ini.c_str()));
        s.settingsWindowMaximized = (GetPrivateProfileIntW(L"State", L"SettingsWindowMaximized", 0, ini.c_str()) != 0);
        s.restoreColorPrevalenceOnDark = (GetPrivateProfileIntW(L"State", L"RestoreColorPrevalenceOnDark", 0, ini.c_str()) != 0);
    }
}

bool WriteUtf16File(const std::wstring& path, const std::wstring& content) {
    std::wstring tmpPath = path + L".tmp";
    HANDLE hFile = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        return false;
    }

    const DWORD bytesToWrite = static_cast<DWORD>(content.size() * sizeof(wchar_t));
    DWORD bytesWritten = 0;
    BOOL ok = WriteFile(hFile, content.data(), bytesToWrite, &bytesWritten, NULL);
    BOOL flushed = ok && FlushFileBuffers(hFile);
    CloseHandle(hFile);
    if (!ok || !flushed || bytesWritten != bytesToWrite) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }

    if (!MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }

    WritePrivateProfileStringW(NULL, NULL, NULL, path.c_str()); // Flush Win32 INI cache
    return true;
}

} // namespace

void AppSettings::ResetToDefaults() {
    std::wstring savedCliSimVersionOverride = cliSimulateVersionOverride;
    language = L"default";
    appTheme = 0;
    trayMenuTheme = 0;
    transparencyEnabled = true;
    target = L"Both";
    toggleDelayMs = 500;
    startWithWindows = false;
    darkOnBattery = false;
    darkOnEnergySaver = false;
    trayIconMode = 0;
    dualIcons = true;
    iconFile = L"sun.ico";
    iconNumber = 1;
    darkIconFile = L"moon.ico";
    darkIconNumber = 1;
    hotkeyEnabled = false;
    forceHotkeysEnabled = false;
    hotkey = L"^!t";
    darkHotkey = L"^!d";
    lightHotkey = L"^!l";
    osdHotkeyEnabled = true;
    osdForceHotkeyEnabled = true;
    osdIconClickEnabled = true;
    osdTimeoutMs = 2000;
    osdTheme = 0;
    osdSuppressOnDnd = false;
    osdAnimationEnabled = true;
    scheduleMode = 0;
    scheduleSunSource = 0;
    scheduleLightHour = 7;
    scheduleLightMinute = 0;
    scheduleDarkHour = 20;
    scheduleDarkMinute = 0;
    scheduleLatitude = 47.4979;
    scheduleLongitude = 19.0402;
    scheduleSunriseOffset = 0;
    scheduleSunsetOffset = 0;
    scheduleShowOsd = true;
    scheduleDeferFullscreen = true;
    autoCheckUpdates = true;
    lastUpdateCheckUnix = 0;
    skippedUpdateVersion.clear();
    cliSimulateVersionOverride = std::move(savedCliSimVersionOverride);
}

void AppSettings::Load() {
    std::wstring ini = Config::GetIniFilePath();
    LoadFromIniPath(*this, ini, true);
    g_lastSavedIniPath.clear();
    g_lastSavedIniContent.clear();
    g_Loc.SetLanguage(language);
}

void AppSettings::Save() {
    std::wstring ini = Config::GetIniFilePath();
    std::wstring content = SerializeIni(*this, true);

    if (ini != g_lastSavedIniPath ||
        content != g_lastSavedIniContent ||
        GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (WriteUtf16File(ini, content)) {
            g_lastSavedIniPath = ini;
            g_lastSavedIniContent = std::move(content);
        }
    }

    if (Config::IsInstalledInProgramFiles() &&
        Config::IsStartWithWindowsEnabled() != startWithWindows) {
        Config::SetStartWithWindows(startWithWindows);
    }
}

bool AppSettings::ExportToFile(const std::wstring& filePath) const {
    if (filePath.empty()) {
        return false;
    }
    std::wstring content = SerializeIni(*this, false);
    return WriteUtf16File(filePath, content);
}

bool AppSettings::ImportFromFile(const std::wstring& filePath) {
    if (filePath.empty()) {
        return false;
    }

    DWORD attrs = GetFileAttributesW(filePath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return false;
    }

    IniSections sections = GetRecognizedIniSections(filePath);
    if (!sections.hasSettings && !sections.hasSchedule) {
        return false;
    }

    LoadFromIniPath(*this, filePath, false, sections.hasSettings, sections.hasSchedule, true);
    g_lastSavedIniPath.clear();
    g_lastSavedIniContent.clear();
    g_Loc.SetLanguage(language);
    Save();
    return true;
}
