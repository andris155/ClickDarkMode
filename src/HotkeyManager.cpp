#include "pch.h"
#include "HotkeyManager.h"
#include "Settings.h"
#include "resource.h"
#include <cwctype>

namespace HotkeyManager {

static bool s_isToggleRegistered = false;
static bool s_isDarkRegistered = false;
static bool s_isLightRegistered = false;
static HWND s_hBoundWnd = NULL;

std::wstring GetKeyDisplayName(UINT vk) {
    if (vk >= 'A' && vk <= 'Z') {
        return std::wstring(1, (wchar_t)vk);
    }
    if (vk >= '0' && vk <= '9') {
        return std::wstring(1, (wchar_t)vk);
    }
    if (vk >= VK_F1 && vk <= VK_F24) {
        return L"F" + std::to_wstring(vk - VK_F1 + 1);
    }

    switch (vk) {
        case VK_SPACE:   return L"Space";
        case VK_TAB:     return L"Tab";
        case VK_RETURN:  return L"Enter";
        case VK_ESCAPE:  return L"Escape";
        case VK_BACK:    return L"Backspace";
        case VK_DELETE:  return L"Delete";
        case VK_INSERT:  return L"Insert";
        case VK_HOME:    return L"Home";
        case VK_END:     return L"End";
        case VK_PRIOR:   return L"PageUp";
        case VK_NEXT:    return L"PageDown";
        case VK_UP:      return L"Up";
        case VK_DOWN:    return L"Down";
        case VK_LEFT:    return L"Left";
        case VK_RIGHT:   return L"Right";
        case VK_NUMPAD0: return L"Numpad0";
        case VK_NUMPAD1: return L"Numpad1";
        case VK_NUMPAD2: return L"Numpad2";
        case VK_NUMPAD3: return L"Numpad3";
        case VK_NUMPAD4: return L"Numpad4";
        case VK_NUMPAD5: return L"Numpad5";
        case VK_NUMPAD6: return L"Numpad6";
        case VK_NUMPAD7: return L"Numpad7";
        case VK_NUMPAD8: return L"Numpad8";
        case VK_NUMPAD9: return L"Numpad9";
        case VK_MULTIPLY: return L"NumpadMult";
        case VK_ADD:      return L"NumpadAdd";
        case VK_SUBTRACT: return L"NumpadSub";
        case VK_DECIMAL:  return L"NumpadDot";
        case VK_DIVIDE:   return L"NumpadDiv";
        case VK_CAPITAL:  return L"CapsLock";
        case VK_NUMLOCK:  return L"NumLock";
        case VK_SCROLL:   return L"ScrollLock";
        case VK_PAUSE:    return L"Pause";
        case VK_SNAPSHOT: return L"PrintScreen";
        case VK_APPS:     return L"AppsKey";
        case VK_OEM_3:   return L"`";
        case VK_OEM_MINUS: return L"-";
        case VK_OEM_PLUS:  return L"=";
        case VK_OEM_4:   return L"[";
        case VK_OEM_6:   return L"]";
        case VK_OEM_5:   return L"\\";
        case VK_OEM_1:   return L";";
        case VK_OEM_7:   return L"'";
        case VK_OEM_COMMA: return L",";
        case VK_OEM_PERIOD: return L".";
        case VK_OEM_2:   return L"/";
    }

    UINT scanCode = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    if (scanCode != 0) {
        LONG lParam = (scanCode << 16);
        if (vk == VK_RCONTROL || vk == VK_RMENU || vk == VK_INSERT ||
            vk == VK_DELETE || vk == VK_HOME || vk == VK_END ||
            vk == VK_PRIOR || vk == VK_NEXT || vk == VK_LEFT ||
            vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN ||
            vk == VK_DIVIDE || vk == VK_NUMLOCK) {
            lParam |= (1 << 24);
        }
        wchar_t name[64] = { 0 };
        if (GetKeyNameTextW(lParam, name, 64) > 0) {
            return name;
        }
    }

    return L"Key" + std::to_wstring(vk);
}

static UINT ParseKeyName(const std::wstring& keyName) {
    if (keyName.empty()) return 0;

    if (keyName.length() == 1) {
        wchar_t ch = ::towupper(keyName[0]);
        if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) {
            return (UINT)ch;
        }
        if (ch == '`' || ch == '~') return VK_OEM_3;
        if (ch == '-' || ch == '_') return VK_OEM_MINUS;
        if (ch == '=' || ch == '+') return VK_OEM_PLUS;
        if (ch == '[' || ch == '{') return VK_OEM_4;
        if (ch == ']' || ch == '}') return VK_OEM_6;
        if (ch == '\\' || ch == '|') return VK_OEM_5;
        if (ch == ';' || ch == ':') return VK_OEM_1;
        if (ch == '\'' || ch == '"') return VK_OEM_7;
        if (ch == ',' || ch == '<') return VK_OEM_COMMA;
        if (ch == '.' || ch == '>') return VK_OEM_PERIOD;
        if (ch == '/' || ch == '?') return VK_OEM_2;
    }

