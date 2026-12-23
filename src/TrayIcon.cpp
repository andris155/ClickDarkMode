#include "pch.h"
#include "TrayIcon.h"
#include "ThemeManager.h"
#include "Settings.h"
#include "LocalizationManager.h"
#include "ThemeHelper.h"
#include "DpiHelper.h"
#include "App.xaml.h"
#include "OverlayWindow.h"
#include "ScheduleManager.h"
#include "resource.h"
#include "version.h"

#include <microsoft.ui.xaml.window.h>
#include <winrt/Microsoft.UI.Interop.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Windowing.h>
#include <winrt/Microsoft.Windows.Storage.Pickers.h>
#include <commctrl.h>
#include <dwmapi.h>

namespace TrayIcon {

static LRESULT CALLBACK TrayMenuAnchorSubclassProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR /*dwRefData*/) {
    if (uMsg == WM_ERASEBKGND) {
        return 1;
    }
    if (uMsg == WM_PAINT) {
        PAINTSTRUCT ps;
        BeginPaint(hWnd, &ps);
        EndPaint(hWnd, &ps);
        return 0;
    }
    if (uMsg == WM_NCDESTROY) {
        RemoveWindowSubclass(hWnd, TrayMenuAnchorSubclassProc, uIdSubclass);
    }
    return DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

static HWND s_hOwnerWnd = NULL;
static NOTIFYICONDATAW s_nid = { sizeof(s_nid) };
static HICON s_hCurrentIcon = NULL;
static std::wstring s_activeIconFile = L"";
static int s_activeIconNumber = 0;
static int s_activeIconCx = 0;
static int s_activeIconCy = 0;
static std::wstring s_activeTip;
static bool s_isInstalled = false;

// WinUI 3 Tray Menu flyout & anchor window (ClickBrightness design)
static winrt::Microsoft::UI::Xaml::Window s_trayMenuWindow{ nullptr };
static winrt::Microsoft::UI::Xaml::Controls::Grid s_trayMenuRoot{ nullptr };
static winrt::Microsoft::UI::Xaml::Controls::MenuFlyout s_trayMenuFlyout{ nullptr };
static winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutItem s_toggleItem{ nullptr };
static winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutSubItem s_modeSubMenu{ nullptr };
static winrt::Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem s_darkModeItem{ nullptr };
static winrt::Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem s_lightModeItem{ nullptr };
static winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutSubItem s_targetSubMenu{ nullptr };
static winrt::Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem s_targetBothItem{ nullptr };
static winrt::Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem s_targetAppsItem{ nullptr };
static winrt::Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem s_targetSystemItem{ nullptr };
static winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutItem s_settingsItem{ nullptr };
static winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutItem s_aboutItem{ nullptr };
static winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutItem s_exitItem{ nullptr };

static HWND s_hTrayMenuWnd = NULL;
static std::atomic<bool> s_isMenuOpen{ false };
static std::atomic<ULONGLONG> s_lastMenuCloseTick{ 0 };
static ULONGLONG s_lastTrayLeftClick = 0;
static ULONGLONG s_lastTrayRightClick = 0;

typedef int(WINAPI* PFN_PickIconDlg)(HWND, LPWSTR, UINT, int*);

static std::wstring ResolvePath(const std::wstring& path) {
    wchar_t expanded[MAX_PATH] = { 0 };
    ExpandEnvironmentStringsW(path.c_str(), expanded, MAX_PATH);

    if (GetFileAttributesW(expanded) != INVALID_FILE_ATTRIBUTES) {
        return std::wstring(expanded);
    }

    wchar_t moduleDir[MAX_PATH] = { 0 };
    GetModuleFileNameW(NULL, moduleDir, MAX_PATH);
    wchar_t* lastSlash = wcsrchr(moduleDir, L'\\');
    if (lastSlash) *(lastSlash + 1) = L'\0';
    std::wstring candidate = std::wstring(moduleDir) + expanded;
    if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) {
        return candidate;
    }

    candidate = std::wstring(moduleDir) + L"resources\\" + expanded;
    if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) {
        return candidate;
    }

    wchar_t sysDir[MAX_PATH] = { 0 };
    GetSystemDirectoryW(sysDir, MAX_PATH);
    candidate = std::wstring(sysDir) + L"\\" + expanded;
    if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) {
        return candidate;
    }

    wchar_t winDir[MAX_PATH] = { 0 };
    if (GetWindowsDirectoryW(winDir, MAX_PATH) > 0) {
        candidate = std::wstring(winDir) + L"\\" + expanded;
        if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return candidate;
        }
    }

    return std::wstring(expanded);
}

struct BundledIconEntry {
    const wchar_t* name;
    int resId;
};

