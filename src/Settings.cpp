#include "pch.h"
#include "Settings.h"
#include "LocalizationManager.h"
#include <cmath>
#include <unordered_map>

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

class IniFile {
public:
    std::unordered_map<std::wstring, std::unordered_map<std::wstring, std::wstring>> sections;

    static std::wstring ToLower(std::wstring s) {
        for (auto& ch : s) ch = static_cast<wchar_t>(towlower(ch));
        return s;
    }

    static void Trim(std::wstring& s) {
        size_t start = 0;
        while (start < s.size() && (s[start] == L' ' || s[start] == L'\t' || s[start] == L'\r' || s[start] == L'\n')) start++;
        size_t end = s.size();
        while (end > start && (s[end - 1] == L' ' || s[end - 1] == L'\t' || s[end - 1] == L'\r' || s[end - 1] == L'\n')) end--;
        if (start > 0 || end < s.size()) s = s.substr(start, end - start);
    }

    bool LoadFromFile(const std::wstring& path) {
        HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER fileSize{};
        if (!GetFileSizeEx(hFile, &fileSize) || fileSize.QuadPart <= 0 || fileSize.QuadPart > 4 * 1024 * 1024) {
            CloseHandle(hFile);
            return false;
        }
        std::string raw(static_cast<size_t>(fileSize.QuadPart), '\0');
        DWORD bytesRead = 0;
        BOOL ok = ReadFile(hFile, raw.data(), static_cast<DWORD>(raw.size()), &bytesRead, NULL);
        CloseHandle(hFile);
        if (!ok || bytesRead == 0) return false;
        raw.resize(bytesRead);

        std::wstring text;
        if (raw.size() >= 2 && static_cast<unsigned char>(raw[0]) == 0xFF && static_cast<unsigned char>(raw[1]) == 0xFE) {
            size_t wcharCount = (raw.size() - 2) / sizeof(wchar_t);
            text.resize(wcharCount);
            if (wcharCount > 0) memcpy(text.data(), raw.data() + 2, wcharCount * sizeof(wchar_t));
        } else {
            int wlen = MultiByteToWideChar(CP_UTF8, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
            if (wlen > 0) {
                text.resize(wlen);
                MultiByteToWideChar(CP_UTF8, 0, raw.data(), static_cast<int>(raw.size()), text.data(), wlen);
                if (!text.empty() && text[0] == L'\xFEFF') text.erase(0, 1);
            }
        }

        std::wstring currentSec;
        size_t pos = 0;
        while (pos < text.size()) {
            size_t eol = text.find(L'\n', pos);
            if (eol == std::wstring::npos) eol = text.size();
            std::wstring line = text.substr(pos, eol - pos);
            pos = eol + 1;
            Trim(line);
            if (line.empty() || line[0] == L';' || line[0] == L'#') continue;
            if (line.front() == L'[' && line.back() == L']') {
                currentSec = ToLower(line.substr(1, line.size() - 2));
                Trim(currentSec);
                continue;
            }
            size_t eq = line.find(L'=');
            if (eq != std::wstring::npos && !currentSec.empty()) {
                std::wstring key = line.substr(0, eq);
                std::wstring val = line.substr(eq + 1);
                Trim(key);
                Trim(val);
                if (!key.empty()) {
                    sections[currentSec][ToLower(std::move(key))] = std::move(val);
                }
            }
        }
        return true;
    }

    bool HasSection(const wchar_t* sec) const {
        return sections.find(ToLower(sec)) != sections.end();
    }

    int GetInt(const wchar_t* sec, const wchar_t* key, int defVal) const {
        auto sit = sections.find(ToLower(sec));
        if (sit == sections.end()) return defVal;
        auto kit = sit->second.find(ToLower(key));
        if (kit == sit->second.end() || kit->second.empty()) return defVal;
        wchar_t* endPtr = nullptr;
        long val = wcstol(kit->second.c_str(), &endPtr, 10);
        return (endPtr != kit->second.c_str()) ? static_cast<int>(val) : defVal;
    }

    std::wstring GetString(const wchar_t* sec, const wchar_t* key, const wchar_t* defVal) const {
        auto sit = sections.find(ToLower(sec));
        if (sit == sections.end()) return defVal ? defVal : L"";
        auto kit = sit->second.find(ToLower(key));
        if (kit == sit->second.end()) return defVal ? defVal : L"";
        return kit->second;
    }
};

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
    content += L"AboveWindowsOsd=" + std::wstring(s.osdAboveWindowsOsd ? L"1" : L"0") + L"\r\n";
    content += L"DarkOnBattery=" + std::wstring(s.darkOnBattery ? L"1" : L"0") + L"\r\n";
    content += L"DarkOnEnergySaver=" + std::wstring(s.darkOnEnergySaver ? L"1" : L"0") + L"\r\n";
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

void LoadFromIniFile(AppSettings& s, const IniFile& ini, bool includeState, bool loadSettings = true, bool loadSchedule = true) {
    if (loadSettings) {
        // Language
        std::wstring lang = ini.GetString(L"Settings", L"Language", L"default");
        s.language = !lang.empty() ? lang : L"default";

        // AppTheme (0 = Follow Windows (app), 1 = Dark, 2 = Light)
        s.appTheme = ini.GetInt(L"Settings", L"AppTheme", 0);
        if (s.appTheme < 0 || s.appTheme > 2) s.appTheme = 0;

        // TrayMenuTheme (0 = Follow Windows (system), 1 = Dark, 2 = Light)
        s.trayMenuTheme = ini.GetInt(L"Settings", L"TrayMenuTheme", 0);
        if (s.trayMenuTheme < 0 || s.trayMenuTheme > 2) s.trayMenuTheme = 0;

        // TransparencyEnabled (default: 1)
        s.transparencyEnabled = (ini.GetInt(L"Settings", L"TransparencyEnabled", 1) != 0);

        // Target ("Both", "Apps", "System")
        std::wstring target = ini.GetString(L"Settings", L"Target", L"Both");
        if (_wcsicmp(target.c_str(), L"Apps") == 0) {
            s.target = L"Apps";
        } else if (_wcsicmp(target.c_str(), L"System") == 0) {
            s.target = L"System";
        } else {
            s.target = L"Both";
        }

        // ToggleDelayMs
        int delay = ini.GetInt(L"Settings", L"ToggleDelayMs", 500);
        s.toggleDelayMs = (std::clamp)(delay, 0, 3000);

        // TrayIconMode
        s.trayIconMode = ini.GetInt(L"Settings", L"TrayIconMode", 0);
        if (s.trayIconMode < 0 || s.trayIconMode > 2) s.trayIconMode = 0;

        // DualIcons
        s.dualIcons = (ini.GetInt(L"Settings", L"DualIcons", 1) == 1);

        // IconFile & IconNumber
        std::wstring iconFile = ini.GetString(L"Settings", L"IconFile", L"sun.ico");
        s.iconFile = !iconFile.empty() ? iconFile : L"sun.ico";
        s.iconNumber = ini.GetInt(L"Settings", L"IconNumber", 1);

        // DarkIconFile & DarkIconNumber
        std::wstring darkIconFile = ini.GetString(L"Settings", L"DarkIconFile", L"moon.ico");
        s.darkIconFile = !darkIconFile.empty() ? darkIconFile : L"moon.ico";
        s.darkIconNumber = ini.GetInt(L"Settings", L"DarkIconNumber", 1);

        // Hotkey & HotkeyEnabled
        std::wstring hotkey = ini.GetString(L"Settings", L"Hotkey", L"^!t");
        s.hotkey = !hotkey.empty() ? hotkey : L"^!t";
        std::wstring darkHotkey = ini.GetString(L"Settings", L"DarkHotkey", L"^!d");
        s.darkHotkey = !darkHotkey.empty() ? darkHotkey : L"^!d";
        std::wstring lightHotkey = ini.GetString(L"Settings", L"LightHotkey", L"^!l");
        s.lightHotkey = !lightHotkey.empty() ? lightHotkey : L"^!l";
        s.hotkeyEnabled = (ini.GetInt(L"Settings", L"HotkeyEnabled", 0) == 1);
        s.forceHotkeysEnabled = (ini.GetInt(L"Settings", L"ForceHotkeysEnabled", 0) == 1);

        // OSD Settings
        s.osdHotkeyEnabled = (ini.GetInt(L"Settings", L"ShowOsdOnHotkey", 1) == 1);
        s.osdForceHotkeyEnabled = (ini.GetInt(L"Settings", L"ShowOsdOnForceHotkey", 1) == 1);
        s.osdIconClickEnabled = (ini.GetInt(L"Settings", L"ShowOsdOnTrayClick", 1) == 1);
        s.osdTimeoutMs = ini.GetInt(L"Settings", L"OsdTimeoutMs", 2000);
        if (s.osdTimeoutMs < 500 || s.osdTimeoutMs > 5000) s.osdTimeoutMs = 2000;
        s.osdTheme = ini.GetInt(L"Settings", L"OsdTheme", 0);
        if (s.osdTheme < 0 || s.osdTheme > 2) s.osdTheme = 0;
        s.osdSuppressOnDnd = (ini.GetInt(L"Settings", L"SuppressOsdOnDoNotDisturb", 0) == 1);
        s.osdAnimationEnabled = (ini.GetInt(L"Settings", L"ShowOsdAnimation", 1) != 0);
        s.osdAboveWindowsOsd = (ini.GetInt(L"Settings", L"AboveWindowsOsd", 0) != 0);

        // Power & Battery
        s.darkOnBattery = (ini.GetInt(L"Settings", L"DarkOnBattery", 0) == 1);
        s.darkOnEnergySaver = (ini.GetInt(L"Settings", L"DarkOnEnergySaver", 0) == 1);

        // Auto Updater
        s.autoCheckUpdates = (ini.GetInt(L"Settings", L"AutoCheckUpdates", 1) != 0);
        {
            std::wstring lastCheckStr = ini.GetString(L"Settings", L"LastUpdateCheck", L"0");
            wchar_t* endPtr = nullptr;
            long long parsed = _wcstoi64(lastCheckStr.c_str(), &endPtr, 10);
            s.lastUpdateCheckUnix = (endPtr != lastCheckStr.c_str() && parsed > 0) ? parsed : 0;
        }
        s.skippedUpdateVersion = ini.GetString(L"Settings", L"SkippedUpdateVersion", L"");
    }

    if (loadSchedule) {
        // Schedule Settings
        s.scheduleMode = ini.GetInt(L"Schedule", L"Mode", 0);
        if (s.scheduleMode < 0 || s.scheduleMode > 2) s.scheduleMode = 0;
        s.scheduleSunSource = ini.GetInt(L"Schedule", L"SunSource", 0);
        if (s.scheduleSunSource < 0 || s.scheduleSunSource > 1) s.scheduleSunSource = 0;
        s.scheduleLightHour = ini.GetInt(L"Schedule", L"LightHour", 7);
        if (s.scheduleLightHour < 0 || s.scheduleLightHour > 23) s.scheduleLightHour = 7;
        s.scheduleLightMinute = ini.GetInt(L"Schedule", L"LightMinute", 0);
        if (s.scheduleLightMinute < 0 || s.scheduleLightMinute > 59) s.scheduleLightMinute = 0;
        s.scheduleDarkHour = ini.GetInt(L"Schedule", L"DarkHour", 20);
        if (s.scheduleDarkHour < 0 || s.scheduleDarkHour > 23) s.scheduleDarkHour = 20;
        s.scheduleDarkMinute = ini.GetInt(L"Schedule", L"DarkMinute", 0);
        if (s.scheduleDarkMinute < 0 || s.scheduleDarkMinute > 59) s.scheduleDarkMinute = 0;

        std::wstring latStr = ini.GetString(L"Schedule", L"Latitude", L"47.4979");
        try { s.scheduleLatitude = std::stod(latStr); } catch (...) { s.scheduleLatitude = 47.4979; }
        if (!std::isfinite(s.scheduleLatitude) || s.scheduleLatitude < -90.0 || s.scheduleLatitude > 90.0) s.scheduleLatitude = 47.4979;

        std::wstring lonStr = ini.GetString(L"Schedule", L"Longitude", L"19.0402");
        try { s.scheduleLongitude = std::stod(lonStr); } catch (...) { s.scheduleLongitude = 19.0402; }
        if (!std::isfinite(s.scheduleLongitude) || s.scheduleLongitude < -180.0 || s.scheduleLongitude > 180.0) s.scheduleLongitude = 19.0402;

        std::wstring riseOffStr = ini.GetString(L"Schedule", L"SunriseOffset", L"0");
        try { s.scheduleSunriseOffset = std::stoi(riseOffStr); } catch (...) { s.scheduleSunriseOffset = 0; }
        if (s.scheduleSunriseOffset < -180 || s.scheduleSunriseOffset > 180) s.scheduleSunriseOffset = 0;

        std::wstring setOffStr = ini.GetString(L"Schedule", L"SunsetOffset", L"0");
        try { s.scheduleSunsetOffset = std::stoi(setOffStr); } catch (...) { s.scheduleSunsetOffset = 0; }
        if (s.scheduleSunsetOffset < -180 || s.scheduleSunsetOffset > 180) s.scheduleSunsetOffset = 0;

        s.scheduleShowOsd = (ini.GetInt(L"Schedule", L"ShowOsd", 1) != 0);
        s.scheduleDeferFullscreen = (ini.GetInt(L"Schedule", L"DeferFullscreen", 1) != 0);
    }

    if (includeState) {
        s.settingsWindowHasPlacement = (ini.GetInt(L"State", L"SettingsWindowHasPlacement", 0) != 0);
        s.settingsWindowX = ini.GetInt(L"State", L"SettingsWindowX", 0);
        s.settingsWindowY = ini.GetInt(L"State", L"SettingsWindowY", 0);
        s.settingsWindowWidth = ini.GetInt(L"State", L"SettingsWindowWidth", 0);
        s.settingsWindowHeight = ini.GetInt(L"State", L"SettingsWindowHeight", 0);
        s.settingsWindowMaximized = (ini.GetInt(L"State", L"SettingsWindowMaximized", 0) != 0);
        s.restoreColorPrevalenceOnDark = (ini.GetInt(L"State", L"RestoreColorPrevalenceOnDark", 0) != 0);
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
    osdAboveWindowsOsd = false;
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
    IniFile iniFile;
    if (!iniFile.LoadFromFile(ini)) {
        // Keep current in-memory values on transient open/read/sharing errors or oversized files;
        // only fall back to defaults when the file is missing.
        if (GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES) {
            DWORD err = GetLastError();
            if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
                ResetToDefaults();
            }
        }
        g_lastSavedIniPath.clear();
        g_lastSavedIniContent.clear();
        g_Loc.SetLanguage(language);
        return;
    }

    LoadFromIniFile(*this, iniFile, true);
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

    IniFile iniFile;
    if (!iniFile.LoadFromFile(filePath)) {
        return false;
    }

    bool hasSettings = iniFile.HasSection(L"Settings");
    bool hasSchedule = iniFile.HasSection(L"Schedule");
    if (!hasSettings && !hasSchedule) {
        return false;
    }

    LoadFromIniFile(*this, iniFile, false, hasSettings, hasSchedule);
    g_lastSavedIniPath.clear();
    g_lastSavedIniContent.clear();
    g_Loc.SetLanguage(language);
    Save();
    return true;
}
