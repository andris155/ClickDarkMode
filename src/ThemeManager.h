#pragma once

#include <string>
#include <windows.h>

namespace ThemeManager {
    bool IsBusy();
    int ReadRegKey(const wchar_t* valueName, int defaultValue);
    bool WriteRegKey(const wchar_t* valueName, DWORD value);
    int GetState(); // -1 = Mixed, 0 = Dark, 1 = Light
    int GetNextToggleState();
    void Toggle(bool fromHotkey = false, bool forceNoOsd = false);
    void SetState(int targetState, bool showOsd = false);
    bool HasCliSwitch(const wchar_t* cmdLine, const wchar_t* switchName);
    bool HasNoOsdSwitch(const wchar_t* cmdLine);
    bool IsThemeSettingChange(LPARAM lParam);
    void OnSettingChange(LPARAM lParam, bool allowOverrideClear = true);
    void SyncObservedState();
    std::wstring GetTooltipText();
}