static constexpr BundledIconEntry kBundledIcons[] = {
    { L"sun.ico", IDI_ICON_SUN },
    { L"sun-white.ico", IDI_ICON_SUN_WHITE },
    { L"sun-icon-white.ico", IDI_ICON_SUN_WHITE },
    { L"sun-dark.ico", IDI_ICON_SUN_DARK },
    { L"sun-icon-black.ico", IDI_ICON_SUN_DARK },
    { L"sun-black.ico", IDI_ICON_SUN_BLACK },
    { L"sun-red.ico", IDI_ICON_SUN_RED },
    { L"sun-orange.ico", IDI_ICON_SUN_ORANGE },
    { L"sun-green.ico", IDI_ICON_SUN_GREEN },
    { L"sun-teal.ico", IDI_ICON_SUN_TEAL },
    { L"sun-blue.ico", IDI_ICON_SUN_BLUE },
    { L"sun-purple.ico", IDI_ICON_SUN_PURPLE },
    { L"sun-pink.ico", IDI_ICON_SUN_PINK },
    { L"sun-gray.ico", IDI_ICON_SUN_GRAY },
    { L"moon.ico", IDI_ICON_MOON },
    { L"moon-white.ico", IDI_ICON_MOON_WHITE },
    { L"moon-icon-white.ico", IDI_ICON_MOON_WHITE },
    { L"moon-dark.ico", IDI_ICON_MOON_DARK },
    { L"moon-icon-black.ico", IDI_ICON_MOON_DARK },
    { L"moon-black.ico", IDI_ICON_MOON_DARK },
    { L"moon-yellow.ico", IDI_ICON_MOON_YELLOW },
    { L"moon-red.ico", IDI_ICON_MOON_RED },
    { L"moon-orange.ico", IDI_ICON_MOON_ORANGE },
    { L"moon-green.ico", IDI_ICON_MOON_GREEN },
    { L"moon-teal.ico", IDI_ICON_MOON_TEAL },
    { L"moon-purple.ico", IDI_ICON_MOON_PURPLE },
    { L"moon-pink.ico", IDI_ICON_MOON_PINK },
    { L"moon-gray.ico", IDI_ICON_MOON_GRAY },
    { L"program.ico", IDI_APP_ICON },
};

static std::wstring ExtractLowerFileName(const std::wstring& path) {
    std::wstring pLower = path;
    std::transform(pLower.begin(), pLower.end(), pLower.begin(), ::towlower);
    size_t slash = pLower.find_last_of(L"\\/");
    return (slash != std::wstring::npos) ? pLower.substr(slash + 1) : pLower;
}

bool IsBundledIcon(const std::wstring& path) {
    if (path.find_first_of(L"\\/") != std::wstring::npos) {
        return false;
    }
    std::wstring fname = ExtractLowerFileName(path);
    for (const auto& entry : kBundledIcons) {
        if (fname == entry.name) return true;
    }
    return false;
}

HICON LoadIconResource(const std::wstring& path, int iconNumber, int cx, int cy) {
    HINSTANCE hInst = GetModuleHandleW(NULL);
    bool isBareName = (path.find_first_of(L"\\/") == std::wstring::npos);

    if (isBareName) {
        std::wstring fname = ExtractLowerFileName(path);
        for (const auto& entry : kBundledIcons) {
            if (fname == entry.name || (path == L"<bundle>" && iconNumber == entry.resId)) {
                HICON h = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(entry.resId), IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR);
                if (h) return h;
            }
        }
    }

    std::wstring fullPath = ResolvePath(path.empty() ? L"shell32.dll" : path);

    size_t dotPos = fullPath.find_last_of(L'.');
    if (dotPos != std::wstring::npos) {
        std::wstring ext = fullPath.substr(dotPos);
        std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
        if (ext == L".ico") {
            HICON hIco = (HICON)LoadImageW(NULL, fullPath.c_str(), IMAGE_ICON, cx, cy, LR_LOADFROMFILE);
            if (hIco) return hIco;
        }
    }

    HICON hIcon = NULL;
    UINT iconId = 0;
    int index0 = (iconNumber > 0) ? (iconNumber - 1) : 0;

    UINT extracted = PrivateExtractIconsW(fullPath.c_str(), index0, cx, cy, &hIcon, &iconId, 1, LR_LOADFROMFILE);
    if (extracted > 0 && hIcon) {
        return hIcon;
    }

    HICON hLarge = NULL, hSmall = NULL;
    UINT res = ExtractIconExW(fullPath.c_str(), index0, &hLarge, &hSmall, 1);
    if (res > 0) {
        if (cx <= 16 && hSmall) {
            if (hLarge) DestroyIcon(hLarge);
            return hSmall;
        }
        if (hLarge) {
            if (hSmall) DestroyIcon(hSmall);
            return hLarge;
        }
        if (hSmall) return hSmall;
    }

    // Fallback: shell32.dll default or embedded application icon
    wchar_t sysDir[MAX_PATH] = { 0 };
    GetSystemDirectoryW(sysDir, MAX_PATH);
    std::wstring shell32 = std::wstring(sysDir) + L"\\shell32.dll";
    int fallbackIndex = 43; // 44 (1-based) is index 43
    PrivateExtractIconsW(shell32.c_str(), fallbackIndex, cx, cy, &hIcon, &iconId, 1, LR_LOADFROMFILE);
    if (!hIcon) {
        hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR);
    }
    return hIcon;
}