    std::wstring lower = keyName;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);

    if (lower[0] == L'f' && lower.length() > 1) {
        try {
            std::wstring suffix = lower.substr(1);
            size_t idx = 0;
            int fNum = std::stoi(suffix, &idx);
            if (idx == suffix.length() && fNum >= 1 && fNum <= 24) {
                return VK_F1 + (fNum - 1);
            }
        } catch (...) {}
    }

    if (lower == L"space") return VK_SPACE;
    if (lower == L"tab") return VK_TAB;
    if (lower == L"enter" || lower == L"return") return VK_RETURN;
    if (lower == L"esc" || lower == L"escape") return VK_ESCAPE;
    if (lower == L"backspace" || lower == L"bs") return VK_BACK;
    if (lower == L"delete" || lower == L"del") return VK_DELETE;
    if (lower == L"insert" || lower == L"ins") return VK_INSERT;
    if (lower == L"home") return VK_HOME;
    if (lower == L"end") return VK_END;
    if (lower == L"pgup" || lower == L"pageup") return VK_PRIOR;
    if (lower == L"pgdn" || lower == L"pagedown") return VK_NEXT;
    if (lower == L"up") return VK_UP;
    if (lower == L"down") return VK_DOWN;
    if (lower == L"left") return VK_LEFT;
    if (lower == L"right") return VK_RIGHT;
    if (lower == L"capslock") return VK_CAPITAL;
    if (lower == L"numlock") return VK_NUMLOCK;
    if (lower == L"scrolllock") return VK_SCROLL;
    if (lower == L"pause") return VK_PAUSE;
    if (lower == L"printscreen" || lower == L"prtsc") return VK_SNAPSHOT;
    if (lower == L"appskey" || lower == L"apps") return VK_APPS;
    if (lower == L"numpadmult" || lower == L"numpad*") return VK_MULTIPLY;
    if (lower == L"numpadadd" || lower == L"numpad+") return VK_ADD;
    if (lower == L"numpadsub" || lower == L"numpad-") return VK_SUBTRACT;
    if (lower == L"numpaddot" || lower == L"numpad.") return VK_DECIMAL;
    if (lower == L"numpaddiv" || lower == L"numpad/") return VK_DIVIDE;
    if (lower.rfind(L"numpad", 0) == 0 && lower.length() == 7 && lower[6] >= L'0' && lower[6] <= L'9') {
        return VK_NUMPAD0 + (lower[6] - L'0');
    }
    if (lower.rfind(L"key", 0) == 0 && lower.length() > 3) {
        try {
            std::wstring suffix = lower.substr(3);
            size_t idx = 0;
            int vkNum = std::stoi(suffix, &idx);
            if (idx == suffix.length() && vkNum >= 1 && vkNum <= 254) {
                return (UINT)vkNum;
            }
        } catch (...) {}
    }

    return 0;
}

ParsedHotkey ParseAhkHotkey(const std::wstring& ahkKey) {
    ParsedHotkey result;
    size_t i = 0;
    while (i < ahkKey.length()) {
        wchar_t ch = ahkKey[i];
        if (ch == L'^') {
            result.fsModifiers |= MOD_CONTROL;
            i++;
        } else if (ch == L'!') {
            result.fsModifiers |= MOD_ALT;
            i++;
        } else if (ch == L'+') {
            result.fsModifiers |= MOD_SHIFT;
            i++;
        } else if (ch == L'#') {
            result.fsModifiers |= MOD_WIN;
            i++;
        } else {
            break;
        }
    }

    std::wstring keyPart = ahkKey.substr(i);
    result.vk = ParseKeyName(keyPart);
    result.isValid = (result.vk != 0);
    return result;
}

std::wstring FormatAhkHotkey(UINT vk, UINT fsModifiers) {
    std::wstring str;
    if (fsModifiers & MOD_WIN)     str += L"#";
    if (fsModifiers & MOD_CONTROL) str += L"^";
    if (fsModifiers & MOD_ALT)     str += L"!";
    if (fsModifiers & MOD_SHIFT)   str += L"+";

    if (vk >= 'A' && vk <= 'Z') {
        str += (wchar_t)::towlower((wchar_t)vk);
    } else if (vk >= '0' && vk <= '9') {
        str += (wchar_t)vk;
    } else if (vk >= VK_F1 && vk <= VK_F24) {
        str += L"F" + std::to_wstring(vk - VK_F1 + 1);
    } else {
        std::wstring name = GetKeyDisplayName(vk);
        if (ParseKeyName(name) == vk) {
            str += name;
        } else {
            str += L"Key" + std::to_wstring(vk);
        }
    }
    return str;
}

