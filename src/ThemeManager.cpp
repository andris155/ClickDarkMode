#include "pch.h"
#include "ThemeManager.h"
#include "TrayIcon.h"
#include "Settings.h"
#include "LocalizationManager.h"
#include "App.xaml.h"
#include "OverlayWindow.h"
#include "ScheduleManager.h"
#include <thread>
#include <atomic>

namespace ThemeManager {

static const wchar_t* REG_PERSONALIZE = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
static std::atomic<int> s_activeBroadcasts{ 0 };
static std::atomic<uint64_t> s_broadcastGeneration{ 0 };
static std::atomic<ULONGLONG> s_lastToggleTick{ 0 };
static std::atomic<ULONGLONG> s_lastSelfChangeTick{ 0 };
static std::atomic<ULONGLONG> s_lastBroadcastEndTick{ 0 };
static std::atomic<int> s_lastObservedState{ -2 };

bool IsBusy() {
    return s_activeBroadcasts.load() > 0;
}

int ReadRegKey(const wchar_t* valueName, int defaultValue) {
    DWORD dwValue = 0;
    DWORD dwSize = sizeof(dwValue);
    LONG lRes = RegGetValueW(HKEY_CURRENT_USER, REG_PERSONALIZE, valueName, RRF_RT_REG_DWORD, NULL, &dwValue, &dwSize);
    if (lRes == ERROR_SUCCESS) {
        return (dwValue != 0) ? 1 : 0;
    }
    return defaultValue;
}

bool WriteRegKey(const wchar_t* valueName, DWORD value) {
    HKEY hKey = NULL;
    LONG lRes = RegCreateKeyExW(HKEY_CURRENT_USER, REG_PERSONALIZE, 0, NULL, 0, KEY_WRITE, NULL, &hKey, NULL);
    if (lRes != ERROR_SUCCESS) {
        return false;
    }

    lRes = RegSetValueExW(hKey, valueName, 0, REG_DWORD, (const BYTE*)&value, sizeof(DWORD));
    RegCloseKey(hKey);
    return (lRes == ERROR_SUCCESS);
}

int GetState() {
    if (g_Settings.target == L"System") {
        return ReadRegKey(L"SystemUsesLightTheme", 1);
    } else if (g_Settings.target == L"Both") {
        int appVal = ReadRegKey(L"AppsUseLightTheme", 1);
        int sysVal = ReadRegKey(L"SystemUsesLightTheme", 1);
        return (appVal != sysVal) ? -1 : appVal;
    } else {
        // "Apps"
        return ReadRegKey(L"AppsUseLightTheme", 1);
    }
}

int GetNextToggleState() {
    int currentState = GetState();
    if (currentState == -1) {
        // Mixed: unify to Dark if apps are currently Light, else Light
        return (ReadRegKey(L"AppsUseLightTheme", 1) == 1) ? 0 : 1;
    }
    return currentState ^ 1;
}

void SetState(int targetState, bool showOsd) {
    s_lastSelfChangeTick = GetTickCount64();
    uint64_t gen = ++s_broadcastGeneration;

    if (showOsd) {
        g_OverlayWindow.Show(targetState, g_Settings.target);
    } else {
        g_OverlayWindow.PreArm(targetState ^ 1, g_Settings.target);
    }

    bool switchesSystem = (g_Settings.target == L"System" || g_Settings.target == L"Both");
    bool writeOk = true;

    if (g_Settings.target == L"Apps" || g_Settings.target == L"Both") {
        if (!WriteRegKey(L"AppsUseLightTheme", (DWORD)targetState)) {
            writeOk = false;
        }
    }

    if (switchesSystem) {
        bool clearedColorPrevalence = false;
        if (targetState == 1) {
            // Avoid invalid (SystemUsesLightTheme=1, ColorPrevalence=1) state on Windows 11
            // that can cause taskbar/Start color mismatches when switching Dark -> Light.
            if (ReadRegKey(L"ColorPrevalence", 0) == 1) {
                if (WriteRegKey(L"ColorPrevalence", 0)) {
                    clearedColorPrevalence = true;
                    g_Settings.restoreColorPrevalenceOnDark = true;
                    g_Settings.Save();
                }
            }
        }
        if (!WriteRegKey(L"SystemUsesLightTheme", (DWORD)targetState)) {
            writeOk = false;
            if (clearedColorPrevalence) {
                WriteRegKey(L"ColorPrevalence", 1);
                g_Settings.restoreColorPrevalenceOnDark = false;
                g_Settings.Save();
            }
        } else if (targetState == 0) {
            // Restore the user's taskbar/Start accent color preference when returning to Dark mode.
            if (g_Settings.restoreColorPrevalenceOnDark) {
                if (ReadRegKey(L"ColorPrevalence", 0) == 0) {
                    if (WriteRegKey(L"ColorPrevalence", 1)) {
                        g_Settings.restoreColorPrevalenceOnDark = false;
                        g_Settings.Save();
                    }
                } else {
                    g_Settings.restoreColorPrevalenceOnDark = false;
                    g_Settings.Save();
                }
            }
        }
    }

    if (!writeOk) {
        SyncObservedState();
        TrayIcon::SyncUI();
        return;
    }

    s_lastObservedState.store(targetState);
    TrayIcon::SyncUI();
    OnSettingsThemeChanged();

    // Broadcast theme change notification to all top-level windows asynchronously
    // in a worker thread so the main UI thread never stalls and OSD displays instantly.
    // Subsequent toggles supersede older broadcasts via s_broadcastGeneration rather than
    // being blocked by a slow or hung window.
    s_activeBroadcasts.fetch_add(1);
    try {
        std::thread([switchesSystem, gen]()
        {
            struct ActiveGuard {
                ~ActiveGuard() {
                    s_lastBroadcastEndTick.store(GetTickCount64());
                    s_activeBroadcasts.fetch_sub(1);
                }
            } guard;

            auto isSuperseded = [gen]() {
                return s_broadcastGeneration.load() != gen;
            };

            DWORD_PTR dwResult = 0;

            // 1. Notify immersive / modern apps (XAML / WinUI 3)
            if (isSuperseded()) return;
            SendMessageTimeoutW(
                HWND_BROADCAST,
                WM_SETTINGCHANGE,
                0,
                (LPARAM)L"ImmersiveColorSet",
                SMTO_ABORTIFHUNG,
                500,
                &dwResult
            );

            // 2. Notify classic theme elements and visual styles
            if (isSuperseded()) return;
            SendMessageTimeoutW(
                HWND_BROADCAST,
                WM_THEMECHANGED,
                0,
                0,
                SMTO_ABORTIFHUNG,
                500,
                &dwResult
            );

            // 2b. Notify system color changes (classic Win32 / MFC / Qt palette updates)
            if (isSuperseded()) return;
            SendMessageTimeoutW(
                HWND_BROADCAST,
                WM_SYSCOLORCHANGE,
                0,
                0,
                SMTO_ABORTIFHUNG,
                350,
                &dwResult
            );

            // 3. Notify Windows theme elements
            if (isSuperseded()) return;
            SendMessageTimeoutW(
                HWND_BROADCAST,
                WM_SETTINGCHANGE,
                0,
                (LPARAM)L"WindowsThemeElement",
                SMTO_ABORTIFHUNG,
                350,
                &dwResult
            );

            // 3b. Re-sync taskbar/shell color prevalence on Windows 11 when System theme changes
            if (switchesSystem) {
                if (isSuperseded()) return;
                SendMessageTimeoutW(
                    HWND_BROADCAST,
                    WM_SETTINGCHANGE,
                    0,
                    (LPARAM)L"UserColorPrevalence",
                    SMTO_ABORTIFHUNG,
                    350,
                    &dwResult
                );
            }

            // 4. Directly target Task Manager (which uses both Win32 command bar and WinUI island)
            if (isSuperseded()) return;
            EnumWindows([](HWND hWnd, LPARAM lParam) -> BOOL {
                uint64_t expectedGen = (uint64_t)lParam;
                if (s_broadcastGeneration.load() != expectedGen) {
                    return FALSE;
                }
                wchar_t className[64] = { 0 };
                if (GetClassNameW(hWnd, className, 64) && _wcsicmp(className, L"TaskManagerWindow") == 0) {
                    DWORD_PTR res = 0;
                    SendMessageTimeoutW(hWnd, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet", SMTO_ABORTIFHUNG, 250, &res);
                    PostMessageW(hWnd, WM_THEMECHANGED, 0, 0);
                    EnumChildWindows(hWnd, [](HWND hChild, LPARAM childParam) -> BOOL {
                        if (s_broadcastGeneration.load() != (uint64_t)childParam) {
                            return FALSE;
                        }
                        DWORD_PTR childRes = 0;
                        SendMessageTimeoutW(hChild, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet", SMTO_ABORTIFHUNG, 150, &childRes);
                        PostMessageW(hChild, WM_THEMECHANGED, 0, 0);
                        InvalidateRect(hChild, NULL, TRUE);
                        return TRUE;
                    }, lParam);
                    if (s_broadcastGeneration.load() != expectedGen) {
                        return FALSE;
                    }
                    RedrawWindow(hWnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW | RDW_FRAME);
                }
                return TRUE;
            }, (LPARAM)gen);
        }).detach();
    } catch (...) {
        s_activeBroadcasts.fetch_sub(1);
    }
}

void Toggle(bool fromHotkey, bool forceNoOsd) {
    ULONGLONG now = GetTickCount64();
    if (s_lastToggleTick > 0 && (now - s_lastToggleTick) < (ULONGLONG)g_Settings.toggleDelayMs) {
        return;
    }
    s_lastToggleTick = now;

    ScheduleManager::ClearPowerDarkOverride();
    int nextState = GetNextToggleState();
    bool showOsd = !forceNoOsd && (fromHotkey ? g_Settings.osdHotkeyEnabled : g_Settings.osdIconClickEnabled);
    SetState(nextState, showOsd);
}

bool HasCliSwitch(const wchar_t* cmdLine, const wchar_t* switchName) {
    if (!cmdLine || !switchName || !*switchName) return false;
    size_t switchLen = wcslen(switchName);
    const wchar_t* p = cmdLine;
    while (*p) {
        while (*p == L' ' || *p == L'\t') ++p;
        if (!*p) break;
        const wchar_t* start = p;
        if (*p == L'"') {
            ++p;
            while (*p && *p != L'"') ++p;
            if (*p == L'"') ++p;
        } else {
            while (*p && *p != L' ' && *p != L'\t') ++p;
        }
        size_t len = (size_t)(p - start);
        if (len >= 2 && start[0] == L'"' && start[len - 1] == L'"') {
            ++start;
            len -= 2;
        }
        if (len == switchLen && _wcsnicmp(start, switchName, switchLen) == 0) {
            return true;
        }
    }
    return false;
}

bool HasNoOsdSwitch(const wchar_t* cmdLine) {
    return HasCliSwitch(cmdLine, L"--no-osd") ||
           HasCliSwitch(cmdLine, L"-no-osd") ||
           HasCliSwitch(cmdLine, L"/no-osd");
}

void SyncObservedState() {
    s_lastObservedState.store(GetState());
}

static void SyncColorPrevalenceOnExternalDark() {
    if (!g_Settings.restoreColorPrevalenceOnDark) return;
    if (g_Settings.target != L"System" && g_Settings.target != L"Both") return;
    if (ReadRegKey(L"SystemUsesLightTheme", 1) != 0) return;

    g_Settings.restoreColorPrevalenceOnDark = false;
    g_Settings.Save();
    if (ReadRegKey(L"ColorPrevalence", 0) == 0) {
        WriteRegKey(L"ColorPrevalence", 1);
        try {
            std::thread([]() {
                DWORD_PTR dwResult = 0;
                SendMessageTimeoutW(
                    HWND_BROADCAST,
                    WM_SETTINGCHANGE,
                    0,
                    (LPARAM)L"UserColorPrevalence",
                    SMTO_ABORTIFHUNG,
                    350,
                    &dwResult
                );
            }).detach();
        } catch (...) {}
    }
}

bool IsThemeSettingChange(LPARAM lParam) {
    if (lParam == 0) {
        return true;
    }
    __try {
        const wchar_t* pStr = (const wchar_t*)lParam;
        if (wcscmp(pStr, L"ImmersiveColorSet") == 0 || wcscmp(pStr, L"WindowsThemeElement") == 0) {
            return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true;
    }
    return false;
}

void OnSettingChange(LPARAM lParam, bool allowOverrideClear) {
    if (IsThemeSettingChange(lParam)) {
        ULONGLONG now = GetTickCount64();
        int newState = GetState();
        int prevState = s_lastObservedState.exchange(newState);
        ULONGLONG lastSelfChange = s_lastSelfChangeTick.load();
        ULONGLONG lastBroadcastEnd = s_lastBroadcastEndTick.load();
        ULONGLONG lastSelfTick = (lastSelfChange > lastBroadcastEnd) ? lastSelfChange : lastBroadcastEnd;
        bool isExternal = !IsBusy() && (lastSelfTick == 0 || (now >= lastSelfTick && (now - lastSelfTick > 2000)));
        if (allowOverrideClear && prevState != -2 && prevState != newState && isExternal) {
            ScheduleManager::ClearPowerDarkOverride();
        }
        if (isExternal) {
            SyncColorPrevalenceOnExternalDark();
        }
        TrayIcon::SyncUI();
        OnSettingsThemeChanged();
        g_OverlayWindow.SyncWithSystem();
    }
}

static std::wstring FormatLoc1(std::wstring tmpl, const std::wstring& arg1) {
    size_t pos = tmpl.find(L"%s");
    if (pos != std::wstring::npos) {
        tmpl.replace(pos, 2, arg1);
    }
    return tmpl;
}

static std::wstring FormatLoc2(std::wstring tmpl, const std::wstring& arg1, const std::wstring& arg2) {
    size_t pos = tmpl.find(L"%s");
    if (pos != std::wstring::npos) {
        tmpl.replace(pos, 2, arg1);
        pos = tmpl.find(L"%s", pos + arg1.size());
        if (pos != std::wstring::npos) {
            tmpl.replace(pos, 2, arg2);
        }
    }
    return tmpl;
}

std::wstring GetTooltipText() {
    int state = GetState();

    if (state == -1) {
        std::wstring lightStr = g_Loc.Get(L"Theme_Light", L"Light");
        std::wstring darkStr = g_Loc.Get(L"Theme_Dark", L"Dark");
        const std::wstring& appStr = (ReadRegKey(L"AppsUseLightTheme", 1) == 0) ? darkStr : lightStr;
        const std::wstring& sysStr = (ReadRegKey(L"SystemUsesLightTheme", 1) == 0) ? darkStr : lightStr;
        return FormatLoc2(g_Loc.Get(L"Tip_Mixed", L"Theme: Mixed (Apps %s, Win %s)"), appStr, sysStr);
    }

    std::wstring modeStr = (state == 0) ? g_Loc.Get(L"Theme_Dark", L"Dark") : g_Loc.Get(L"Theme_Light", L"Light");
    if (g_Settings.target == L"System") {
        return FormatLoc1(g_Loc.Get(L"Tip_Windows", L"Windows Theme: %s"), modeStr);
    } else if (g_Settings.target == L"Both") {
        return FormatLoc1(g_Loc.Get(L"Tip_Both", L"Theme: %s (All)"), modeStr);
    } else {
        return FormatLoc1(g_Loc.Get(L"Tip_App", L"App Theme: %s"), modeStr);
    }
}

} // namespace ThemeManager