bool PickIcon(HWND hWndParent, std::wstring& inOutFile, int& inOutNumber) {
    HMODULE hShell = LoadLibraryW(L"shell32.dll");
    if (!hShell) return false;

    PFN_PickIconDlg pfnPickIconDlg = (PFN_PickIconDlg)GetProcAddress(hShell, "PickIconDlg");
    if (!pfnPickIconDlg) {
        pfnPickIconDlg = (PFN_PickIconDlg)GetProcAddress(hShell, (LPCSTR)62);
    }

    if (!pfnPickIconDlg) {
        FreeLibrary(hShell);
        return false;
    }

    // Default to %SystemRoot%\System32\SHELL32.dll if bundled or empty
    std::wstring initialFile = inOutFile;
    if (IsBundledIcon(initialFile) || initialFile.empty()) {
        wchar_t sysDir[MAX_PATH] = { 0 };
        GetSystemDirectoryW(sysDir, MAX_PATH);
        initialFile = std::wstring(sysDir) + L"\\SHELL32.dll";
        if (inOutNumber <= 0) inOutNumber = 1;
    } else {
        wchar_t expanded[MAX_PATH] = { 0 };
        ExpandEnvironmentStringsW(initialFile.c_str(), expanded, MAX_PATH);
        initialFile = expanded;
    }

    wchar_t szBuffer[MAX_PATH] = { 0 };
    wcsncpy_s(szBuffer, MAX_PATH, initialFile.c_str(), _TRUNCATE);
    int iconIdx0 = (inOutNumber > 0) ? (inOutNumber - 1) : 0;

    int res = pfnPickIconDlg(hWndParent, szBuffer, MAX_PATH, &iconIdx0);
    FreeLibrary(hShell);

    if (res == 1) {
        inOutFile = szBuffer;
        inOutNumber = iconIdx0 + 1;
        return true;
    }
    return false;
}

winrt::Windows::Foundation::IAsyncOperation<bool> PickIconFileAsync(HWND hWndParent, std::shared_ptr<PickedIconResult> result) {
    if (!result) co_return false;
    try {
        auto windowId = winrt::Microsoft::UI::GetWindowIdFromWindow(hWndParent);
        winrt::Microsoft::Windows::Storage::Pickers::FileOpenPicker picker(windowId);
        picker.ViewMode(winrt::Microsoft::Windows::Storage::Pickers::PickerViewMode::Thumbnail);
        picker.SuggestedStartLocation(winrt::Microsoft::Windows::Storage::Pickers::PickerLocationId::ComputerFolder);
        picker.FileTypeFilter().Append(L".ico");
        picker.FileTypeFilter().Append(L".dll");
        picker.FileTypeFilter().Append(L".exe");
        picker.FileTypeFilter().Append(L".icl");

        auto file = co_await picker.PickSingleFileAsync();
        if (!file) {
            co_return false;
        }

        std::wstring path = file.Path().c_str();
        if (path.empty()) {
            co_return false;
        }

        // For container binaries (.dll/.exe/.icl), let the user pick the icon index inside the file
        size_t dotPos = path.rfind(L'.');
        if (dotPos != std::wstring::npos) {
            std::wstring ext = path.substr(dotPos);
            if (_wcsicmp(ext.c_str(), L".dll") == 0 ||
                _wcsicmp(ext.c_str(), L".exe") == 0 ||
                _wcsicmp(ext.c_str(), L".icl") == 0) {
                if (!IsWindow(hWndParent)) co_return false;
                std::wstring chosenFile = path;
                int chosenNum = 1;
                if (PickIcon(hWndParent, chosenFile, chosenNum)) {
                    result->picked = true;
                    result->file = chosenFile;
                    result->number = chosenNum;
                    co_return true;
                }
                co_return false;
            }
        }

        result->picked = true;
        result->file = path;
        result->number = 1;
        co_return true;
    }
    catch (...) {
        // Fallback to shell32 PickIconDlg if Windows App SDK picker is unavailable
        if (!IsWindow(hWndParent)) co_return false;
        std::wstring chosenFile = result->file;
        int chosenNum = result->number;
        if (PickIcon(hWndParent, chosenFile, chosenNum)) {
            result->picked = true;
            result->file = chosenFile;
            result->number = chosenNum;
            co_return true;
        }
        co_return false;
    }
}