std::wstring FormatPreview(const ParsedHotkey& hk) {
    if (!hk.isValid || hk.vk == 0) {
        return L"(None)";
    }

    std::wstring preview;
    if (hk.fsModifiers & MOD_WIN)     preview += L"Win + ";
    if (hk.fsModifiers & MOD_CONTROL) preview += L"Ctrl + ";
    if (hk.fsModifiers & MOD_ALT)     preview += L"Alt + ";
    if (hk.fsModifiers & MOD_SHIFT)   preview += L"Shift + ";

    preview += GetKeyDisplayName(hk.vk);
    return preview;
}

static bool RegisterSingleHotkey(HWND target, int id, const std::wstring& hkStr) {
    if (hkStr.empty()) return false;
    ParsedHotkey hk = ParseAhkHotkey(hkStr);
    if (!hk.isValid) return false;
    BOOL res = RegisterHotKey(target, id, hk.fsModifiers | MOD_NOREPEAT, hk.vk);
    if (!res) {
        res = RegisterHotKey(target, id, hk.fsModifiers, hk.vk);
    }
    return (res != FALSE);
}

bool Register(HWND hWnd) {
    HWND oldWnd = s_hBoundWnd;
    if (oldWnd) {
        Unregister(oldWnd);
    }
    if (hWnd) s_hBoundWnd = hWnd;
    if (!s_hBoundWnd) {
        s_hBoundWnd = FindWindowW(L"ClickDarkMode_MessageWndClass", NULL);
    }
    HWND target = s_hBoundWnd;
    if (!target) return false;

    if (target != oldWnd) {
        Unregister(target);
    }

    if (g_Settings.hotkeyEnabled) {
        s_isToggleRegistered = RegisterSingleHotkey(target, ID_HOTKEY_TOGGLE, g_Settings.hotkey);
    }
    if (g_Settings.forceHotkeysEnabled) {
        s_isDarkRegistered = RegisterSingleHotkey(target, ID_HOTKEY_DARK, g_Settings.darkHotkey);
        s_isLightRegistered = RegisterSingleHotkey(target, ID_HOTKEY_LIGHT, g_Settings.lightHotkey);
    }
    return s_isToggleRegistered || s_isDarkRegistered || s_isLightRegistered;
}

void Unregister(HWND hWnd) {
    HWND target = hWnd ? hWnd : s_hBoundWnd;
    if (!target) {
        target = FindWindowW(L"ClickDarkMode_MessageWndClass", NULL);
    }
    if (!target) return;
    if (s_isToggleRegistered) {
        UnregisterHotKey(target, ID_HOTKEY_TOGGLE);
        s_isToggleRegistered = false;
    }
    if (s_isDarkRegistered) {
        UnregisterHotKey(target, ID_HOTKEY_DARK);
        s_isDarkRegistered = false;
    }
    if (s_isLightRegistered) {
        UnregisterHotKey(target, ID_HOTKEY_LIGHT);
        s_isLightRegistered = false;
    }
}

bool HasSelfConflict() {
    auto sameHotkey = [](const std::wstring& a, const std::wstring& b) {
        if (a.empty() || b.empty()) return false;
        ParsedHotkey pa = ParseAhkHotkey(a);
        ParsedHotkey pb = ParseAhkHotkey(b);
        return pa.isValid && pb.isValid && pa.vk == pb.vk && pa.fsModifiers == pb.fsModifiers;
    };

    if (g_Settings.hotkeyEnabled && g_Settings.forceHotkeysEnabled) {
        if (sameHotkey(g_Settings.hotkey, g_Settings.darkHotkey) ||
            sameHotkey(g_Settings.hotkey, g_Settings.lightHotkey)) {
            return true;
        }
    }
    if (g_Settings.forceHotkeysEnabled) {
        if (sameHotkey(g_Settings.darkHotkey, g_Settings.lightHotkey)) {
            return true;
        }
    }
    return false;
}

bool HasConflict() {
    if (g_Settings.hotkeyEnabled && !g_Settings.hotkey.empty() && !s_isToggleRegistered) return true;
    if (g_Settings.forceHotkeysEnabled) {
        if (!g_Settings.darkHotkey.empty() && !s_isDarkRegistered) return true;
        if (!g_Settings.lightHotkey.empty() && !s_isLightRegistered) return true;
    }
    return false;
}

} // namespace HotkeyManager