static void InitTrayMenu() {
    if (s_trayMenuWindow && s_trayMenuFlyout) return;

    try {
        s_trayMenuWindow = winrt::Microsoft::UI::Xaml::Window();
        auto windowNative = s_trayMenuWindow.try_as<::IWindowNative>();
        if (windowNative) {
            windowNative->get_WindowHandle(&s_hTrayMenuWnd);
        }

        if (s_hTrayMenuWnd) {
            auto windowId = winrt::Microsoft::UI::GetWindowIdFromWindow(s_hTrayMenuWnd);
            auto appWnd = winrt::Microsoft::UI::Windowing::AppWindow::GetFromWindowId(windowId);
            if (appWnd) {
                auto p = appWnd.Presenter().try_as<winrt::Microsoft::UI::Windowing::OverlappedPresenter>();
                if (p) {
                    p.SetBorderAndTitleBar(false, false);
                    p.IsAlwaysOnTop(true);
                    p.IsResizable(false);
                    p.IsMinimizable(false);
                    p.IsMaximizable(false);
                }
            }

            // Strip window decorations and ensure dummy anchor window is 100% invisible
            LONG_PTR style = GetWindowLongPtrW(s_hTrayMenuWnd, GWL_STYLE);
            style &= ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_BORDER | WS_DLGFRAME);
            style |= WS_POPUP;
            SetWindowLongPtrW(s_hTrayMenuWnd, GWL_STYLE, style);

            LONG_PTR exStyle = GetWindowLongPtrW(s_hTrayMenuWnd, GWL_EXSTYLE);
            exStyle &= ~(WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE | WS_EX_DLGMODALFRAME);
            exStyle |= WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED;
            SetWindowLongPtrW(s_hTrayMenuWnd, GWL_EXSTYLE, exStyle);
            SetLayeredWindowAttributes(s_hTrayMenuWnd, 0, 0, LWA_ALPHA);

            HRGN hRgn = CreateRectRgn(0, 0, 0, 0);
            if (hRgn && SetWindowRgn(s_hTrayMenuWnd, hRgn, TRUE) == 0) {
                DeleteObject(hRgn);
            }

            SetWindowSubclass(s_hTrayMenuWnd, TrayMenuAnchorSubclassProc, 1, 0);

            COLORREF borderColor = DWMWA_COLOR_NONE;
            DwmSetWindowAttribute(s_hTrayMenuWnd, DWMWA_BORDER_COLOR, &borderColor, sizeof(borderColor));

            DWM_WINDOW_CORNER_PREFERENCE cornerPref = DWMWCP_DONOTROUND;
            DwmSetWindowAttribute(s_hTrayMenuWnd, DWMWA_WINDOW_CORNER_PREFERENCE, &cornerPref, sizeof(cornerPref));
        }

        s_trayMenuRoot = winrt::Microsoft::UI::Xaml::Controls::Grid();
        s_trayMenuRoot.Background(winrt::Microsoft::UI::Xaml::Media::SolidColorBrush(winrt::Microsoft::UI::Colors::Transparent()));
        s_trayMenuWindow.Content(s_trayMenuRoot);

        s_trayMenuFlyout = winrt::Microsoft::UI::Xaml::Controls::MenuFlyout();

        // 1. Toggle Mode
        s_toggleItem = winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutItem();
        s_toggleItem.Text(g_Loc.Get(L"Tray_Toggle", L"Toggle Mode"));
        s_toggleItem.Height(32.0);
        s_toggleItem.Padding({ 11.0, 4.0, 11.0, 5.0 });
        auto iconToggle = winrt::Microsoft::UI::Xaml::Controls::FontIcon();
        iconToggle.Glyph(L"\xE790");
        s_toggleItem.Icon(iconToggle);
        s_toggleItem.Click([](auto&&, auto&&) {
            if (s_trayMenuFlyout) {
                s_trayMenuFlyout.Hide();
            }
            ThemeManager::Toggle();
        });
        s_trayMenuFlyout.Items().Append(s_toggleItem);

        // 1a. Mode Submenu (Dark Mode / Light Mode)
        s_modeSubMenu = winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutSubItem();
        s_modeSubMenu.Text(g_Loc.Get(L"Tray_Mode", L"Mode"));
        auto iconMode = winrt::Microsoft::UI::Xaml::Controls::FontIcon();
        iconMode.Glyph(L"\xE706");
        s_modeSubMenu.Icon(iconMode);

        auto makeModeItem = [](int targetState, const wchar_t* glyph, const wchar_t* label) {
            auto item = winrt::Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem();
            item.Text(label);
            item.Height(32.0);
            item.Padding({ 11.0, 4.0, 11.0, 5.0 });
            auto icon = winrt::Microsoft::UI::Xaml::Controls::FontIcon();
            icon.Glyph(glyph);
            item.Icon(icon);
            item.Click([targetState](auto&&, auto&&) {
                if (s_trayMenuFlyout) {
                    s_trayMenuFlyout.Hide();
                }
                ScheduleManager::ClearPowerDarkOverride();
                ThemeManager::SetState(targetState, g_Settings.osdIconClickEnabled);
            });
            return item;
        };

        s_darkModeItem = makeModeItem(0, L"\xE708", g_Loc.Get(L"OSD_DarkMode", L"Dark Mode").c_str());
        s_lightModeItem = makeModeItem(1, L"\xE706", g_Loc.Get(L"OSD_LightMode", L"Light Mode").c_str());
        s_modeSubMenu.Items().Append(s_darkModeItem);
        s_modeSubMenu.Items().Append(s_lightModeItem);
        s_trayMenuFlyout.Items().Append(s_modeSubMenu);

        // 1b. Target Submenu (Apps & Windows / Apps Only / Windows Only)
        s_targetSubMenu = winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutSubItem();
        s_targetSubMenu.Text(g_Loc.Get(L"Tray_Target", L"Target"));
        auto iconTarget = winrt::Microsoft::UI::Xaml::Controls::FontIcon();
        iconTarget.Glyph(L"\xE7F4");
        s_targetSubMenu.Icon(iconTarget);

        auto makeTargetItem = [](const wchar_t* targetVal, const wchar_t* label) {
            auto item = winrt::Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem();
            item.Text(label);
            item.Height(32.0);
            item.Padding({ 11.0, 4.0, 11.0, 5.0 });
            item.Click([targetVal](auto&&, auto&&) {
                if (s_trayMenuFlyout) {
                    s_trayMenuFlyout.Hide();
                }
                if (g_Settings.target != targetVal) {
                    g_Settings.target = targetVal;
                    ThemeManager::SyncObservedState();
                    g_Settings.Save();
                    SyncUI();
                    g_OverlayWindow.SyncWithSystem();
                    OnSettingsThemeChanged();
                    ScheduleManager::Refresh(false);
                }
            });
            return item;
        };

        s_targetBothItem = makeTargetItem(L"Both", g_Loc.Get(L"OSD_TargetBoth", L"Apps & Windows").c_str());
        s_targetAppsItem = makeTargetItem(L"Apps", g_Loc.Get(L"OSD_TargetApps", L"Apps Only").c_str());
        s_targetSystemItem = makeTargetItem(L"System", g_Loc.Get(L"OSD_TargetSystem", L"Windows Only").c_str());
        s_targetSubMenu.Items().Append(s_targetBothItem);
        s_targetSubMenu.Items().Append(s_targetAppsItem);
        s_targetSubMenu.Items().Append(s_targetSystemItem);
        s_trayMenuFlyout.Items().Append(s_targetSubMenu);

        // Separator
        s_trayMenuFlyout.Items().Append(winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutSeparator());

        // 2. Settings...
        s_settingsItem = winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutItem();
        s_settingsItem.Text(g_Loc.Get(L"Tray_Settings", L"Settings..."));
        s_settingsItem.Height(32.0);
        s_settingsItem.Padding({ 11.0, 4.0, 11.0, 5.0 });
        auto iconSettings = winrt::Microsoft::UI::Xaml::Controls::FontIcon();
        iconSettings.Glyph(L"\xE713");
        s_settingsItem.Icon(iconSettings);
        s_settingsItem.Click([](auto&&, auto&&) {
            if (s_trayMenuFlyout) {
                s_trayMenuFlyout.Hide();
            }
            ShowSettingsWindow();
        });
        s_trayMenuFlyout.Items().Append(s_settingsItem);

        // Separator
        s_trayMenuFlyout.Items().Append(winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutSeparator());

        // 3. About info (disabled item)
        s_aboutItem = winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutItem();
        s_aboutItem.Text(L"ClickDarkMode " CDM_VERSION_V_WSTR);
        s_aboutItem.Height(32.0);
        s_aboutItem.Padding({ 11.0, 4.0, 11.0, 5.0 });
        auto iconInfo = winrt::Microsoft::UI::Xaml::Controls::FontIcon();
        iconInfo.Glyph(L"\xE946");
        s_aboutItem.Icon(iconInfo);
        s_aboutItem.IsEnabled(false);
        s_trayMenuFlyout.Items().Append(s_aboutItem);

        // 4. Exit
        s_exitItem = winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutItem();
        s_exitItem.Text(g_Loc.Get(L"Tray_Exit", L"Exit"));
        s_exitItem.Height(32.0);
        s_exitItem.Padding({ 11.0, 4.0, 11.0, 5.0 });
        auto iconExit = winrt::Microsoft::UI::Xaml::Controls::FontIcon();
        iconExit.Glyph(L"\xE7E8");
        s_exitItem.Icon(iconExit);
        s_exitItem.Click([](auto&&, auto&&) {
            if (s_trayMenuFlyout) {
                s_trayMenuFlyout.Hide();
            }
            ExitApp();
        });
        s_trayMenuFlyout.Items().Append(s_exitItem);

        s_trayMenuFlyout.Opened([](auto&&, auto&&) {
            s_isMenuOpen = true;
        });

        s_trayMenuFlyout.Closed([](auto&&, auto&&) {
            s_isMenuOpen = false;
            s_lastMenuCloseTick = GetTickCount64();
            if (s_hTrayMenuWnd) {
                ShowWindow(s_hTrayMenuWnd, SW_HIDE);
            }
        });

        // Position window offscreen first so pre-activation never flickers or steals focus
        if (s_hTrayMenuWnd) {
            SetWindowPos(s_hTrayMenuWnd, HWND_TOPMOST, -32000, -32000, 1, 1, SWP_NOACTIVATE | SWP_HIDEWINDOW);
        }

        HWND hPrevFocus = GetForegroundWindow();
        s_trayMenuWindow.Activate();
        if (s_hTrayMenuWnd) {
            ShowWindow(s_hTrayMenuWnd, SW_HIDE);
        }
        if (hPrevFocus && hPrevFocus != s_hTrayMenuWnd) {
            SetForegroundWindow(hPrevFocus);
        }

        // Reset so pre-activation does not block the user's first click
        s_lastMenuCloseTick = 0;
        s_isMenuOpen = false;
    } catch (...) {
        CloseTrayMenu();
    }
}

bool Init(HWND hWnd) {
    s_hOwnerWnd = hWnd;
    ZeroMemory(&s_nid, sizeof(s_nid));
    s_nid.cbSize = sizeof(NOTIFYICONDATAW);
    s_nid.hWnd = hWnd;
    s_nid.uID = 1;
    s_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    s_nid.uCallbackMessage = WM_APP_TRAYMSG;
    s_nid.uVersion = NOTIFYICON_VERSION_4;

    // Reset cached icon/tooltip state so re-initialization (e.g. after TaskbarCreated)
    // always repopulates s_nid.hIcon and s_nid.szTip before NIM_ADD.
    s_isInstalled = false;
    s_activeIconFile.clear();
    s_activeIconNumber = 0;
    s_activeIconCx = 0;
    s_activeIconCy = 0;
    s_activeTip.clear();

    SyncUI();

    BOOL bRes = Shell_NotifyIconW(NIM_ADD, &s_nid);
    if (!bRes) {
        bRes = Shell_NotifyIconW(NIM_MODIFY, &s_nid);
    }
    if (bRes) {
        Shell_NotifyIconW(NIM_SETVERSION, &s_nid);
        s_isInstalled = true;
    }
    return (bRes == TRUE);
}

void Remove() {
    CloseTrayMenu();
    if (s_isInstalled) {
        Shell_NotifyIconW(NIM_DELETE, &s_nid);
        s_isInstalled = false;
    }
    s_activeIconFile.clear();
    s_activeIconNumber = 1;
    if (s_hCurrentIcon) {
        DestroyIcon(s_hCurrentIcon);
        s_hCurrentIcon = NULL;
    }
}

void SyncUI() {
    int state = ThemeManager::GetState();
    int effectiveState = (state == -1) ? ThemeManager::ReadRegKey(L"AppsUseLightTheme", 1) : state;

    std::wstring targetFile;
    int targetNum = 1;

    if (g_Settings.trayIconMode == 2) {
        // Disabled, use the program icon
        targetFile = L"program.ico";
        targetNum = 1;
    } else if (g_Settings.trayIconMode == 0) {
        // Follow Windows (system)
        int sysUsesLight = ThemeManager::ReadRegKey(L"SystemUsesLightTheme", 0);
        if (sysUsesLight == 1) {
            // Light taskbar: use dark icons
            if (g_Settings.dualIcons && (effectiveState == 0)) {
                targetFile = L"moon-dark.ico";
            } else {
                targetFile = L"sun-dark.ico";
            }
        } else {
            // Dark taskbar: use light icons
            if (g_Settings.dualIcons && (effectiveState == 0)) {
                targetFile = L"moon-white.ico";
            } else {
                targetFile = L"sun-white.ico";
            }
        }
        targetNum = 1;
    } else {
        // Custom
        bool useDark = g_Settings.dualIcons && (effectiveState == 0);
        targetFile = useDark ? g_Settings.darkIconFile : g_Settings.iconFile;
        targetNum = useDark ? g_Settings.darkIconNumber : g_Settings.iconNumber;
    }

    HWND hTray = FindWindowW(L"Shell_TrayWnd", NULL);
    UINT trayDpi = hTray ? GetDpiForWindow(hTray) : 0;
    int cx = (trayDpi > 0) ? GetSystemMetricsForDpi(SM_CXSMICON, trayDpi) : GetSystemMetrics(SM_CXSMICON);
    int cy = (trayDpi > 0) ? GetSystemMetricsForDpi(SM_CYSMICON, trayDpi) : GetSystemMetrics(SM_CYSMICON);
    if (cx <= 0) cx = 16;
    if (cy <= 0) cy = 16;

    HICON hOldIconToDestroy = NULL;
    bool iconChanged = (!s_hCurrentIcon || s_activeIconFile != targetFile ||
                        s_activeIconNumber != targetNum || s_activeIconCx != cx || s_activeIconCy != cy);
    if (iconChanged) {
        HICON hNewIcon = LoadIconResource(targetFile, targetNum, cx, cy);
        if (hNewIcon) {
            hOldIconToDestroy = s_hCurrentIcon;
            s_hCurrentIcon = hNewIcon;
            s_nid.hIcon = s_hCurrentIcon;
            s_activeIconFile = targetFile;
            s_activeIconNumber = targetNum;
            s_activeIconCx = cx;
            s_activeIconCy = cy;
        } else {
            iconChanged = false;
        }
    }

    std::wstring tip = ThemeManager::GetTooltipText();
    bool tipChanged = (s_activeTip != tip);
    if (tipChanged) {
        wcsncpy_s(s_nid.szTip, ARRAYSIZE(s_nid.szTip), tip.c_str(), _TRUNCATE);
        s_activeTip = tip;
    }

    if (s_isInstalled && (iconChanged || tipChanged)) {
        s_nid.uFlags = (iconChanged ? NIF_ICON : 0) | (tipChanged ? (NIF_TIP | NIF_SHOWTIP) : 0);
        Shell_NotifyIconW(NIM_MODIFY, &s_nid);
    }

    if (hOldIconToDestroy) {
        DestroyIcon(hOldIconToDestroy);
    }
}

void ShowContextMenu() {
    try {
        InitTrayMenu();
        if (!s_hTrayMenuWnd || !s_trayMenuFlyout || !s_trayMenuRoot) return;

        // 1. If menu is already open, right-clicking toggles it closed cleanly
        if (s_isMenuOpen.load() || s_trayMenuFlyout.IsOpen()) {
            try {
                s_trayMenuFlyout.Hide();
            } catch (...) {}
            s_isMenuOpen = false;
            return;
        }

        // 2. Debounce: if the menu closed very recently, avoid re-opening during exit animation
        ULONGLONG now = GetTickCount64();
        if (s_lastMenuCloseTick.load() > 0 && (now - s_lastMenuCloseTick.load() < 250)) {
            return;
        }

        // Update localized texts and active mode state for menu items
        int curState = ThemeManager::GetState();
        if (s_toggleItem) {
            std::wstring toggleLabel = g_Loc.Get(L"Tray_Toggle", L"Toggle Mode");
            if (curState == -1) {
                toggleLabel += L" (" + g_Loc.Get(L"Tray_Mixed", L"Mixed") + L")";
            }
            s_toggleItem.Text(toggleLabel);
        }
        if (s_modeSubMenu) s_modeSubMenu.Text(g_Loc.Get(L"Tray_Mode", L"Mode"));
        if (s_darkModeItem) {
            s_darkModeItem.Text(g_Loc.Get(L"OSD_DarkMode", L"Dark Mode"));
            s_darkModeItem.IsChecked(curState == 0);
        }
        if (s_lightModeItem) {
            s_lightModeItem.Text(g_Loc.Get(L"OSD_LightMode", L"Light Mode"));
            s_lightModeItem.IsChecked(curState == 1);
        }
        if (s_targetSubMenu) s_targetSubMenu.Text(g_Loc.Get(L"Tray_Target", L"Target"));
        if (s_targetBothItem) {
            s_targetBothItem.Text(g_Loc.Get(L"OSD_TargetBoth", L"Apps & Windows"));
            s_targetBothItem.IsChecked(g_Settings.target == L"Both");
        }
        if (s_targetAppsItem) {
            s_targetAppsItem.Text(g_Loc.Get(L"OSD_TargetApps", L"Apps Only"));
            s_targetAppsItem.IsChecked(g_Settings.target == L"Apps");
        }
        if (s_targetSystemItem) {
            s_targetSystemItem.Text(g_Loc.Get(L"OSD_TargetSystem", L"Windows Only"));
            s_targetSystemItem.IsChecked(g_Settings.target == L"System");
        }
        if (s_settingsItem) s_settingsItem.Text(g_Loc.Get(L"Tray_Settings", L"Settings..."));
        if (s_exitItem) s_exitItem.Text(g_Loc.Get(L"Tray_Exit", L"Exit"));

        RECT rcIcon = { 0 };
        NOTIFYICONIDENTIFIER nii = { sizeof(NOTIFYICONIDENTIFIER) };
        nii.hWnd = s_hOwnerWnd;
        nii.uID = 1;
        HRESULT hr = Shell_NotifyIconGetRect(&nii, &rcIcon);

        int iconX = 0, iconY = 0, iconW = 32, iconH = 32;
        if (SUCCEEDED(hr) && (rcIcon.right > rcIcon.left) && (rcIcon.bottom > rcIcon.top)) {
            iconX = rcIcon.left;
            iconY = rcIcon.top;
            iconW = rcIcon.right - rcIcon.left;
            iconH = rcIcon.bottom - rcIcon.top;
        } else {
            POINT pt = {};
            if (!GetCursorPos(&pt)) {
                return;
            }
            iconX = pt.x - 16;
            iconY = pt.y - 16;
            iconW = 32;
            iconH = 32;
        }

        int iconCenterX = iconX + iconW / 2;

        s_trayMenuRoot.Width(1);
        s_trayMenuRoot.Height(1);

        bool isDark = ThemeHelper::IsTrayMenuInDarkMode(g_Settings.trayMenuTheme);
        auto theme = isDark ? winrt::Microsoft::UI::Xaml::ElementTheme::Dark : winrt::Microsoft::UI::Xaml::ElementTheme::Light;
        s_trayMenuRoot.RequestedTheme(theme);
        auto applyThemeRecursive = [&](auto&& self, winrt::Windows::Foundation::Collections::IVector<winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutItemBase> const& items) -> void {
            for (auto item : items) {
                if (auto fe = item.try_as<winrt::Microsoft::UI::Xaml::FrameworkElement>()) {
                    fe.RequestedTheme(theme);
                }
                if (auto sub = item.try_as<winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutSubItem>()) {
                    self(self, sub.Items());
                }
            }
        };
        applyThemeRecursive(applyThemeRecursive, s_trayMenuFlyout.Items());

        if (g_Settings.transparencyEnabled) {
            s_trayMenuFlyout.MenuFlyoutPresenterStyle(nullptr);
        } else {
            winrt::Microsoft::UI::Xaml::Style presenterStyle(winrt::xaml_typename<winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutPresenter>());
            winrt::Windows::UI::Color solidBg = isDark
                ? winrt::Microsoft::UI::ColorHelper::FromArgb(255, 44, 44, 44)
                : winrt::Microsoft::UI::ColorHelper::FromArgb(255, 243, 243, 243);
            presenterStyle.Setters().Append(winrt::Microsoft::UI::Xaml::Setter(
                winrt::Microsoft::UI::Xaml::Controls::Control::BackgroundProperty(),
                winrt::Microsoft::UI::Xaml::Media::SolidColorBrush(solidBg)
            ));
            s_trayMenuFlyout.MenuFlyoutPresenterStyle(presenterStyle);
        }

        POINT iconCenterPt = { iconCenterX, iconY + iconH / 2 };
        bool openBelow = (iconY < 100);
        if (HMONITOR hMon = MonitorFromPoint(iconCenterPt, MONITOR_DEFAULTTONEAREST)) {
            MONITORINFO mi = { sizeof(mi) };
            if (GetMonitorInfoW(hMon, &mi)) {
                int monMidY = (mi.rcWork.top + mi.rcWork.bottom) / 2;
                openBelow = (iconCenterPt.y < monMidY);
            }
        }
        int anchorY = openBelow ? (iconY + iconH + 1) : (iconY - 1);
        SetWindowPos(s_hTrayMenuWnd, HWND_TOPMOST, iconCenterX, anchorY, 1, 1, SWP_SHOWWINDOW | SWP_NOACTIVATE);
        ShowWindow(s_hTrayMenuWnd, SW_SHOWNOACTIVATE);
        SetForegroundWindow(s_hTrayMenuWnd);

        winrt::Microsoft::UI::Xaml::Controls::Primitives::FlyoutShowOptions options;
        if (openBelow) {
            options.Placement(winrt::Microsoft::UI::Xaml::Controls::Primitives::FlyoutPlacementMode::Bottom);
        } else {
            options.Placement(winrt::Microsoft::UI::Xaml::Controls::Primitives::FlyoutPlacementMode::Top);
        }
        options.ShowMode(winrt::Microsoft::UI::Xaml::Controls::Primitives::FlyoutShowMode::Standard);
        s_trayMenuFlyout.ShowAt(s_trayMenuRoot, options);
        s_isMenuOpen = true;
    } catch (...) {
        s_isMenuOpen = false;
        if (s_hTrayMenuWnd) {
            ShowWindow(s_hTrayMenuWnd, SW_HIDE);
        }
    }
}

void CloseTrayMenu() {
    try {
        s_isMenuOpen = false;
        if (s_trayMenuFlyout) {
            s_trayMenuFlyout.Hide();
            s_trayMenuFlyout = nullptr;
        }
        s_toggleItem = nullptr;
        s_modeSubMenu = nullptr;
        s_darkModeItem = nullptr;
        s_lightModeItem = nullptr;
        s_targetSubMenu = nullptr;
        s_targetBothItem = nullptr;
        s_targetAppsItem = nullptr;
        s_targetSystemItem = nullptr;
        s_settingsItem = nullptr;
        s_aboutItem = nullptr;
        s_exitItem = nullptr;
        if (s_trayMenuRoot) {
            s_trayMenuRoot = nullptr;
        }
        if (s_trayMenuWindow) {
            s_trayMenuWindow.Close();
            s_trayMenuWindow = nullptr;
        }
        s_hTrayMenuWnd = NULL;
    } catch (...) {}
}

void ShowBalloonNotification(const std::wstring& title, const std::wstring& message) {
    if (!s_isInstalled || !s_hOwnerWnd) return;

    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = s_hOwnerWnd;
    nid.uID = 1;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_NONE;
    StringCchCopyW(nid.szInfoTitle, ARRAYSIZE(nid.szInfoTitle), title.c_str());
    StringCchCopyW(nid.szInfo, ARRAYSIZE(nid.szInfo), message.c_str());
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void HandleTrayMessage(WPARAM, LPARAM lParam) {
    UINT msg = LOWORD(lParam);

    switch (msg) {
        case NIN_BALLOONUSERCLICK:
            ShowSettingsAboutPage();
            break;

        case NIN_SELECT:
        case NIN_KEYSELECT:
        {
            ULONGLONG now = GetTickCount64();
            if (s_lastTrayLeftClick > 0 && (now - s_lastTrayLeftClick) < 50) break;
            s_lastTrayLeftClick = now;
            ThemeManager::Toggle();
            break;
        }

        case WM_RBUTTONUP:
        case WM_CONTEXTMENU:
        {
            ULONGLONG now = GetTickCount64();
            if (now - s_lastTrayRightClick < 250) break;
            s_lastTrayRightClick = now;
            ShowContextMenu();
            break;
        }
    }
}

} // namespace TrayIcon
