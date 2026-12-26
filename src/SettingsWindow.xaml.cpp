#include "pch.h"
#include "SettingsWindow.xaml.h"
#if __has_include("SettingsWindow.g.cpp")
#include "SettingsWindow.g.cpp"
#endif
#if __has_include("SettingsWindow.xaml.g.hpp")
#include "SettingsWindow.xaml.g.hpp"
#endif
#if __has_include("SettingsWindow.xaml.g.cpp")
#include "SettingsWindow.xaml.g.cpp"
#endif

#include "Settings.h"
#include "HotkeyManager.h"
#include "ThemeManager.h"
#include "TrayIcon.h"
#include "DpiHelper.h"
#include "ThemeHelper.h"
#include "LocalizationManager.h"
#include "ScheduleManager.h"
#include "OverlayWindow.h"
#include "App.xaml.h"
#include "resource.h"
#include "version.h"

#include <microsoft.ui.xaml.window.h>
#include <winrt/Microsoft.UI.Composition.SystemBackdrops.h>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Input.h>
#include <winrt/Microsoft.UI.Interop.h>
#include <winrt/Microsoft.UI.Text.h>
#include <winrt/Microsoft.UI.Xaml.Automation.Peers.h>
#include <winrt/Microsoft.UI.Xaml.Documents.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Xaml.Media.Imaging.h>
#include <winrt/Microsoft.Windows.Storage.Pickers.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Text.h>
#include <robuffer.h>
#include <dwmapi.h>
#include <commctrl.h>
#include <filesystem>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "dwmapi.lib")

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;

static HHOOK s_hKeyboardHook = NULL;
static std::atomic<uint64_t> s_locationDetectGen{ 0 };
static winrt::ThemeSwitcherApp::implementation::SettingsWindow* s_currentCaptureInstance = nullptr;
static UINT s_captureMods = 0;
static UINT s_captureModMask = 0; // Individual L/R modifier bits for accurate release tracking
static winrt::ThemeSwitcherApp::SettingsWindow s_settingsWindow{ nullptr };

namespace
{
    struct IconPresetEntry
    {
        const wchar_t* file;
        int iconNumber;
        const wchar_t* locKey;
        const wchar_t* defaultLabel;
    };

    static constexpr IconPresetEntry kLightPresets[] = {
        { L"sun.ico",       1,  L"Icon_Sun",       L"Sun" },
        { L"sun-white.ico", 1,  L"Icon_SunWhite",  L"Sun (White)" },
        { L"sun-dark.ico",  1,  L"Icon_SunDark",   L"Sun (Dark)" },
        { L"sun-black.ico", 1,  L"Icon_SunBlack",  L"Sun (Black)" },
        { L"sun-red.ico",   1,  L"Icon_SunRed",    L"Sun (Red)" },
        { L"sun-orange.ico",1,  L"Icon_SunOrange", L"Sun (Orange)" },
        { L"sun-green.ico", 1,  L"Icon_SunGreen",  L"Sun (Green)" },
        { L"sun-teal.ico",  1,  L"Icon_SunTeal",   L"Sun (Teal)" },
        { L"sun-blue.ico",  1,  L"Icon_SunBlue",   L"Sun (Blue)" },
        { L"sun-purple.ico",1,  L"Icon_SunPurple", L"Sun (Purple)" },
        { L"sun-pink.ico",  1,  L"Icon_SunPink",   L"Sun (Pink)" },
        { L"sun-gray.ico",  1,  L"Icon_SunGray",   L"Sun (Gray)" },
        { L"SHELL32.dll",   44, L"Icon_Star",      L"Star" },
        { L"SHELL32.dll",   16, L"Icon_Monitor",   L"Monitor" },
    };

    static constexpr IconPresetEntry kDarkPresets[] = {
        { L"moon.ico",        1,  L"Icon_Moon",        L"Moon" },
        { L"moon-white.ico",  1,  L"Icon_MoonWhite",   L"Moon (White)" },
        { L"moon-dark.ico",   1,  L"Icon_MoonDark",    L"Moon (Dark)" },
        { L"moon-yellow.ico", 1,  L"Icon_MoonYellow",  L"Moon (Yellow)" },
        { L"moon-red.ico",    1,  L"Icon_MoonRed",     L"Moon (Red)" },
        { L"moon-orange.ico", 1,  L"Icon_MoonOrange",  L"Moon (Orange)" },
        { L"moon-green.ico",  1,  L"Icon_MoonGreen",   L"Moon (Green)" },
        { L"moon-teal.ico",   1,  L"Icon_MoonTeal",    L"Moon (Teal)" },
        { L"moon-purple.ico", 1,  L"Icon_MoonPurple",  L"Moon (Purple)" },
        { L"moon-pink.ico",   1,  L"Icon_MoonPink",    L"Moon (Pink)" },
        { L"moon-gray.ico",   1,  L"Icon_MoonGray",    L"Moon (Gray)" },
        { L"SHELL32.dll",     26, L"Icon_MonitorDark", L"Monitor (Dark)" },
    };

    static std::wstring NormalizePresetFileName(const std::wstring& path)
    {
        std::wstring pLower = path;
        std::transform(pLower.begin(), pLower.end(), pLower.begin(), ::towlower);
        size_t slash = pLower.find_last_of(L"\\/");
        std::wstring fname = (slash != std::wstring::npos) ? pLower.substr(slash + 1) : pLower;
        if (fname == L"sun-icon-white.ico") return L"sun-white.ico";
        if (fname == L"sun-icon-black.ico") return L"sun-dark.ico";
        if (fname == L"moon-icon-white.ico") return L"moon-white.ico";
        if (fname == L"moon-icon-black.ico" || fname == L"moon-black.ico") return L"moon-dark.ico";
        return fname;
    }

    template <size_t N>
    static void PopulatePresetComboBox(ComboBox const& cb, const IconPresetEntry (&presets)[N])
    {
        if (!cb) return;
        cb.Items().Clear();
        for (const auto& p : presets)
        {
            cb.Items().Append(winrt::box_value(g_Loc.Get(p.locKey, p.defaultLabel)));
        }
        cb.Items().Append(winrt::box_value(g_Loc.Get(L"Icon_CustomFile", L"Custom File...")));
    }

    template <size_t N>
    static int FindPresetIndex(const std::wstring& path, int iconNum, const IconPresetEntry (&presets)[N])
    {
        std::wstring fname = NormalizePresetFileName(path);
        for (size_t i = 0; i < N; ++i)
        {
            std::wstring pLower = presets[i].file;
            std::transform(pLower.begin(), pLower.end(), pLower.begin(), ::towlower);
            if (fname == pLower)
            {
                if (pLower == L"shell32.dll" && presets[i].iconNumber != iconNum) continue;
                return static_cast<int>(i);
            }
        }
        return static_cast<int>(N); // "Custom File..."
    }
}

struct CityPreset {
    std::wstring name;
    double lat;
    double lon;
};

static const std::vector<CityPreset> s_cityPresets = {
    { L"Amsterdam (Netherlands)", 52.3676, 4.9041 },
    { L"Athens (Greece)", 37.9838, 23.7275 },
    { L"Auckland (New Zealand)", -36.8485, 174.7633 },
    { L"Berlin (Germany)", 52.5200, 13.4050 },
    { L"Budapest (Hungary)", 47.4979, 19.0402 },
    { L"Chicago (USA)", 41.8781, -87.6298 },
    { L"Dubai (UAE)", 25.2048, 55.2708 },
    { L"Dublin (Ireland)", 53.3498, -6.2603 },
    { L"Helsinki (Finland)", 60.1699, 24.9384 },
    { L"Hong Kong", 22.3193, 114.1694 },
    { L"London (UK)", 51.5074, -0.1278 },
    { L"Los Angeles (USA)", 34.0522, -118.2437 },
    { L"Madrid (Spain)", 40.4168, -3.7038 },
    { L"Melbourne (Australia)", -37.8136, 144.9631 },
    { L"New York (USA)", 40.7128, -74.0060 },
    { L"Oslo (Norway)", 59.9139, 10.7522 },
    { L"Paris (France)", 48.8566, 2.3522 },
    { L"Prague (Czech Republic)", 50.0755, 14.4378 },
    { L"Rome (Italy)", 41.9028, 12.4964 },
    { L"San Francisco (USA)", 37.7749, -122.4194 },
    { L"São Paulo (Brazil)", -23.5505, -46.6333 },
    { L"Seoul (South Korea)", 37.5665, 126.9780 },
    { L"Singapore", 1.3521, 103.8198 },
    { L"Stockholm (Sweden)", 59.3293, 18.0686 },
    { L"Sydney (Australia)", -33.8688, 151.2093 },
    { L"Tokyo (Japan)", 35.6762, 139.6503 },
    { L"Toronto (Canada)", 43.6532, -79.3832 },
    { L"Vienna (Austria)", 48.2082, 16.3738 },
    { L"Warsaw (Poland)", 52.2297, 21.0122 },
    { L"Zurich (Switzerland)", 47.3769, 8.5417 }
};

static winrt::Microsoft::UI::Xaml::Media::Imaging::WriteableBitmap HIconToWriteableBitmap(HICON hIcon, int width, int height)
{
    if (!hIcon) return nullptr;

    HDC hdcScreen = GetDC(NULL);
    HDC hdcMem = CreateCompatibleDC(hdcScreen);

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height; // Top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* pBits = nullptr;
    HBITMAP hbm = CreateDIBSection(hdcMem, &bmi, DIB_RGB_COLORS, &pBits, NULL, 0);
    if (!hbm || !pBits)
    {
        if (hbm) DeleteObject(hbm);
        DeleteDC(hdcMem);
        ReleaseDC(NULL, hdcScreen);
        return nullptr;
    }

    HBITMAP hOldBm = (HBITMAP)SelectObject(hdcMem, hbm);
    memset(pBits, 0, width * height * 4);

    DrawIconEx(hdcMem, 0, 0, hIcon, width, height, 0, NULL, DI_NORMAL);

    uint32_t* pPixels = reinterpret_cast<uint32_t*>(pBits);
    int totalPixels = width * height;
    bool hasAlpha = false;
    for (int i = 0; i < totalPixels; ++i)
    {
        if ((pPixels[i] & 0xFF000000) != 0)
        {
            hasAlpha = true;
            break;
        }
    }

    if (!hasAlpha)
    {
        for (int i = 0; i < totalPixels; ++i)
        {
            if ((pPixels[i] & 0x00FFFFFF) != 0)
            {
                pPixels[i] |= 0xFF000000;
            }
        }
    }

    winrt::Microsoft::UI::Xaml::Media::Imaging::WriteableBitmap wb(width, height);
    auto buffer = wb.PixelBuffer();
    auto byteAccess = buffer.as<::Windows::Storage::Streams::IBufferByteAccess>();
    byte* destPixels = nullptr;
    if (SUCCEEDED(byteAccess->Buffer(&destPixels)) && destPixels)
    {
        memcpy(destPixels, pBits, width * height * 4);
    }

    SelectObject(hdcMem, hOldBm);
    DeleteObject(hbm);
    DeleteDC(hdcMem);
    ReleaseDC(NULL, hdcScreen);

    wb.Invalidate();
    return wb;
}

namespace winrt::ThemeSwitcherApp::implementation
{
    SettingsWindow::SettingsWindow()
    {
        InitializeComponent();
        bool isDark = ThemeHelper::IsAppInDarkMode(g_Settings.appTheme);
        RootGrid().RequestedTheme(isDark ? ElementTheme::Dark : ElementTheme::Light);
        SetupWindow();
        SetupBackdrop();
        UpdateLocalizedStrings();
        InitializeControls();
        PopulateLanguageList();
        LoadSettingsToUI();
        ApplyTheme();
    }

    SettingsWindow::~SettingsWindow()
    {
        StopCapture(false);
        if (m_saveDebounceTimer)
        {
            try
            {
                m_saveDebounceTimer.Stop();
                if (m_saveDebounceToken.value != 0) m_saveDebounceTimer.Tick(m_saveDebounceToken);
            }
            catch (...) {}
            m_saveDebounceToken = {};
            m_saveDebounceTimer = nullptr;
        }
        if (m_hwnd)
        {
            RemoveWindowSubclass(m_hwnd, SubclassProc, 1);
        }
        if (m_hIconBig)
        {
            DestroyIcon(m_hIconBig);
            m_hIconBig = nullptr;
        }
    }

    void SettingsWindow::SetupWindow()
    {
        auto windowNative = this->try_as<::IWindowNative>();
        if (windowNative)
        {
            windowNative->get_WindowHandle(&m_hwnd);
        }

        if (m_hwnd)
        {
            bool isDark = ThemeHelper::IsAppInDarkMode(g_Settings.appTheme);
            BOOL darkMode = isDark ? TRUE : FALSE;
            DwmSetWindowAttribute(m_hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));

            COLORREF captionColor = isDark ? RGB(32, 32, 32) : RGB(243, 243, 243);
            DwmSetWindowAttribute(m_hwnd, DWMWA_CAPTION_COLOR, &captionColor, sizeof(captionColor));

            BOOL forceDisableTransitions = FALSE;
            DwmSetWindowAttribute(m_hwnd, DWMWA_TRANSITIONS_FORCEDISABLED, &forceDisableTransitions, sizeof(forceDisableTransitions));

            SetWindowSubclass(m_hwnd, SubclassProc, 1, reinterpret_cast<DWORD_PTR>(this));

            auto windowId = Microsoft::UI::GetWindowIdFromWindow(m_hwnd);
            m_appWindow = Microsoft::UI::Windowing::AppWindow::GetFromWindowId(windowId);

            if (m_appWindow)
            {
                m_appWindow.Title(L"ClickDarkMode");
                SetWindowTextW(m_hwnd, L"ClickDarkMode");

                wchar_t exePath[MAX_PATH] = {};
                GetModuleFileNameW(NULL, exePath, MAX_PATH);
                wchar_t* lastSlash = wcsrchr(exePath, L'\\');
                std::wstring exeDir = lastSlash ? std::wstring(exePath, lastSlash + 1) : L"";

                std::wstring iconPath = exeDir + L"resources\\program.ico";

                bool iconSet = false;
                if (GetFileAttributesW(iconPath.c_str()) != INVALID_FILE_ATTRIBUTES)
                {
                    try
                    {
                        m_appWindow.SetIcon(iconPath);
                        iconSet = true;
                    }
                    catch (...)
                    {
                    }
                }

                if (!iconSet)
                {
                    HINSTANCE hInst = GetModuleHandleW(NULL);
                    UINT winDpi = GetCurrentDpi();
                    int cxIcon = GetSystemMetricsForDpi(SM_CXICON, winDpi);
                    int cyIcon = GetSystemMetricsForDpi(SM_CYICON, winDpi);
                    m_hIconBig = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, cxIcon, cyIcon, LR_DEFAULTCOLOR);
                    if (m_hIconBig)
                    {
                        try
                        {
                            m_appWindow.SetIcon(winrt::Microsoft::UI::GetIconIdFromIcon(m_hIconBig));
                        }
                        catch (...)
                        {
                        }
                    }
                }

                UINT dpi = GetCurrentDpi();

                auto displayArea = Microsoft::UI::Windowing::DisplayArea::GetFromWindowId(
                    windowId, Microsoft::UI::Windowing::DisplayAreaFallback::Nearest);
                auto workArea = displayArea.WorkArea();
                int screenW = workArea.Width;
                int screenH = workArea.Height;
                int minW = MulDiv(640, dpi, 96);
                int minH = MulDiv(500, dpi, 96);

                bool restoredPlacement = false;
                if (g_Settings.settingsWindowHasPlacement &&
                    g_Settings.settingsWindowWidth > 0 &&
                    g_Settings.settingsWindowHeight > 0)
                {
                    winrt::Windows::Graphics::RectInt32 savedRc = {
                        g_Settings.settingsWindowX,
                        g_Settings.settingsWindowY,
                        g_Settings.settingsWindowWidth,
                        g_Settings.settingsWindowHeight
                    };
                    auto savedArea = Microsoft::UI::Windowing::DisplayArea::GetFromRect(
                        savedRc, Microsoft::UI::Windowing::DisplayAreaFallback::Nearest);
                    UINT savedDpi = DpiHelper::GetDpiForDisplayArea(savedArea);
                    if (savedDpi == 0) savedDpi = dpi;
                    int savedMinW = MulDiv(640, savedDpi, 96);
                    int savedMinH = MulDiv(500, savedDpi, 96);

                    if (g_Settings.settingsWindowWidth >= savedMinW &&
                        g_Settings.settingsWindowHeight >= savedMinH)
                    {
                        auto savedWork = savedArea.WorkArea();
                        int monW = savedWork.Width;
                        int monH = savedWork.Height;

                        int width = (std::clamp)(g_Settings.settingsWindowWidth, savedMinW, (std::max)(savedMinW, monW));
                        int height = (std::clamp)(g_Settings.settingsWindowHeight, savedMinH, (std::max)(savedMinH, monH));
                        int x = (std::clamp)(g_Settings.settingsWindowX, savedWork.X, (std::max)(savedWork.X, savedWork.X + savedWork.Width - width));
                        int y = (std::clamp)(g_Settings.settingsWindowY, savedWork.Y, (std::max)(savedWork.Y, savedWork.Y + savedWork.Height - height));

                        m_appWindow.MoveAndResize({ x, y, width, height });
                        restoredPlacement = true;
                    }
                }

                if (!restoredPlacement)
                {
                    int width = DpiHelper::Scale(1200, dpi);
                    int height = DpiHelper::Scale(750, dpi);
                    if (width > screenW - DpiHelper::Scale(50, dpi))
                    {
                        width = screenW - DpiHelper::Scale(50, dpi);
                    }
                    if (height > screenH - DpiHelper::Scale(50, dpi))
                    {
                        height = screenH - DpiHelper::Scale(50, dpi);
                    }
                    width = (std::max)(width, minW);
                    height = (std::max)(height, minH);

                    int x = workArea.X + (screenW - width) / 2;
                    int y = workArea.Y + (screenH - height) / 2;

                    m_appWindow.MoveAndResize({ x, y, width, height });
                }

                if (g_Settings.settingsWindowMaximized)
                {
                    if (auto presenter = m_appWindow.Presenter().try_as<Microsoft::UI::Windowing::OverlappedPresenter>())
                    {
                        presenter.Maximize();
                    }
                }

                // Workaround for WinUI issue #9934:
                // https://github.com/microsoft/microsoft-ui-xaml/issues/9934
                if (auto presenter = m_appWindow.Presenter().try_as<Microsoft::UI::Windowing::OverlappedPresenter>())
                {
                    m_windowPresenter = presenter;
                    m_currentWindowState = m_windowPresenter.State();
                    AdjustNavigationViewMargin(true);
                }

                m_appWindow.Changed([this](Microsoft::UI::Windowing::AppWindow const& sender, Microsoft::UI::Windowing::AppWindowChangedEventArgs const& args)
                {
                    if (m_isClosing) return;
                    AdjustNavigationViewMargin();
                    if (!args.DidPositionChange() && !args.DidSizeChange()) return;
                    if (auto presenter = sender.Presenter().try_as<Microsoft::UI::Windowing::OverlappedPresenter>())
                    {
                        auto state = presenter.State();
                        if (state == Microsoft::UI::Windowing::OverlappedPresenterState::Restored)
                        {
                            auto pos = sender.Position();
                            auto sz = sender.Size();
                            if (sz.Width > 0 && sz.Height > 0)
                            {
                                g_Settings.settingsWindowHasPlacement = true;
                                g_Settings.settingsWindowX = pos.X;
                                g_Settings.settingsWindowY = pos.Y;
                                g_Settings.settingsWindowWidth = sz.Width;
                                g_Settings.settingsWindowHeight = sz.Height;
                                g_Settings.settingsWindowMaximized = false;
                                ScheduleSave();
                            }
                        }
                        else if (state == Microsoft::UI::Windowing::OverlappedPresenterState::Maximized)
                        {
                            g_Settings.settingsWindowMaximized = true;
                            ScheduleSave();
                        }
                    }
                });

                m_appWindow.Closing([this](auto&&, Microsoft::UI::Windowing::AppWindowClosingEventArgs const&)
                {
                    SetClosing(true);
                    StopCapture();
                    if (m_saveDebounceTimer) m_saveDebounceTimer.Stop();
                    if (m_pendingSave || g_Settings.settingsWindowHasPlacement || g_Settings.settingsWindowMaximized)
                    {
                        m_pendingSave = false;
                        g_Settings.Save();
                    }

                    bool isDark = ThemeHelper::IsAppInDarkMode(g_Settings.appTheme);
                    if (m_hwnd)
                    {
                        BOOL darkMode = isDark ? TRUE : FALSE;
                        DwmSetWindowAttribute(m_hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));

                        COLORREF captionColor = isDark ? RGB(32, 32, 32) : RGB(243, 243, 243);
                        DwmSetWindowAttribute(m_hwnd, DWMWA_CAPTION_COLOR, &captionColor, sizeof(captionColor));
                    }

                    winrt::Windows::UI::Color solidBg = isDark
                        ? winrt::Microsoft::UI::ColorHelper::FromArgb(255, 32, 32, 32)
                        : winrt::Microsoft::UI::ColorHelper::FromArgb(255, 243, 243, 243);
                    RootGrid().Background(winrt::Microsoft::UI::Xaml::Media::SolidColorBrush(solidBg));
                    try { SystemBackdrop(nullptr); } catch (...) {}

                    s_settingsWindow = nullptr;
                });
            }
        }

        this->Closed([this](auto&&, auto&&)
        {
            if (m_saveDebounceTimer) m_saveDebounceTimer.Stop();
            FlushPendingSave();
            StopCapture();
            try { SystemBackdrop(nullptr); } catch (...) {}
            s_settingsWindow = nullptr;
        });

        ExtendsContentIntoTitleBar(true);
        SetTitleBar(AppTitleBar());

        if (m_appWindow && m_appWindow.TitleBar())
        {
            try
            {
                m_appWindow.TitleBar().PreferredHeightOption(Microsoft::UI::Windowing::TitleBarHeightOption::Tall);
            }
            catch (...)
            {
            }
        }

        RootGrid().ActualThemeChanged([this](auto&&, auto&&)
        {
            UpdateTitleBarButtons(RootGrid().ActualTheme() == ElementTheme::Dark);
        });
        RootGrid().Loaded([this](auto&&, auto&&)
        {
            UpdateTitleBarButtons(RootGrid().ActualTheme() == ElementTheme::Dark);
        });
        RootGrid().PointerPressed([this](auto&&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e)
        {
            auto props = e.GetCurrentPoint(nullptr).Properties();
            if (props.IsXButton1Pressed())
            {
                if (m_isShowingSearchResults)
                {
                    ExitSearchResults();
                    e.Handled(true);
                }
            }
        });

        NavView().DisplayModeChanged([this](winrt::Microsoft::UI::Xaml::Controls::NavigationView const& sender, auto&&)
        {
            AppTitleBar().IsPaneToggleButtonVisible(
                sender.PaneDisplayMode() != winrt::Microsoft::UI::Xaml::Controls::NavigationViewPaneDisplayMode::Top);
        });
        NavView().RegisterPropertyChangedCallback(
            winrt::Microsoft::UI::Xaml::Controls::NavigationView::IsPaneOpenProperty(),
            [](winrt::Microsoft::UI::Xaml::DependencyObject const& sender, winrt::Microsoft::UI::Xaml::DependencyProperty const&)
            {
                auto navView = sender.try_as<winrt::Microsoft::UI::Xaml::Controls::NavigationView>();
                if (!navView) return;

                auto peer = winrt::Microsoft::UI::Xaml::Automation::Peers::FrameworkElementAutomationPeer::FromElement(navView);
                if (!peer)
                {
                    peer = winrt::Microsoft::UI::Xaml::Automation::Peers::FrameworkElementAutomationPeer::CreatePeerForElement(navView);
                }
                if (!peer) return;

                auto announcement = navView.IsPaneOpen()
                    ? g_Loc.Get(L"Nav_PaneOpened", L"Navigation Pane Opened")
                    : g_Loc.Get(L"Nav_PaneClosed", L"Navigation Pane Closed");
                peer.RaiseNotificationEvent(
                    winrt::Microsoft::UI::Xaml::Automation::Peers::AutomationNotificationKind::ActionCompleted,
                    winrt::Microsoft::UI::Xaml::Automation::Peers::AutomationNotificationProcessing::ImportantMostRecent,
                    announcement,
                    L"NavigationViewPaneIsOpenChangeNotificationId");
            });

        AppTitleBar().PaneToggleRequested([this](auto&&, auto&&)
        {
            NavView().IsPaneOpen(!NavView().IsPaneOpen());
        });

        AppTitleBar().BackRequested([this](auto&&, auto&&)
        {
            if (m_isShowingSearchResults)
            {
                ExitSearchResults();
            }
        });

        SettingsSearchCtrlFAccelerator().Invoked([this](auto&&, winrt::Microsoft::UI::Xaml::Input::KeyboardAcceleratorInvokedEventArgs const& args)
        {
            SettingsSearchBox().Focus(winrt::Microsoft::UI::Xaml::FocusState::Programmatic);
            args.Handled(true);
        });
    }

    // Adjusts the NavigationView margin based on the window state
    // to fix the gap between the caption buttons and the NavigationView.
    void SettingsWindow::AdjustNavigationViewMargin(bool force)
    {
        if (!m_windowPresenter || !NavView()) return;
        auto state = m_windowPresenter.State();
        if (state == m_currentWindowState && !force) return;

        NavView().Margin(state == Microsoft::UI::Windowing::OverlappedPresenterState::Maximized
            ? winrt::Microsoft::UI::Xaml::Thickness{ 0, -1, 0, 0 }
            : winrt::Microsoft::UI::Xaml::Thickness{ 0, -2, 0, 0 });
        m_currentWindowState = state;
    }

    void SettingsWindow::SetBackButtonUsable(bool usable)
    {
        AppTitleBar().IsBackButtonEnabled(usable);
        AppTitleBar().IsBackButtonVisible(usable);
    }

    void SettingsWindow::ExitSearchResults()
    {
        if (!m_isShowingSearchResults) return;
        m_isShowingSearchResults = false;

        auto children = SubmenuContainer().Children();
        children.Clear();

        if (m_lastNavTag == L"Tray")
        {
            EnsureTrayTabLoaded();
            m_trayPanel.Visibility(Visibility::Visible);
            children.Append(m_trayPanel);
        }
        else if (m_lastNavTag == L"Shortcuts")
        {
            m_shortcutsPanel.Visibility(Visibility::Visible);
            children.Append(m_shortcutsPanel);
        }
        else if (m_lastNavTag == L"Schedule")
        {
            EnsureScheduleTabLoaded();
            m_schedulePanel.Visibility(Visibility::Visible);
            children.Append(m_schedulePanel);
            UpdateSunPreview();
        }
        else if (m_lastNavTag == L"Osd")
        {
            m_osdPanel.Visibility(Visibility::Visible);
            children.Append(m_osdPanel);
        }
        else if (m_lastNavTag == L"About")
        {
            EnsureAboutTabLoaded();
            m_aboutPanel.Visibility(Visibility::Visible);
            children.Append(m_aboutPanel);
        }
        else
        {
            m_generalPanel.Visibility(Visibility::Visible);
            children.Append(m_generalPanel);
        }

        SetBackButtonUsable(false);
        SettingsScrollViewer().ChangeView(nullptr, 0.0, nullptr, true);
    }

    UINT SettingsWindow::GetCurrentDpi()
    {
        try
        {
            if (auto root = RootGrid().XamlRoot())
            {
                double scale = root.RasterizationScale();
                if (scale > 0.0)
                {
                    return static_cast<UINT>(scale * 96.0 + 0.5);
                }
            }
        }
        catch (...) {}
        UINT dpi = m_hwnd ? GetDpiForWindow(m_hwnd) : 96;
        return (dpi == 0) ? 96 : dpi;
    }

    void SettingsWindow::ScheduleSave()
    {
        m_pendingSave = true;
        if (!m_saveDebounceTimer)
        {
            if (auto dq = this->DispatcherQueue())
            {
                m_saveDebounceTimer = dq.CreateTimer();
                m_saveDebounceTimer.IsRepeating(false);
                m_saveDebounceTimer.Interval(std::chrono::milliseconds(250));
                auto weak = get_weak();
                m_saveDebounceToken = m_saveDebounceTimer.Tick([weak](auto&&, auto&&)
                {
                    if (auto strong = weak.get(); strong && !strong->m_isClosing)
                    {
                        strong->FlushPendingSave();
                    }
                });
            }
        }
        if (m_saveDebounceTimer)
        {
            m_saveDebounceTimer.Stop();
            m_saveDebounceTimer.Interval(std::chrono::milliseconds(250));
            m_saveDebounceTimer.Start();
        }
        else
        {
            FlushPendingSave();
        }
    }

    void SettingsWindow::FlushPendingSave()
    {
        if (m_saveDebounceTimer)
        {
            m_saveDebounceTimer.Stop();
        }
        if (!m_pendingSave) return;
        m_pendingSave = false;
        g_Settings.Save();
    }

    void SettingsWindow::SetupBackdrop()
    {
        try
        {
            if (g_Settings.transparencyEnabled)
            {
                if (!SystemBackdrop())
                {
                    SystemBackdrop(winrt::Microsoft::UI::Xaml::Media::MicaBackdrop());
                }
            }
            else
            {
                if (SystemBackdrop())
                {
                    SystemBackdrop(nullptr);
                }
            }
        }
        catch (...)
        {
        }
    }

    void SettingsWindow::UpdateIconPreviews()
    {
        // Light icon preview
        HICON hLight = TrayIcon::LoadIconResource(g_Settings.iconFile, g_Settings.iconNumber, 32, 32);
        if (hLight)
        {
            auto wbLight = HIconToWriteableBitmap(hLight, 32, 32);
            if (wbLight) LightIconImage().Source(wbLight);
            DestroyIcon(hLight);
        }

        // Dark icon preview
        HICON hDark = TrayIcon::LoadIconResource(g_Settings.darkIconFile, g_Settings.darkIconNumber, 32, 32);
        if (hDark)
        {
            auto wbDark = HIconToWriteableBitmap(hDark, 32, 32);
            if (wbDark) DarkIconImage().Source(wbDark);
            DestroyIcon(hDark);
        }

        UpdatePresetComboBoxSelections();
    }

    void SettingsWindow::UpdatePresetComboBoxSelections()
    {
        bool prev = m_isUpdatingUI;
        m_isUpdatingUI = true;
        LightPresetComboBox().SelectedIndex(FindPresetIndex(g_Settings.iconFile, g_Settings.iconNumber, kLightPresets));
        DarkPresetComboBox().SelectedIndex(FindPresetIndex(g_Settings.darkIconFile, g_Settings.darkIconNumber, kDarkPresets));
        m_isUpdatingUI = prev;
    }

    void SettingsWindow::UpdateIconVisibility()
    {
        bool isCustom = (g_Settings.trayIconMode == 1);
        bool isDisabled = (g_Settings.trayIconMode == 2);

        DualIconsCard().Visibility(isDisabled ? Visibility::Collapsed : Visibility::Visible);

        auto customVis = isCustom ? Visibility::Visible : Visibility::Collapsed;
        LightIconSectionTitle().Visibility(customVis);
        LightIconCard().Visibility(customVis);
        LightIconTitleText().Text(g_Settings.dualIcons
            ? g_Loc.Get(L"Icon_LightModeIcon", L"Light Mode Icon")
            : g_Loc.Get(L"Icon_CustomIcon", L"Custom Icon"));

        auto darkVis = (isCustom && g_Settings.dualIcons) ? Visibility::Visible : Visibility::Collapsed;
        DarkIconSectionTitle().Visibility(darkVis);
        DarkIconCard().Visibility(darkVis);
    }

    void SettingsWindow::UpdateHotkeyVisibility()
    {
        auto toggleVis = g_Settings.hotkeyEnabled ? Visibility::Visible : Visibility::Collapsed;
        auto forceVis = g_Settings.forceHotkeysEnabled ? Visibility::Visible : Visibility::Collapsed;
        auto anyVis = (g_Settings.hotkeyEnabled || g_Settings.forceHotkeysEnabled) ? Visibility::Visible : Visibility::Collapsed;
        HotkeyCombinationCard().Visibility(toggleVis);
        HotkeyOsdCard().Visibility(toggleVis);
        ForceHotkeysCard().Visibility(Visibility::Visible);
        DarkHotkeyCombinationCard().Visibility(forceVis);
        LightHotkeyCombinationCard().Visibility(forceVis);
        ForceHotkeyOsdCard().Visibility(forceVis);
        ResetHotkeysCard().Visibility(anyVis);

        if (HotkeyConflictInfoBar())
        {
            if (HotkeyManager::HasSelfConflict())
            {
                HotkeyConflictInfoBar().Title(g_Loc.Get(L"Hk_ConflictTitle", L"Shortcut conflict"));
                HotkeyConflictInfoBar().Message(g_Loc.Get(L"Hk_SelfConflictMsg", L"Two shortcuts are set to the same key combination. Please assign a unique combination to each shortcut."));
                HotkeyConflictInfoBar().Visibility(Visibility::Visible);
                HotkeyConflictInfoBar().IsOpen(true);
            }
            else if (HotkeyManager::HasConflict())
            {
                HotkeyConflictInfoBar().Title(g_Loc.Get(L"Hk_ConflictTitle", L"Shortcut conflict"));
                HotkeyConflictInfoBar().Message(g_Loc.Get(L"Hk_ConflictMsg", L"This shortcut is already in use by another application. Please choose a different key combination."));
                HotkeyConflictInfoBar().Visibility(Visibility::Visible);
                HotkeyConflictInfoBar().IsOpen(true);
            }
            else
            {
                HotkeyConflictInfoBar().IsOpen(false);
                HotkeyConflictInfoBar().Visibility(Visibility::Collapsed);
            }
        }
    }

    void SettingsWindow::EnsureTrayTabLoaded()
    {
        if (m_trayTabLoaded) return;
        m_trayTabLoaded = true;
        UpdateIconPreviews();
        UpdatePresetComboBoxSelections();
    }

    void SettingsWindow::EnsureScheduleTabLoaded()
    {
        if (m_scheduleTabLoaded) return;
        m_scheduleTabLoaded = true;
        PopulateLocationPresets();
        UpdateDetectedLocationText();
        UpdateSunPreview();
    }

    void SettingsWindow::EnsureAboutTabLoaded()
    {
        if (m_aboutTabLoaded)
        {
            UpdateManager::ReleaseInfo pending;
            if (UpdateManager::HasPendingBackgroundUpdate(pending))
            {
                ShowUpdateAvailableUI(pending);
            }
            return;
        }
        m_aboutTabLoaded = true;
        try
        {
            HICON hApp = (HICON)::LoadImageW(::GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR);
            if (!hApp)
            {
                hApp = (HICON)::LoadImageW(::GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
            }
            if (hApp)
            {
                auto wbApp = HIconToWriteableBitmap(hApp, 48, 48);
                if (wbApp)
                {
                    AboutAppIconImage().Source(wbApp);
                }
                DestroyIcon(hApp);
            }
        }
        catch (...) {}

        UpdateManager::ReleaseInfo pending;
        if (UpdateManager::HasPendingBackgroundUpdate(pending))
        {
            ShowUpdateAvailableUI(pending);
        }
    }

    void SettingsWindow::ShowAboutPage()
    {
        ShowWindow();
        EnsureAboutTabLoaded();
        if (m_isShowingSearchResults)
        {
            ExitSearchResults();
        }
        NavView().SelectedItem(NavItemAbout());
    }

    namespace
    {
        winrt::Microsoft::UI::Xaml::Media::Brush TryGetThemeBrush(const wchar_t* key)
        {
            const bool isDark = ThemeHelper::IsAppInDarkMode(g_Settings.appTheme);
            auto makeBrush = [](uint8_t a, uint8_t r, uint8_t g, uint8_t b)
            {
                return winrt::Microsoft::UI::Xaml::Media::SolidColorBrush(
                    winrt::Microsoft::UI::ColorHelper::FromArgb(a, r, g, b));
            };

            if (wcscmp(key, L"TextFillColorPrimaryBrush") == 0)
            {
                return isDark ? makeBrush(255, 255, 255, 255) : makeBrush(228, 0, 0, 0);
            }
            if (wcscmp(key, L"TextFillColorSecondaryBrush") == 0)
            {
                return isDark ? makeBrush(200, 255, 255, 255) : makeBrush(158, 0, 0, 0);
            }
            if (wcscmp(key, L"CardBackgroundFillColorDefaultBrush") == 0)
            {
                return isDark ? makeBrush(13, 255, 255, 255) : makeBrush(179, 255, 255, 255);
            }
            if (wcscmp(key, L"CardStrokeColorDefaultBrush") == 0)
            {
                return isDark ? makeBrush(26, 0, 0, 0) : makeBrush(15, 0, 0, 0);
            }
            if (wcscmp(key, L"DividerStrokeColorDefaultBrush") == 0)
            {
                return isDark ? makeBrush(21, 255, 255, 255) : makeBrush(15, 0, 0, 0);
            }

            try
            {
                auto res = winrt::Microsoft::UI::Xaml::Application::Current().Resources();
                auto obj = res.TryLookup(winrt::box_value(key));
                if (obj)
                {
                    if (auto brush = obj.try_as<winrt::Microsoft::UI::Xaml::Media::Brush>())
                    {
                        return brush;
                    }
                }
            }
            catch (...) {}
            return nullptr;
        }

        bool IsSafeWebUrl(const std::wstring& url)
        {
            return (url.rfind(L"https://", 0) == 0 || url.rfind(L"http://", 0) == 0);
        }

        void AppendPlainRun(
            winrt::Microsoft::UI::Xaml::Documents::InlineCollection const& inlines,
            const std::wstring& text,
            bool bold,
            bool italic,
            bool strikethrough)
        {
            if (text.empty()) return;
            winrt::Microsoft::UI::Xaml::Documents::Run run;
            run.Text(text);
            if (bold) run.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
            if (italic) run.FontStyle(winrt::Windows::UI::Text::FontStyle::Italic);
            if (strikethrough) run.TextDecorations(winrt::Windows::UI::Text::TextDecorations::Strikethrough);
            inlines.Append(run);
        }

        void AppendCodeRun(
            winrt::Microsoft::UI::Xaml::Documents::InlineCollection const& inlines,
            const std::wstring& code)
        {
            if (code.empty()) return;
            winrt::Microsoft::UI::Xaml::Documents::Run run;
            run.Text(code);
            run.FontFamily(winrt::Microsoft::UI::Xaml::Media::FontFamily(L"Consolas"));
            if (auto accent = TryGetThemeBrush(L"TextFillColorPrimaryBrush"))
            {
                run.Foreground(accent);
            }
            inlines.Append(run);
        }

        void AppendHyperlink(
            winrt::Microsoft::UI::Xaml::Documents::InlineCollection const& inlines,
            const std::wstring& label,
            const std::wstring& url,
            bool bold,
            bool italic)
        {
            if (!IsSafeWebUrl(url))
            {
                AppendPlainRun(inlines, label, bold, italic, false);
                return;
            }
            try
            {
                winrt::Microsoft::UI::Xaml::Documents::Hyperlink link;
                link.NavigateUri(winrt::Windows::Foundation::Uri(url));
                winrt::Microsoft::UI::Xaml::Documents::Run run;
                run.Text(label.empty() ? url : label);
                if (bold) run.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
                if (italic) run.FontStyle(winrt::Windows::UI::Text::FontStyle::Italic);
                link.Inlines().Append(run);
                inlines.Append(link);
            }
            catch (...)
            {
                AppendPlainRun(inlines, label.empty() ? url : label, bold, italic, false);
            }
        }

        void PopulateMarkdownInlines(
            winrt::Microsoft::UI::Xaml::Documents::InlineCollection const& inlines,
            const std::wstring& text,
            bool bold = false,
            bool italic = false,
            bool strikethrough = false)
        {
            std::wstring buffer;
            auto flush = [&]()
            {
                if (!buffer.empty())
                {
                    AppendPlainRun(inlines, buffer, bold, italic, strikethrough);
                    buffer.clear();
                }
            };

            size_t i = 0;
            const size_t n = text.size();
            while (i < n)
            {
                // Backslash escape
                if (text[i] == L'\\' && i + 1 < n)
                {
                    wchar_t next = text[i + 1];
                    if (next == L'*' || next == L'_' || next == L'`' || next == L'[' || next == L']' || next == L'\\' || next == L'~')
                    {
                        buffer.push_back(next);
                        i += 2;
                        continue;
                    }
                }

                // Inline code `...`
                if (text[i] == L'`')
                {
                    size_t end = text.find(L'`', i + 1);
                    if (end != std::wstring::npos && end > i + 1)
                    {
                        flush();
                        AppendCodeRun(inlines, text.substr(i + 1, end - (i + 1)));
                        i = end + 1;
                        continue;
                    }
                }

                // Markdown link [label](url)
                if (text[i] == L'[')
                {
                    size_t closeBracket = text.find(L']', i + 1);
                    if (closeBracket != std::wstring::npos && closeBracket + 1 < n && text[closeBracket + 1] == L'(')
                    {
                        size_t closeParen = text.find(L')', closeBracket + 2);
                        if (closeParen != std::wstring::npos)
                        {
                            std::wstring label = text.substr(i + 1, closeBracket - (i + 1));
                            std::wstring url = text.substr(closeBracket + 2, closeParen - (closeBracket + 2));
                            flush();
                            AppendHyperlink(inlines, label, url, bold, italic);
                            i = closeParen + 1;
                            continue;
                        }
                    }
                }

                // Bare URL https://... or http://...
                if ((text.compare(i, 8, L"https://") == 0) || (text.compare(i, 7, L"http://") == 0))
                {
                    size_t end = i;
                    while (end < n && !iswspace(text[end]) && text[end] != L'<' && text[end] != L'>')
                    {
                        end++;
                    }
                    while (end > i && (text[end - 1] == L'.' || text[end - 1] == L',' || text[end - 1] == L')' || text[end - 1] == L';'))
                    {
                        end--;
                    }
                    std::wstring url = text.substr(i, end - i);
                    flush();
                    AppendHyperlink(inlines, url, url, bold, italic);
                    i = end;
                    continue;
                }

                // Bold + Italic ***...***
                if (i + 2 < n && text[i] == L'*' && text[i + 1] == L'*' && text[i + 2] == L'*')
                {
                    size_t end = text.find(L"***", i + 3);
                    if (end != std::wstring::npos && end > i + 3)
                    {
                        flush();
                        PopulateMarkdownInlines(inlines, text.substr(i + 3, end - (i + 3)), true, true, strikethrough);
                        i = end + 3;
                        continue;
                    }
                }

                // Bold **...** or __...__
                if (i + 1 < n && ((text[i] == L'*' && text[i + 1] == L'*') || (text[i] == L'_' && text[i + 1] == L'_')))
                {
                    wchar_t delim[3] = { text[i], text[i + 1], L'\0' };
                    size_t end = text.find(delim, i + 2);
                    if (end != std::wstring::npos && end > i + 2)
                    {
                        flush();
                        PopulateMarkdownInlines(inlines, text.substr(i + 2, end - (i + 2)), true, italic, strikethrough);
                        i = end + 2;
                        continue;
                    }
                }

                // Strikethrough ~~...~~
                if (i + 1 < n && text[i] == L'~' && text[i + 1] == L'~')
                {
                    size_t end = text.find(L"~~", i + 2);
                    if (end != std::wstring::npos && end > i + 2)
                    {
                        flush();
                        PopulateMarkdownInlines(inlines, text.substr(i + 2, end - (i + 2)), bold, italic, true);
                        i = end + 2;
                        continue;
                    }
                }

                // Italic *...* or _..._ (avoid breaking identifiers like foo_bar_baz)
                if (text[i] == L'*' || text[i] == L'_')
                {
                    wchar_t ch = text[i];
                    bool prevIsWord = (i > 0 && iswalnum(text[i - 1]));
                    if (!(ch == L'_' && prevIsWord))
                    {
                        size_t end = text.find(ch, i + 1);
                        if (end != std::wstring::npos && end > i + 1 && !iswspace(text[i + 1]))
                        {
                            bool nextIsWord = (ch == L'_' && end + 1 < n && iswalnum(text[end + 1]));
                            if (!nextIsWord)
                            {
                                flush();
                                PopulateMarkdownInlines(inlines, text.substr(i + 1, end - (i + 1)), bold, true, strikethrough);
                                i = end + 1;
                                continue;
                            }
                        }
                    }
                }

                buffer.push_back(text[i]);
                i++;
            }
            flush();
        }

        winrt::Microsoft::UI::Xaml::Controls::RichTextBlock CreateMarkdownTextBlock(
            const std::wstring& text,
            double fontSize,
            bool forceSemiBold = false,
            const wchar_t* foregroundKey = L"TextFillColorSecondaryBrush")
        {
            winrt::Microsoft::UI::Xaml::Controls::RichTextBlock rtb;
            rtb.FontSize(fontSize);
            rtb.TextWrapping(winrt::Microsoft::UI::Xaml::TextWrapping::Wrap);
            rtb.IsTextSelectionEnabled(true);
            if (forceSemiBold)
            {
                rtb.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
            }
            if (auto brush = TryGetThemeBrush(foregroundKey))
            {
                rtb.Foreground(brush);
            }
            winrt::Microsoft::UI::Xaml::Documents::Paragraph p;
            PopulateMarkdownInlines(p.Inlines(), text, forceSemiBold, false, false);
            rtb.Blocks().Append(p);
            return rtb;
        }

        bool IsHorizontalRule(const std::wstring& trimmed)
        {
            if (trimmed.size() < 3) return false;
            wchar_t ch = trimmed[0];
            if (ch != L'-' && ch != L'*' && ch != L'_') return false;
            int count = 0;
            for (wchar_t c : trimmed)
            {
                if (c == ch) count++;
                else if (!iswspace(c)) return false;
            }
            return count >= 3;
        }

        void RenderMarkdownReleaseNotes(
            winrt::Microsoft::UI::Xaml::Controls::StackPanel const& panel,
            const std::wstring& markdown)
        {
            panel.Children().Clear();

            // Split into lines (handling \r\n and \n)
            std::vector<std::wstring> lines;
            size_t start = 0;
            while (start <= markdown.size())
            {
                size_t nl = markdown.find(L'\n', start);
                std::wstring line = (nl == std::wstring::npos)
                    ? markdown.substr(start)
                    : markdown.substr(start, nl - start);
                if (!line.empty() && line.back() == L'\r') line.pop_back();
                lines.push_back(std::move(line));
                if (nl == std::wstring::npos) break;
                start = nl + 1;
            }

            size_t i = 0;
            bool firstBlock = true;
            while (i < lines.size())
            {
                const std::wstring& raw = lines[i];
                size_t leadSpaces = 0;
                while (leadSpaces < raw.size() && (raw[leadSpaces] == L' ' || raw[leadSpaces] == L'\t'))
                {
                    leadSpaces++;
                }
                std::wstring trimmed = raw.substr(leadSpaces);
                while (!trimmed.empty() && iswspace(trimmed.back())) trimmed.pop_back();

                if (trimmed.empty())
                {
                    i++;
                    continue;
                }

                // Fenced code block ```...```
                if (trimmed.rfind(L"```", 0) == 0)
                {
                    std::wstring code;
                    i++;
                    while (i < lines.size())
                    {
                        std::wstring cur = lines[i];
                        size_t s = 0;
                        while (s < cur.size() && iswspace(cur[s])) s++;
                        if (cur.compare(s, 3, L"```") == 0)
                        {
                            i++;
                            break;
                        }
                        if (!code.empty()) code.push_back(L'\n');
                        code += cur;
                        i++;
                    }
                    winrt::Microsoft::UI::Xaml::Controls::Border border;
                    border.CornerRadius({ 4, 4, 4, 4 });
                    border.Padding({ 10, 6, 10, 6 });
                    border.Margin({ 0, firstBlock ? 0.0 : 4.0, 0, 2 });
                    if (auto bg = TryGetThemeBrush(L"CardBackgroundFillColorDefaultBrush")) border.Background(bg);
                    if (auto stroke = TryGetThemeBrush(L"CardStrokeColorDefaultBrush"))
                    {
                        border.BorderBrush(stroke);
                        border.BorderThickness({ 1, 1, 1, 1 });
                    }
                    winrt::Microsoft::UI::Xaml::Controls::TextBlock tb;
                    tb.Text(code);
                    tb.FontSize(11.5);
                    tb.FontFamily(winrt::Microsoft::UI::Xaml::Media::FontFamily(L"Consolas"));
                    tb.TextWrapping(winrt::Microsoft::UI::Xaml::TextWrapping::Wrap);
                    tb.IsTextSelectionEnabled(true);
                    if (auto fg = TryGetThemeBrush(L"TextFillColorPrimaryBrush")) tb.Foreground(fg);
                    border.Child(tb);
                    panel.Children().Append(border);
                    firstBlock = false;
                    continue;
                }

                // Horizontal rule
                if (IsHorizontalRule(trimmed))
                {
                    winrt::Microsoft::UI::Xaml::Controls::Border hr;
                    hr.Height(1);
                    hr.Margin({ 0, 6, 0, 4 });
                    if (auto stroke = TryGetThemeBrush(L"DividerStrokeColorDefaultBrush")) hr.Background(stroke);
                    panel.Children().Append(hr);
                    i++;
                    firstBlock = false;
                    continue;
                }

                // Headings (# .. ####)
                if (trimmed[0] == L'#')
                {
                    size_t level = 0;
                    while (level < trimmed.size() && trimmed[level] == L'#' && level < 6) level++;
                    if (level < trimmed.size() && trimmed[level] == L' ')
                    {
                        std::wstring headingText = trimmed.substr(level + 1);
                        while (!headingText.empty() && headingText.front() == L' ') headingText.erase(headingText.begin());
                        double fontSize = (level == 1) ? 15.0 : (level == 2) ? 13.5 : 12.5;
                        auto rtb = CreateMarkdownTextBlock(headingText, fontSize, true, L"TextFillColorPrimaryBrush");
                        rtb.Margin({ 0, firstBlock ? 0.0 : 6.0, 0, 2 });
                        panel.Children().Append(rtb);
                        i++;
                        firstBlock = false;
                        continue;
                    }
                }

                // Blockquote > ...
                if (trimmed[0] == L'>')
                {
                    std::wstring quoteText = trimmed.substr(1);
                    if (!quoteText.empty() && quoteText[0] == L' ') quoteText.erase(quoteText.begin());
                    winrt::Microsoft::UI::Xaml::Controls::Border bq;
                    bq.BorderThickness({ 3, 0, 0, 0 });
                    bq.Padding({ 10, 2, 4, 2 });
                    bq.Margin({ 0, firstBlock ? 0.0 : 2.0, 0, 2 });
                    if (auto stroke = TryGetThemeBrush(L"AccentAAFillColorDefaultBrush")) bq.BorderBrush(stroke);
                    bq.Child(CreateMarkdownTextBlock(quoteText, 12.0, false, L"TextFillColorSecondaryBrush"));
                    panel.Children().Append(bq);
                    i++;
                    firstBlock = false;
                    continue;
                }

                // Bullet list (-, *, +)
                if (trimmed.size() >= 2 && (trimmed[0] == L'-' || trimmed[0] == L'*' || trimmed[0] == L'+') && trimmed[1] == L' ')
                {
                    int indentLevel = static_cast<int>(leadSpaces / 2);
                    if (indentLevel > 3) indentLevel = 3;
                    std::wstring itemText = trimmed.substr(2);

                    winrt::Microsoft::UI::Xaml::Controls::Grid row;
                    winrt::Microsoft::UI::Xaml::Controls::ColumnDefinition c0, c1;
                    c0.Width(winrt::Microsoft::UI::Xaml::GridLengthHelper::Auto());
                    c1.Width(winrt::Microsoft::UI::Xaml::GridLengthHelper::FromValueAndType(1, winrt::Microsoft::UI::Xaml::GridUnitType::Star));
                    row.ColumnDefinitions().Append(c0);
                    row.ColumnDefinitions().Append(c1);
                    row.Margin({ static_cast<double>(indentLevel * 14 + 2), 0, 0, 0 });

                    winrt::Microsoft::UI::Xaml::Controls::TextBlock bullet;
                    bullet.Text(indentLevel % 2 == 0 ? L"\u2022" : L"\u25E6");
                    bullet.FontSize(12.0);
                    bullet.Margin({ 0, 0, 8, 0 });
                    if (auto fg = TryGetThemeBrush(L"TextFillColorSecondaryBrush")) bullet.Foreground(fg);
                    winrt::Microsoft::UI::Xaml::Controls::Grid::SetColumn(bullet, 0);
                    row.Children().Append(bullet);

                    auto rtb = CreateMarkdownTextBlock(itemText, 12.0, false, L"TextFillColorSecondaryBrush");
                    winrt::Microsoft::UI::Xaml::Controls::Grid::SetColumn(rtb, 1);
                    row.Children().Append(rtb);

                    panel.Children().Append(row);
                    i++;
                    firstBlock = false;
                    continue;
                }

                // Ordered list (1. ..., 2. ...)
                {
                    size_t d = 0;
                    while (d < trimmed.size() && iswdigit(trimmed[d])) d++;
                    if (d > 0 && d + 1 < trimmed.size() && trimmed[d] == L'.' && trimmed[d + 1] == L' ')
                    {
                        int indentLevel = static_cast<int>(leadSpaces / 2);
                        if (indentLevel > 3) indentLevel = 3;
                        std::wstring marker = trimmed.substr(0, d + 1);
                        std::wstring itemText = trimmed.substr(d + 2);

                        winrt::Microsoft::UI::Xaml::Controls::Grid row;
                        winrt::Microsoft::UI::Xaml::Controls::ColumnDefinition c0, c1;
                        c0.Width(winrt::Microsoft::UI::Xaml::GridLengthHelper::Auto());
                        c1.Width(winrt::Microsoft::UI::Xaml::GridLengthHelper::FromValueAndType(1, winrt::Microsoft::UI::Xaml::GridUnitType::Star));
                        row.ColumnDefinitions().Append(c0);
                        row.ColumnDefinitions().Append(c1);
                        row.Margin({ static_cast<double>(indentLevel * 14 + 2), 0, 0, 0 });

                        winrt::Microsoft::UI::Xaml::Controls::TextBlock num;
                        num.Text(marker);
                        num.FontSize(12.0);
                        num.Margin({ 0, 0, 6, 0 });
                        if (auto fg = TryGetThemeBrush(L"TextFillColorSecondaryBrush")) num.Foreground(fg);
                        winrt::Microsoft::UI::Xaml::Controls::Grid::SetColumn(num, 0);
                        row.Children().Append(num);

                        auto rtb = CreateMarkdownTextBlock(itemText, 12.0, false, L"TextFillColorSecondaryBrush");
                        winrt::Microsoft::UI::Xaml::Controls::Grid::SetColumn(rtb, 1);
                        row.Children().Append(rtb);

                        panel.Children().Append(row);
                        i++;
                        firstBlock = false;
                        continue;
                    }
                }

                // Regular paragraph line
                auto rtb = CreateMarkdownTextBlock(trimmed, 12.0, false, L"TextFillColorSecondaryBrush");
                if (!firstBlock) rtb.Margin({ 0, 2, 0, 0 });
                panel.Children().Append(rtb);
                i++;
                firstBlock = false;
            }
        }
    } // namespace

    void SettingsWindow::ShowUpdateAvailableUI(const UpdateManager::ReleaseInfo& release)
    {
        m_availableUpdate = release;
        m_hasAvailableUpdate = true;

        std::wstring titleTmpl = g_Loc.Get(L"Update_StatusAvailableTitle", L"Update available: v%s");
        UpdateAvailableTitleText().Text(LocalizationManager::FormatString(titleTmpl, release.version));

        std::wstring modeLabel = (release.mode == UpdateManager::UpdateMode::PortableZip)
            ? g_Loc.Get(L"Update_ModePortable", L"Portable ZIP")
            : g_Loc.Get(L"Update_ModeInstaller", L"MSI Installer");
        if (release.downloadUrl.empty())
        {
            UpdateAvailableDescText().Text(g_Loc.Get(L"Update_StatusNoAsset", L"No matching package was found for this platform. You can download it from GitHub."));
            DownloadInstallUpdateButton().Visibility(Visibility::Collapsed);
        }
        else
        {
            std::wstring descTmpl = g_Loc.Get(L"Update_StatusAvailableDesc", L"A newer version is ready to download from GitHub Releases (%s).");
            UpdateAvailableDescText().Text(LocalizationManager::FormatString(descTmpl, modeLabel));
            DownloadInstallUpdateButton().Visibility(Visibility::Visible);
        }

        if (!release.releaseNotes.empty())
        {
            RenderMarkdownReleaseNotes(UpdateReleaseNotesPanel(), release.releaseNotes);
            UpdateReleaseNotesContainer().Visibility(Visibility::Visible);
        }
        else
        {
            UpdateReleaseNotesPanel().Children().Clear();
            UpdateReleaseNotesContainer().Visibility(Visibility::Collapsed);
        }

        if (UpdateManager::IsUpdateDownloadInProgress())
        {
            m_updateDownloadInProgress = true;
            UpdateDownloadProgressBar().Visibility(Visibility::Visible);
            UpdateDownloadProgressBar().IsIndeterminate(true);
            DownloadInstallUpdateButton().IsEnabled(false);
            CheckUpdatesButton().IsEnabled(false);
            SkipUpdateButton().IsEnabled(false);
            DownloadInstallUpdateButtonText().Text(g_Loc.Get(L"Update_StatusApplying", L"Preparing update and restarting ClickDarkMode..."));
        }
        else
        {
            UpdateDownloadProgressBar().Visibility(Visibility::Collapsed);
            UpdateDownloadProgressBar().IsIndeterminate(false);
            UpdateDownloadProgressBar().Value(0);
            DownloadInstallUpdateButton().IsEnabled(true);
            SkipUpdateButton().IsEnabled(true);
            DownloadInstallUpdateButtonText().Text(g_Loc.Get(L"Update_BtnDownloadInstall", L"Download & Install"));
        }
        UpdateAvailableCard().Visibility(Visibility::Visible);
    }

    void SettingsWindow::StartUpdateCheck(bool userInitiated)
    {
        if (m_updateCheckInProgress || m_updateDownloadInProgress || UpdateManager::IsUpdateDownloadInProgress()) return;
        m_updateCheckInProgress = true;

        CheckUpdatesButton().IsEnabled(false);
        CheckUpdatesButtonText().Text(g_Loc.Get(L"Update_BtnChecking", L"Checking..."));
        if (userInitiated)
        {
            UpdateStatusInfoBar().Severity(InfoBarSeverity::Informational);
            UpdateStatusInfoBar().Title(g_Loc.Get(L"Update_CheckTitle", L"Software Updates"));
            UpdateStatusInfoBar().Message(g_Loc.Get(L"Update_StatusChecking", L"Checking GitHub Releases for updates..."));
            UpdateStatusInfoBar().Margin({ 0, 0, 0, 4 });
            UpdateStatusInfoBar().IsOpen(true);
        }

        auto dispatcher = DispatcherQueue();
        if (!dispatcher)
        {
            m_updateCheckInProgress = false;
            CheckUpdatesButton().IsEnabled(true);
            CheckUpdatesButtonText().Text(g_Loc.Get(L"Update_BtnCheck", L"Check for updates"));
            return;
        }
        auto weakThis = get_weak();
        UpdateManager::CheckForUpdatesAsync([weakThis, dispatcher, userInitiated](UpdateManager::CheckResult res)
        {
            dispatcher.TryEnqueue([weakThis, res = std::move(res), userInitiated]()
            {
                auto strong = weakThis.get();
                if (!strong) return;
                strong->m_updateCheckInProgress = false;
                if (strong->IsExiting() || strong->m_isClosing) return;

                strong->CheckUpdatesButton().IsEnabled(true);
                strong->CheckUpdatesButtonText().Text(g_Loc.Get(L"Update_BtnCheck", L"Check for updates"));

                if (res.status == UpdateManager::CheckStatus::UpdateAvailable)
                {
                    g_Settings.lastUpdateCheckUnix = UpdateManager::GetCurrentUnixTime();
                    g_Settings.Save();
                    UpdateManager::SetPendingBackgroundUpdate(res.release);
                    strong->UpdateStatusInfoBar().IsOpen(false);
                    strong->UpdateStatusInfoBar().Margin({ 0, 0, 0, 0 });
                    strong->ShowUpdateAvailableUI(res.release);
                }
                else if (res.status == UpdateManager::CheckStatus::UpToDate)
                {
                    g_Settings.lastUpdateCheckUnix = UpdateManager::GetCurrentUnixTime();
                    g_Settings.Save();
                    UpdateManager::ClearPendingBackgroundUpdate();
                    strong->m_hasAvailableUpdate = false;
                    strong->UpdateAvailableCard().Visibility(Visibility::Collapsed);
                    if (userInitiated)
                    {
                        std::wstring tmpl = g_Loc.Get(L"Update_StatusUpToDate", L"ClickDarkMode is up to date (v%s).");
                        std::wstring curVer = UpdateManager::GetEffectiveCurrentVersion();
                        strong->UpdateStatusInfoBar().Severity(InfoBarSeverity::Success);
                        strong->UpdateStatusInfoBar().Title(g_Loc.Get(L"Update_CheckTitle", L"Software Updates"));
                        strong->UpdateStatusInfoBar().Message(LocalizationManager::FormatString(tmpl, curVer));
                        strong->UpdateStatusInfoBar().Margin({ 0, 0, 0, 4 });
                        strong->UpdateStatusInfoBar().IsOpen(true);
                    }
                }
                else if (res.status == UpdateManager::CheckStatus::RateLimited)
                {
                    if (userInitiated)
                    {
                        strong->UpdateStatusInfoBar().Severity(InfoBarSeverity::Warning);
                        strong->UpdateStatusInfoBar().Title(g_Loc.Get(L"Update_StatusErrorTitle", L"Update check failed"));
                        strong->UpdateStatusInfoBar().Message(g_Loc.Get(L"Update_StatusRateLimited", L"GitHub API rate limit reached. Please try again later."));
                        strong->UpdateStatusInfoBar().Margin({ 0, 0, 0, 4 });
                        strong->UpdateStatusInfoBar().IsOpen(true);
                    }
                }
                else
                {
                    if (userInitiated)
                    {
                        strong->UpdateStatusInfoBar().Severity(InfoBarSeverity::Error);
                        strong->UpdateStatusInfoBar().Title(g_Loc.Get(L"Update_StatusErrorTitle", L"Update check failed"));
                        strong->UpdateStatusInfoBar().Message(res.errorMessage);
                        strong->UpdateStatusInfoBar().Margin({ 0, 0, 0, 4 });
                        strong->UpdateStatusInfoBar().IsOpen(true);
                    }
                }
            });
        });
    }

    void SettingsWindow::OnUpdateDownloadFailed(const std::wstring& errorMessage)
    {
        m_updateDownloadInProgress = false;
        if (IsExiting() || m_isClosing) return;
        UpdateDownloadProgressBar().IsIndeterminate(false);
        UpdateDownloadProgressBar().Visibility(Visibility::Collapsed);
        DownloadInstallUpdateButton().IsEnabled(true);
        CheckUpdatesButton().IsEnabled(true);
        SkipUpdateButton().IsEnabled(true);
        DownloadInstallUpdateButtonText().Text(g_Loc.Get(L"Update_BtnDownloadInstall", L"Download & Install"));
        UpdateStatusInfoBar().Severity(InfoBarSeverity::Error);
        UpdateStatusInfoBar().Title(g_Loc.Get(L"Update_StatusErrorTitle", L"Update check failed"));
        UpdateStatusInfoBar().Message(errorMessage);
        UpdateStatusInfoBar().Margin({ 0, 0, 0, 4 });
        UpdateStatusInfoBar().IsOpen(true);
    }

    void SettingsWindow::StartUpdateDownloadAndInstall()
    {
        if (!m_hasAvailableUpdate || m_updateDownloadInProgress || m_availableUpdate.downloadUrl.empty()) return;
        if (!UpdateManager::TryBeginUpdateDownload())
        {
            ShowUpdateAvailableUI(m_availableUpdate);
            return;
        }
        m_updateDownloadInProgress = true;

        DownloadInstallUpdateButton().IsEnabled(false);
        CheckUpdatesButton().IsEnabled(false);
        SkipUpdateButton().IsEnabled(false);
        UpdateDownloadProgressBar().Visibility(Visibility::Visible);
        UpdateDownloadProgressBar().IsIndeterminate(false);
        UpdateDownloadProgressBar().Value(0);

        UpdateManager::ReleaseInfo releaseCopy = m_availableUpdate;
        auto dispatcher = DispatcherQueue();
        if (!dispatcher)
        {
            UpdateManager::EndUpdateDownload();
            m_updateDownloadInProgress = false;
            UpdateDownloadProgressBar().Visibility(Visibility::Collapsed);
            DownloadInstallUpdateButton().IsEnabled(true);
            CheckUpdatesButton().IsEnabled(true);
            SkipUpdateButton().IsEnabled(true);
            return;
        }
        auto weakThis = get_weak();
        auto lastPct = std::make_shared<int>(-1);

        auto exiting = m_isAppExiting;

        std::thread([weakThis, dispatcher, releaseCopy, lastPct, exiting]()
        {
            struct DownloadGuard {
                bool active = true;
                ~DownloadGuard() {
                    if (active) UpdateManager::EndUpdateDownload();
                }
            } downloadGuard;

            try
            {
                auto dl = UpdateManager::DownloadReleaseSync(releaseCopy, [weakThis, dispatcher, lastPct, exiting](uint64_t downloaded, uint64_t total) -> bool
                {
                    if (exiting && exiting->load()) return false;
                    if (total > 0)
                    {
                        int pct = static_cast<int>((downloaded * 100ULL) / total);
                        if (pct > 100) pct = 100;
                        if (pct != *lastPct)
                        {
                            *lastPct = pct;
                            dispatcher.TryEnqueue([weakThis, pct]()
                            {
                                auto strong = weakThis.get();
                                if (!strong || strong->IsExiting() || strong->m_isClosing) return;
                                strong->UpdateDownloadProgressBar().IsIndeterminate(false);
                                strong->UpdateDownloadProgressBar().Value(static_cast<double>(pct));
                                std::wstring tmpl = g_Loc.Get(L"Update_StatusDownloading", L"Downloading update... %d%%");
                                strong->DownloadInstallUpdateButtonText().Text(LocalizationManager::FormatPercent(tmpl, pct));
                            });
                        }
                    }
                    return true;
                });

                if (!dl.success)
                {
                    downloadGuard.active = false;
                    UpdateManager::EndUpdateDownload();
                    dispatcher.TryEnqueue([weakThis, err = dl.errorMessage]()
                    {
                        if (auto strong = weakThis.get())
                        {
                            strong->m_updateDownloadInProgress = false;
                        }
                        if (s_settingsWindow)
                        {
                            auto active = winrt::get_self<winrt::ThemeSwitcherApp::implementation::SettingsWindow>(s_settingsWindow);
                            if (active && !active->IsExiting() && !active->m_isClosing)
                            {
                                active->OnUpdateDownloadFailed(err);
                            }
                        }
                    });
                    return;
                }

                dispatcher.TryEnqueue([weakThis]()
                {
                    auto strong = weakThis.get();
                    if (!strong || strong->IsExiting() || strong->m_isClosing) return;
                    strong->UpdateDownloadProgressBar().IsIndeterminate(true);
                    strong->DownloadInstallUpdateButtonText().Text(g_Loc.Get(L"Update_StatusApplying", L"Preparing update and restarting ClickDarkMode..."));
                });

                if (exiting && exiting->load())
                {
                    if (!dl.filePath.empty())
                    {
                        std::error_code cleanEc;
                        std::filesystem::path downloaded(dl.filePath);
                        std::filesystem::remove(downloaded, cleanEc);
                        auto parentDir = downloaded.parent_path();
                        if (!parentDir.empty() &&
                            std::filesystem::exists(parentDir, cleanEc) &&
                            std::filesystem::is_empty(parentDir, cleanEc))
                        {
                            std::filesystem::remove(parentDir, cleanEc);
                        }
                    }
                    return;
                }

                auto installRes = UpdateManager::ApplyUpdateSync(
                    releaseCopy,
                    dl.filePath,
                    [exiting]() { return exiting && exiting->load(); });
                downloadGuard.active = false;
                UpdateManager::EndUpdateDownload();
                dispatcher.TryEnqueue([weakThis, exiting, installRes = std::move(installRes)]()
                {
                    if (auto strong = weakThis.get())
                    {
                        strong->m_updateDownloadInProgress = false;
                    }
                    if (installRes.success && installRes.shouldExitApp)
                    {
                        ExitApp();
                        return;
                    }
                    if (s_settingsWindow)
                    {
                        auto active = winrt::get_self<winrt::ThemeSwitcherApp::implementation::SettingsWindow>(s_settingsWindow);
                        if (active && !active->IsExiting() && !active->m_isClosing)
                        {
                            active->OnUpdateDownloadFailed(installRes.errorMessage);
                            return;
                        }
                    }
                    if (!exiting || !exiting->load())
                    {
                        TrayIcon::ShowBalloonNotification(
                            g_Loc.Get(L"Update_StatusErrorTitle", L"Update check failed"),
                            installRes.errorMessage);
                    }
                });
            }
            catch (...)
            {
                downloadGuard.active = false;
                UpdateManager::EndUpdateDownload();
                dispatcher.TryEnqueue([weakThis, exiting]()
                {
                    if (auto strong = weakThis.get())
                    {
                        strong->m_updateDownloadInProgress = false;
                    }
                    std::wstring err = L"Unexpected error while downloading or applying the update.";
                    if (s_settingsWindow)
                    {
                        auto active = winrt::get_self<winrt::ThemeSwitcherApp::implementation::SettingsWindow>(s_settingsWindow);
                        if (active && !active->IsExiting() && !active->m_isClosing)
                        {
                            active->OnUpdateDownloadFailed(err);
                            return;
                        }
                    }
                    if (!exiting || !exiting->load())
                    {
                        TrayIcon::ShowBalloonNotification(
                            g_Loc.Get(L"Update_StatusErrorTitle", L"Update check failed"),
                            err);
                    }
                });
            }
        }).detach();
    }

    void SettingsWindow::InitializeControls()
    {
        // Load actual high-resolution program icon for TitleBar (supersampled to prevent pixelation)
        try
        {
            HICON hTitleIcon = (HICON)::LoadImageW(::GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR);
            bool destroyTitleIcon = (hTitleIcon != NULL);
            if (!hTitleIcon)
            {
                hTitleIcon = (HICON)::LoadImageW(::GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR);
                destroyTitleIcon = (hTitleIcon != NULL);
            }
            if (!hTitleIcon && m_hIconBig)
            {
                hTitleIcon = m_hIconBig;
                destroyTitleIcon = false;
            }
            if (hTitleIcon)
            {
                auto wbTitle = HIconToWriteableBitmap(hTitleIcon, 48, 48);
                if (wbTitle)
                {
                    AppTitleBarIconSource().ImageSource(wbTitle);
                }
                if (destroyTitleIcon)
                {
                    ::DestroyIcon(hTitleIcon);
                }
            }
        }
        catch (...) {}

        m_generalPanel = GeneralPanel();
        m_trayPanel = TrayPanel();
        m_shortcutsPanel = ShortcutsPanel();
        m_schedulePanel = SchedulePanel();
        m_osdPanel = OsdPanel();
        m_aboutPanel = AboutPanel();
        m_searchResultsPanel = SearchResultsPanel();

        auto initialChildren = SubmenuContainer().Children();
        initialChildren.Clear();
        m_generalPanel.Visibility(Visibility::Visible);
        initialChildren.Append(m_generalPanel);

        // Navigation Menu
        NavView().SelectionChanged([this](NavigationView const&, NavigationViewSelectionChangedEventArgs const& args)
        {
            auto selectedItem = args.SelectedItem().try_as<NavigationViewItem>();
            if (!selectedItem) return;
            auto tag = winrt::unbox_value_or<winrt::hstring>(selectedItem.Tag(), L"");

            if (m_isCapturing)
            {
                StopCapture();
            }

            auto children = SubmenuContainer().Children();
            children.Clear();
            m_isShowingSearchResults = false;
            m_lastNavTag = tag.c_str();
            SetBackButtonUsable(false);

            if (tag == L"General")
            {
                m_generalPanel.Visibility(Visibility::Visible);
                children.Append(m_generalPanel);
            }
            else if (tag == L"Tray")
            {
                EnsureTrayTabLoaded();
                m_trayPanel.Visibility(Visibility::Visible);
                children.Append(m_trayPanel);
            }
            else if (tag == L"Shortcuts")
            {
                m_shortcutsPanel.Visibility(Visibility::Visible);
                children.Append(m_shortcutsPanel);
            }
            else if (tag == L"Schedule")
            {
                EnsureScheduleTabLoaded();
                m_schedulePanel.Visibility(Visibility::Visible);
                children.Append(m_schedulePanel);
                UpdateSunPreview();
            }
            else if (tag == L"Osd")
            {
                m_osdPanel.Visibility(Visibility::Visible);
                children.Append(m_osdPanel);
            }
            else if (tag == L"About")
            {
                EnsureAboutTabLoaded();
                m_aboutPanel.Visibility(Visibility::Visible);
                children.Append(m_aboutPanel);
            }

            SettingsScrollViewer().ChangeView(nullptr, 0.0, nullptr, true);
        });

        NavView().ItemInvoked([this](NavigationView const&, NavigationViewItemInvokedEventArgs const& args)
        {
            if (!m_isShowingSearchResults) return;
            auto invokedItem = args.InvokedItemContainer().try_as<NavigationViewItem>();
            if (!invokedItem) return;
            auto tag = winrt::unbox_value_or<winrt::hstring>(invokedItem.Tag(), L"");
            if (tag.empty()) return;

            m_lastNavTag = tag.c_str();
            ExitSearchResults();
        });

        // Settings Search AutoSuggestBox
        struct SettingSearchEntry
        {
            std::wstring title;
            std::wstring category;
            std::wstring keywords;
            std::wstring navTag;
            winrt::Microsoft::UI::Xaml::FrameworkElement targetControl{ nullptr };
        };

        auto toLower = [](std::wstring s) -> std::wstring
        {
            if (!s.empty())
            {
                CharLowerBuffW(&s[0], static_cast<DWORD>(s.size()));
            }
            return s;
        };

        auto buildSearchEntries = [this]() -> std::vector<SettingSearchEntry>
        {
            std::wstring catGen = g_Loc.Get(L"Tab_General", L"General");
            std::wstring catTray = g_Loc.Get(L"Tab_TrayIcon", L"Tray Icon");
            std::wstring catSc = g_Loc.Get(L"Tab_Hotkey", L"Shortcuts");
            std::wstring catSchedule = g_Loc.Get(L"Tab_Schedule", L"Schedule");
            std::wstring catOsd = g_Loc.Get(L"Tab_Osd", L"OSD");
            std::wstring catAbout = g_Loc.Get(L"Tab_About", L"About");

            return {
                // General
                { g_Loc.Get(L"Gen_Language", L"Language"), catGen, L"language locale english magyar nyelv fordítás", L"General", LanguageComboBox() },
                { g_Loc.Get(L"Gen_AppTheme", L"Application Theme"), catGen, L"theme dark light appearance sötét világos téma külső alkalmazás", L"General", AppThemeComboBox() },
                { g_Loc.Get(L"Gen_TrayMenuTheme", L"Tray Menu Theme"), catGen, L"tray menu theme context right click tálca jobb gomb menü téma", L"General", TrayMenuThemeComboBox() },
                { g_Loc.Get(L"Gen_Transparency", L"Mica Transparency"), catGen, L"mica transparency acrylic translucent blur áttetsző háttér", L"General", TransparencyToggle() },
                { g_Loc.Get(L"Gen_TargetTheme", L"Theme Switch Mode"), catGen, L"target mode apps system windows mindkettő alkalmazás rendszer", L"General", TargetComboBox() },
                { g_Loc.Get(L"Gen_CooldownLabel", L"Accidental Click Cooldown (ms)"), catTray, L"cooldown delay accidental double click késleltetés véletlen kattintás", L"Tray", CooldownSlider() },
                { g_Loc.Get(L"Gen_OsdTheme", L"OSD Theme"), catOsd, L"osd theme appearance dark light banner lebegő téma", L"Osd", OsdThemeComboBox() },
                { g_Loc.Get(L"Gen_OsdTimeoutTitle", L"Hide Time (ms)"), catOsd, L"osd banner duration timeout hide time display lebegő eltűnési idő", L"Osd", OsdTimeoutSlider() },
                { g_Loc.Get(L"Gen_OsdDnd", L"Suppress in Do Not Disturb"), catOsd, L"osd dnd do not disturb focus assist quiet hours ne zavarjanak fókuszsegéd elrejtés banner", L"Osd", OsdDndToggle() },
                { g_Loc.Get(L"Gen_OsdAnimation", L"Show OSD Animation"), catOsd, L"osd animation slide instant pop animáció csúszás megjelenítés", L"Osd", OsdAnimationToggle() },
                { g_Loc.Get(L"Gen_OsdAboveWinOsd", L"Show Above Windows 11 OSD"), catOsd, L"osd overlay position above windows 11 volume brightness flyout felett pozíció", L"Osd", OsdAboveWinOsdToggle() },
                { g_Loc.Get(L"Gen_StartWithWindows", L"Start with Windows"), catGen, L"startup boot autostart windows indítás indulás", L"General", StartupToggle() },
                { g_Loc.Get(L"Gen_ImportSettings", L"Import"), catGen, L"import restore backup load config settings ini importálás visszaállítás biztonsági mentés betöltés beállítások", L"General", ImportSettingsButton() },
                { g_Loc.Get(L"Gen_ExportSettings", L"Export"), catGen, L"export backup save config settings ini exportálás mentés biztonsági mentés beállítások", L"General", ExportSettingsButton() },
                { g_Loc.Get(L"Gen_RestoreDefaults", L"Restore Defaults"), catGen, L"restore reset factory defaults alapértelmezések visszaállítás", L"General", RestoreDefaultsButton() },

                // Tray Icon
                { g_Loc.Get(L"Icon_TrayIconMode", L"Tray Icon"), catTray, L"tray icon mode appearance follow windows custom disabled tálcaikon megjelenés követés egyéni letiltva", L"Tray", TrayIconModeComboBox() },
                { g_Loc.Get(L"Icon_DualCheckbox", L"Use Separate Icons"), catTray, L"dual separate distinct icons külön ikon tálcaikon", L"Tray", DualIconsToggle() },
                { g_Loc.Get(L"Icon_ShowOsd", L"Show On-Screen Display (OSD)"), catTray, L"tray osd overlay banner floating visual feedback lebegő visszajelzés kijelző", L"Tray", TrayOsdToggle() },
                { g_Loc.Get(L"Icon_LightGroup", L"Light Mode Icon"), catTray, L"light icon browse preset sun white dark star monitor nap fehér sötét csillag monitor ico választás", L"Tray", LightPresetComboBox() },
                { g_Loc.Get(L"Icon_DarkGroup", L"Dark Mode Icon"), catTray, L"dark icon browse preset moon white dark crescent monitor hold fehér sötét félhold ico választás", L"Tray", DarkPresetComboBox() },

                // Shortcuts
                { g_Loc.Get(L"Hk_EnableShortcut", L"Enable Shortcut"), catSc, L"hotkey shortcut toggle enable gyorsbillentyű engedélyezés billentyű", L"Shortcuts", HotkeyToggle() },
                { g_Loc.Get(L"Hk_CombinationLabel", L"Shortcut Combination"), catSc, L"hotkey combination key capture ctrl alt shift win billentyűkombináció", L"Shortcuts", CaptureHotkeyButton() },
                { g_Loc.Get(L"Hk_ForceHotkeysTitle", L"Force Dark / Light Shortcuts"), catSc, L"force dark light shortcuts enable engedélyezés gyorsbillentyű", L"Shortcuts", ForceHotkeysToggle() },
                { g_Loc.Get(L"Hk_DarkCombinationLabel", L"Force Dark Mode Shortcut"), catSc, L"hotkey dark mode shortcut sötét mód gyorsbillentyű", L"Shortcuts", CaptureDarkHotkeyButton() },
                { g_Loc.Get(L"Hk_LightCombinationLabel", L"Force Light Mode Shortcut"), catSc, L"hotkey light mode shortcut világos mód gyorsbillentyű", L"Shortcuts", CaptureLightHotkeyButton() },
                { g_Loc.Get(L"Hk_ShowOsd_Force", L"Show OSD (Force Dark / Light)"), catSc, L"force shortcut hotkey osd overlay banner floating visual feedback gyorsbillentyű lebegő visszajelzés kijelző", L"Shortcuts", ForceHotkeyOsdToggle() },
                { g_Loc.Get(L"Hk_ShowOsd_Toggle", L"Show OSD (Toggle Shortcut)"), catSc, L"shortcut hotkey osd overlay banner floating visual feedback gyorsbillentyű lebegő visszajelzés kijelző", L"Shortcuts", HotkeyOsdToggle() },
                { g_Loc.Get(L"Hk_ResetShortcutsTitle", L"Reset Shortcuts"), catSc, L"reset shortcuts hotkeys default alaphelyzet visszaállítás", L"Shortcuts", ResetHotkeysButton() },

                // Schedule
                { g_Loc.Get(L"Schedule_ModeTitle", L"Automatic Theme Switching"), catSchedule, L"schedule timer automatic sunset sunrise napkelte napnyugta időzítés automatikus", L"Schedule", ScheduleModeComboBox() },
                { g_Loc.Get(L"Schedule_ShowOsd", L"Show OSD On Scheduled Switch"), catSchedule, L"schedule osd banner feedback időzítés lebegő visszajelzés", L"Schedule", ScheduleShowOsdToggle() },
                { g_Loc.Get(L"Schedule_DeferFullscreen", L"Defer in Fullscreen / Presentation"), catSchedule, L"schedule defer fullscreen game presentation teljes képernyő játék bemutató", L"Schedule", ScheduleDeferFullscreenToggle() },
                { g_Loc.Get(L"Schedule_LightStart", L"Light Mode Start Time"), catSchedule, L"schedule light time start időzítés világos kezdés", L"Schedule", ScheduleLightTimePicker() },
                { g_Loc.Get(L"Schedule_DarkStart", L"Dark Mode Start Time"), catSchedule, L"schedule dark time start időzítés sötét kezdés", L"Schedule", ScheduleDarkTimePicker() },
                { g_Loc.Get(L"Schedule_SunSourceTitle", L"Solar Location Source"), catSchedule, L"solar location source method service gps coordinates napállás helymeghatározás forrás", L"Schedule", SunSourceComboBox() },
                { g_Loc.Get(L"Schedule_DetectTitle", L"Auto-Detect Location"), catSchedule, L"detect location gps coordinates helymeghatározás koordináták", L"Schedule", DetectLocationButton() },
                { g_Loc.Get(L"Schedule_LatitudeTitle", L"Latitude"), catSchedule, L"latitude szélesség coordinates koordináták", L"Schedule", LatitudeNumberBox() },
                { g_Loc.Get(L"Schedule_LongitudeTitle", L"Longitude"), catSchedule, L"longitude hosszúság coordinates koordináták", L"Schedule", LongitudeNumberBox() },
                { g_Loc.Get(L"Schedule_SunriseOffsetTitle", L"Sunrise Offset (minutes)"), catSchedule, L"sunrise napkelte offset eltolás perc minutes", L"Schedule", SunriseOffsetNumberBox() },
                { g_Loc.Get(L"Schedule_SunsetOffsetTitle", L"Sunset Offset (minutes)"), catSchedule, L"sunset napnyugta offset eltolás perc minutes", L"Schedule", SunsetOffsetNumberBox() },
                { g_Loc.Get(L"Gen_DarkOnBattery", L"Dark mode on battery"), catSchedule, L"battery power unplugged dark mode akkumulátor töltő sötét mód", L"Schedule", DarkOnBatteryToggle() },
                { g_Loc.Get(L"Gen_DarkOnEnergySaver", L"Dark mode on energy saver"), catSchedule, L"energy saver battery saver power saving dark mode energiatakarékos akkukímélő sötét mód", L"Schedule", DarkOnEnergySaverToggle() },

                // About
                { g_Loc.Get(L"About_HeaderTitle", L"About ClickDarkMode"), catAbout, L"about version license mit info névjegy verzió licenc", L"About", AboutPanel() },
                { g_Loc.Get(L"Update_AutoCheckTitle", L"Automatically check for updates"), catAbout, L"update auto check github releases version upgrade frissítés automatikus", L"About", AutoCheckUpdatesToggle() },
                { g_Loc.Get(L"Update_CheckTitle", L"Software Updates"), catAbout, L"update check download install github releases upgrade frissítés letöltés telepítés", L"About", CheckUpdatesButton() }
            };
        };

        auto navigateToEntry = [this](const SettingSearchEntry& entry)
        {
            if (m_isShowingSearchResults)
            {
                m_lastNavTag = entry.navTag;
                ExitSearchResults();
            }

            if (entry.navTag == L"General") NavView().SelectedItem(NavItemGeneral());
            else if (entry.navTag == L"Tray") NavView().SelectedItem(NavItemTray());
            else if (entry.navTag == L"Shortcuts") NavView().SelectedItem(NavItemShortcuts());
            else if (entry.navTag == L"Schedule") NavView().SelectedItem(NavItemSchedule());
            else if (entry.navTag == L"Osd") NavView().SelectedItem(NavItemOsd());
            else if (entry.navTag == L"About") NavView().SelectedItem(NavItemAbout());

            if (entry.targetControl)
            {
                if (auto dq = this->DispatcherQueue())
                {
                    auto weak = get_weak();
                    dq.TryEnqueue([weak, ctrl = entry.targetControl]()
                {
                    auto strong = weak.get();
                    if (!strong || strong->m_isClosing) return;
                    try
                    {
                        if (ctrl.Visibility() == winrt::Microsoft::UI::Xaml::Visibility::Visible)
                        {
                            ctrl.StartBringIntoView();
                            if (auto focusable = ctrl.try_as<winrt::Microsoft::UI::Xaml::Controls::Control>())
                            {
                                focusable.Focus(winrt::Microsoft::UI::Xaml::FocusState::Programmatic);
                            }
                        }
                    }
                    catch (...) {}
                });
                }
            }
        };

        auto matchesQueryTokens = [](const std::wstring& text, const std::vector<std::wstring>& tokens) -> bool
        {
            for (const auto& token : tokens)
            {
                if (text.find(token) == std::wstring::npos) return false;
            }
            return true;
        };

        auto splitQueryTokens = [&toLower](const std::wstring& raw) -> std::vector<std::wstring>
        {
            std::vector<std::wstring> tokens;
            std::wstring lower = toLower(raw);
            size_t pos = 0;
            while (pos < lower.size())
            {
                size_t next = lower.find(L' ', pos);
                std::wstring token = (next == std::wstring::npos)
                    ? lower.substr(pos)
                    : lower.substr(pos, next - pos);
                if (!token.empty())
                {
                    tokens.push_back(token);
                }
                if (next == std::wstring::npos) break;
                pos = next + 1;
            }
            return tokens;
        };

        SettingsSearchBox().TextChanged([buildSearchEntries, toLower, splitQueryTokens, matchesQueryTokens](AutoSuggestBox const& sender, AutoSuggestBoxTextChangedEventArgs const& args)
        {
            if (args.Reason() != AutoSuggestionBoxTextChangeReason::UserInput) return;

            std::wstring rawQuery = sender.Text().c_str();
            std::wstring queryLower = toLower(rawQuery);
            auto tokens = splitQueryTokens(rawQuery);
            if (tokens.empty())
            {
                sender.ItemsSource(nullptr);
                return;
            }

            auto entries = buildSearchEntries();
            std::vector<SettingSearchEntry> matches;
            for (const auto& entry : entries)
            {
                // Check for every word entered (separated by space) in title, category, or search keywords
                std::wstring haystack = toLower(entry.title + L" " + entry.category + L" " + entry.keywords);
                if (matchesQueryTokens(haystack, tokens))
                {
                    matches.push_back(entry);
                }
            }

            auto suggestions = winrt::single_threaded_observable_vector<winrt::hstring>();
            if (!matches.empty())
            {
                std::sort(matches.begin(), matches.end(), [&toLower, &queryLower](const SettingSearchEntry& a, const SettingSearchEntry& b)
                {
                    std::wstring aTitle = toLower(a.title);
                    std::wstring bTitle = toLower(b.title);
                    bool aStarts = aTitle.rfind(queryLower, 0) == 0;
                    bool bStarts = bTitle.rfind(queryLower, 0) == 0;
                    if (aStarts != bStarts) return aStarts;
                    return aTitle < bTitle;
                });

                for (const auto& entry : matches)
                {
                    suggestions.Append(winrt::hstring(entry.title + L"  (" + entry.category + L")"));
                }
            }
            else
            {
                suggestions.Append(winrt::hstring(g_Loc.Get(L"Search_NoResults", L"No results found")));
            }
            sender.ItemsSource(suggestions);
        });

        SettingsSearchBox().SuggestionChosen([buildSearchEntries](AutoSuggestBox const& sender, AutoSuggestBoxSuggestionChosenEventArgs const& args)
        {
            auto chosen = winrt::unbox_value_or<winrt::hstring>(args.SelectedItem(), L"");
            if (chosen == g_Loc.Get(L"Search_NoResults", L"No results found"))
            {
                sender.Text(L"");
                return;
            }
            auto entries = buildSearchEntries();
            for (const auto& entry : entries)
            {
                std::wstring label = entry.title + L"  (" + entry.category + L")";
                if (chosen == label)
                {
                    sender.Text(winrt::hstring(entry.title));
                    break;
                }
            }
        });

        SettingsSearchBox().QuerySubmitted([this, buildSearchEntries, toLower, splitQueryTokens, matchesQueryTokens, navigateToEntry](AutoSuggestBox const& sender, AutoSuggestBoxQuerySubmittedEventArgs const& args)
        {
            auto entries = buildSearchEntries();
            std::wstring chosenStr = winrt::unbox_value_or<winrt::hstring>(args.ChosenSuggestion(), L"").c_str();
            if (!chosenStr.empty())
            {
                if (chosenStr == g_Loc.Get(L"Search_NoResults", L"No results found"))
                {
                    return;
                }
                for (const auto& entry : entries)
                {
                    std::wstring label = entry.title + L"  (" + entry.category + L")";
                    if (chosenStr == label)
                    {
                        navigateToEntry(entry);
                        sender.Text(L"");
                        sender.ItemsSource(nullptr);
                        return;
                    }
                }
            }

            std::wstring rawQuery = args.QueryText().c_str();
            std::wstring queryLower = toLower(rawQuery);
            auto tokens = splitQueryTokens(rawQuery);
            if (!tokens.empty())
            {
                std::vector<SettingSearchEntry> matches;
                for (const auto& entry : entries)
                {
                    std::wstring haystack = toLower(entry.title + L" " + entry.category + L" " + entry.keywords);
                    if (matchesQueryTokens(haystack, tokens))
                    {
                        matches.push_back(entry);
                    }
                }

                std::sort(matches.begin(), matches.end(), [&toLower, &queryLower](const SettingSearchEntry& a, const SettingSearchEntry& b)
                {
                    std::wstring aTitle = toLower(a.title);
                    std::wstring bTitle = toLower(b.title);
                    bool aStarts = aTitle.rfind(queryLower, 0) == 0;
                    bool bStarts = bTitle.rfind(queryLower, 0) == 0;
                    if (aStarts != bStarts) return aStarts;
                    return aTitle < bTitle;
                });

                m_lastSearchQuery = rawQuery;
                SearchResultsHeaderTitle().Text(g_Loc.Get(L"SearchResults_Title", L"Search Results"));
                std::wstring subtitleFmt = g_Loc.Get(L"SearchResults_Subtitle", L"Showing results for \"{0}\"");
                size_t ph = subtitleFmt.find(L"{0}");
                if (ph != std::wstring::npos)
                {
                    subtitleFmt.replace(ph, 3, rawQuery);
                }
                SearchResultsHeaderSubtitle().Text(subtitleFmt);

                auto listChildren = SearchResultsListPanel().Children();
                listChildren.Clear();

                if (matches.empty())
                {
                    SearchResultsEmptyText().Text(g_Loc.Get(L"Search_NoResults", L"No results found"));
                    SearchResultsEmptyText().Visibility(Visibility::Visible);
                }
                else
                {
                    SearchResultsEmptyText().Visibility(Visibility::Collapsed);
                    auto cardBg = TryGetThemeBrush(L"CardBackgroundFillColorDefaultBrush");
                    auto cardStroke = TryGetThemeBrush(L"CardStrokeColorDefaultBrush");
                    auto secondaryBrush = TryGetThemeBrush(L"TextFillColorSecondaryBrush");

                    for (const auto& entry : matches)
                    {
                        Button card;
                        card.HorizontalAlignment(HorizontalAlignment::Stretch);
                        card.HorizontalContentAlignment(HorizontalAlignment::Stretch);
                        card.Padding(Thickness{ 16, 12, 16, 12 });
                        card.CornerRadius(CornerRadius{ 4 });
                        card.BorderThickness(Thickness{ 1, 1, 1, 1 });
                        if (cardBg) card.Background(cardBg);
                        if (cardStroke) card.BorderBrush(cardStroke);

                        Grid grid;
                        ColumnDefinition col0;
                        col0.Width(GridLength{ 1, GridUnitType::Star });
                        ColumnDefinition col1;
                        col1.Width(GridLength{ 0, GridUnitType::Auto });
                        grid.ColumnDefinitions().Append(col0);
                        grid.ColumnDefinitions().Append(col1);

                        StackPanel textStack;
                        textStack.VerticalAlignment(VerticalAlignment::Center);

                        TextBlock titleText;
                        titleText.Text(entry.title);
                        titleText.FontSize(14);
                        textStack.Children().Append(titleText);

                        TextBlock catText;
                        catText.Text(entry.category);
                        catText.FontSize(12);
                        if (secondaryBrush) catText.Foreground(secondaryBrush);
                        textStack.Children().Append(catText);

                        Grid::SetColumn(textStack, 0);
                        grid.Children().Append(textStack);

                        FontIcon chevron;
                        chevron.Glyph(L"\uE76C");
                        chevron.FontSize(12);
                        chevron.VerticalAlignment(VerticalAlignment::Center);
                        if (secondaryBrush) chevron.Foreground(secondaryBrush);
                        Grid::SetColumn(chevron, 1);
                        grid.Children().Append(chevron);

                        card.Content(grid);
                        card.Click([navigateToEntry, entry](auto&&, auto&&)
                        {
                            navigateToEntry(entry);
                        });
                        listChildren.Append(card);
                    }
                }

                if (m_isCapturing)
                {
                    StopCapture();
                }

                auto children = SubmenuContainer().Children();
                children.Clear();
                m_searchResultsPanel.Visibility(Visibility::Visible);
                children.Append(m_searchResultsPanel);
                m_isShowingSearchResults = true;
                SetBackButtonUsable(true);
                SettingsScrollViewer().ChangeView(nullptr, 0.0, nullptr, true);
                sender.ItemsSource(nullptr);
            }
        });

        // Language Combo
        LanguageComboBox().SelectionChanged([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            int idx = LanguageComboBox().SelectedIndex();
            auto langs = g_Loc.GetAvailableLanguages();
            if (idx >= 0 && idx < (int)langs.size())
            {
                g_Settings.language = langs[idx].code;
                g_Loc.SetLanguage(g_Settings.language);
                ScheduleSave();
                UpdateLocalizedStrings();
                PopulateLanguageList();
                LoadSettingsToUI();
                RefreshComboBoxSelections();
                TrayIcon::SyncUI();
            }
        });

        // App Theme Combo
        AppThemeComboBox().SelectionChanged([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            auto item = AppThemeComboBox().SelectedItem().try_as<ComboBoxItem>();
            if (item)
            {
                auto tag = winrt::unbox_value_or<winrt::hstring>(item.Tag(), L"0");
                try { g_Settings.appTheme = std::stoi(tag.c_str()); } catch (...) { g_Settings.appTheme = 0; }
                ScheduleSave();
                ApplyTheme();
            }
        });

        // Tray Menu Theme Combo
        TrayMenuThemeComboBox().SelectionChanged([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            auto item = TrayMenuThemeComboBox().SelectedItem().try_as<ComboBoxItem>();
            if (item)
            {
                auto tag = winrt::unbox_value_or<winrt::hstring>(item.Tag(), L"0");
                try { g_Settings.trayMenuTheme = std::stoi(tag.c_str()); } catch (...) { g_Settings.trayMenuTheme = 0; }
                ScheduleSave();
            }
        });

        // Transparency Toggle
        TransparencyToggle().Toggled([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            g_Settings.transparencyEnabled = TransparencyToggle().IsOn();
            TransparencyStatusText().Text(g_Loc.Get(g_Settings.transparencyEnabled ? L"Common_On" : L"Common_Off", g_Settings.transparencyEnabled ? L"On" : L"Off").c_str());
            ScheduleSave();
            SetupBackdrop();
            ApplyTheme();
        });

        // Target Theme Combo
        TargetComboBox().SelectionChanged([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            auto item = TargetComboBox().SelectedItem().try_as<ComboBoxItem>();
            if (item)
            {
                auto tag = winrt::unbox_value_or<winrt::hstring>(item.Tag(), L"Both");
                g_Settings.target = tag.c_str();
                ThemeManager::SyncObservedState();
                ScheduleSave();
                UpdateThemeStatus();
                TrayIcon::SyncUI();
                g_OverlayWindow.SyncWithSystem();
                ScheduleManager::Refresh(false);
            }
        });

        // Cooldown Slider & NumberBox sync
        CooldownSlider().ValueChanged([this](auto&&, auto&& e)
        {
            if (m_isUpdatingUI) return;
            m_isUpdatingUI = true;
            CooldownNumberBox().Value(e.NewValue());
            g_Settings.toggleDelayMs = static_cast<int>(e.NewValue());
            ScheduleSave();
            m_isUpdatingUI = false;
        });

        CooldownNumberBox().ValueChanged([this](auto&&, auto&& e)
        {
            if (m_isUpdatingUI) return;
            m_isUpdatingUI = true;
            double val = e.NewValue();
            if (std::isnan(val) || val < 0 || val > 3000)
            {
                val = std::isnan(val) ? static_cast<double>((std::clamp)(g_Settings.toggleDelayMs, 0, 3000)) : (std::clamp)(val, 0.0, 3000.0);
                CooldownNumberBox().Value(val);
            }
            CooldownSlider().Value(val);
            g_Settings.toggleDelayMs = static_cast<int>(val);
            ScheduleSave();
            m_isUpdatingUI = false;
        });

        // OSD Theme Combo
        OsdThemeComboBox().SelectionChanged([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            auto item = OsdThemeComboBox().SelectedItem().try_as<ComboBoxItem>();
            if (item)
            {
                auto tag = winrt::unbox_value_or<winrt::hstring>(item.Tag(), L"0");
                try { g_Settings.osdTheme = std::stoi(tag.c_str()); } catch (...) { g_Settings.osdTheme = 0; }
                ScheduleSave();
                g_OverlayWindow.SyncWithSystem();
            }
        });

        // OSD Timeout Slider & NumberBox sync
        OsdTimeoutSlider().ValueChanged([this](auto&&, auto&& e)
        {
            if (m_isUpdatingUI) return;
            m_isUpdatingUI = true;
            OsdTimeoutNumberBox().Value(e.NewValue());
            g_Settings.osdTimeoutMs = static_cast<int>(e.NewValue());
            ScheduleSave();
            m_isUpdatingUI = false;
        });

        OsdTimeoutNumberBox().ValueChanged([this](auto&&, auto&& e)
        {
            if (m_isUpdatingUI) return;
            m_isUpdatingUI = true;
            double val = e.NewValue();
            if (std::isnan(val) || val < 500 || val > 5000)
            {
                val = std::isnan(val) ? static_cast<double>((std::clamp)(g_Settings.osdTimeoutMs, 500, 5000)) : (std::clamp)(val, 500.0, 5000.0);
                OsdTimeoutNumberBox().Value(val);
            }
            OsdTimeoutSlider().Value(val);
            g_Settings.osdTimeoutMs = static_cast<int>(val);
            ScheduleSave();
            m_isUpdatingUI = false;
        });

        // OSD Do Not Disturb Toggle
        OsdDndToggle().Toggled([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            g_Settings.osdSuppressOnDnd = OsdDndToggle().IsOn();
            OsdDndStatusText().Text(g_Loc.Get(g_Settings.osdSuppressOnDnd ? L"Common_On" : L"Common_Off", g_Settings.osdSuppressOnDnd ? L"On" : L"Off").c_str());
            ScheduleSave();
        });

        // OSD Animation Toggle
        OsdAnimationToggle().Toggled([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            g_Settings.osdAnimationEnabled = OsdAnimationToggle().IsOn();
            OsdAnimationStatusText().Text(g_Loc.Get(g_Settings.osdAnimationEnabled ? L"Common_On" : L"Common_Off", g_Settings.osdAnimationEnabled ? L"On" : L"Off").c_str());
            ScheduleSave();
        });

        // Show Above Windows 11 OSD Toggle
        OsdAboveWinOsdToggle().Toggled([this](auto&&, auto&&)
        {
            bool on = OsdAboveWinOsdToggle().IsOn();
            OsdAboveWinOsdStatusText().Text(g_Loc.Get(on ? L"Common_On" : L"Common_Off", on ? L"On" : L"Off").c_str());
            if (m_isUpdatingUI) return;
            g_Settings.osdAboveWindowsOsd = on;
            g_OverlayWindow.RefreshOnDisplayChange();
            ScheduleSave();
        });

        // Dark Mode on Battery Toggle
        DarkOnBatteryToggle().Toggled([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            g_Settings.darkOnBattery = DarkOnBatteryToggle().IsOn();
            DarkOnBatteryStatusText().Text(g_Loc.Get(g_Settings.darkOnBattery ? L"Common_On" : L"Common_Off", g_Settings.darkOnBattery ? L"On" : L"Off").c_str());
            ScheduleSave();
            ScheduleManager::CheckPowerRules(true);
        });

        // Dark Mode on Energy Saver Toggle
        DarkOnEnergySaverToggle().Toggled([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            g_Settings.darkOnEnergySaver = DarkOnEnergySaverToggle().IsOn();
            DarkOnEnergySaverStatusText().Text(g_Loc.Get(g_Settings.darkOnEnergySaver ? L"Common_On" : L"Common_Off", g_Settings.darkOnEnergySaver ? L"On" : L"Off").c_str());
            ScheduleSave();
            ScheduleManager::CheckPowerRules(true);
        });

        // Startup Toggle
        StartupToggle().Toggled([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            if (!Config::IsInstalledInProgramFiles())
            {
                m_isUpdatingUI = true;
                StartupToggle().IsOn(false);
                m_isUpdatingUI = false;
                return;
            }
            bool desired = StartupToggle().IsOn();
            Config::SetStartWithWindows(desired);
            bool actual = Config::IsStartWithWindowsEnabled();
            if (actual != desired)
            {
                m_isUpdatingUI = true;
                StartupToggle().IsOn(actual);
                m_isUpdatingUI = false;
            }
            StartupStatusText().Text(g_Loc.Get(actual ? L"Common_On" : L"Common_Off", actual ? L"On" : L"Off").c_str());
        });

        // Import / Export Settings
        SettingsTransferInfoBar().Closed([this](auto&&, auto&&)
        {
            SettingsTransferInfoBar().Visibility(Visibility::Collapsed);
        });

        ExportSettingsButton().Click([this](auto&&, auto&&)
        {
            ExportSettingsAsync();
        });

        ImportSettingsButton().Click([this](auto&&, auto&&)
        {
            ImportSettingsAsync();
        });

        // Restore Defaults Flyout Confirm Button
        ConfirmRestoreDefaultsButton().Click([this](auto&&, auto&&)
        {
            if (RestoreDefaultsFlyout())
            {
                RestoreDefaultsFlyout().Hide();
            }

            g_Settings.ResetToDefaults();
            ScheduleSave();
            ApplySettingsReload();
        });

        // Tray Icon Mode ComboBox
        TrayIconModeComboBox().SelectionChanged([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            auto item = TrayIconModeComboBox().SelectedItem().try_as<ComboBoxItem>();
            if (item)
            {
                auto tag = winrt::unbox_value_or<winrt::hstring>(item.Tag(), L"0");
                try { g_Settings.trayIconMode = std::stoi(tag.c_str()); } catch (...) { g_Settings.trayIconMode = 0; }
                ScheduleSave();
                UpdateIconVisibility();
                TrayIcon::SyncUI();
            }
        });

        // Dual Icons Toggle
        DualIconsToggle().Toggled([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            g_Settings.dualIcons = DualIconsToggle().IsOn();
            DualIconsStatusText().Text(g_Loc.Get(g_Settings.dualIcons ? L"Common_On" : L"Common_Off", g_Settings.dualIcons ? L"On" : L"Off").c_str());
            UpdateIconVisibility();
            ScheduleSave();
            TrayIcon::SyncUI();
        });

        // Tray Icon OSD Toggle
        TrayOsdToggle().Toggled([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            g_Settings.osdIconClickEnabled = TrayOsdToggle().IsOn();
            TrayOsdStatusText().Text(g_Loc.Get(g_Settings.osdIconClickEnabled ? L"Common_On" : L"Common_Off", g_Settings.osdIconClickEnabled ? L"On" : L"Off").c_str());
            ScheduleSave();
            g_OverlayWindow.SyncWithSystem();
        });

        auto browseCustomIcon = [this](bool isDark)
        {
            std::wstring& targetFile = isDark ? g_Settings.darkIconFile : g_Settings.iconFile;
            int& targetNum = isDark ? g_Settings.darkIconNumber : g_Settings.iconNumber;
            auto result = std::make_shared<TrayIcon::PickedIconResult>();
            result->file = targetFile;
            result->number = targetNum;
            if (TrayIcon::IsBundledIcon(result->file) || result->file.empty())
            {
                wchar_t sysDir[MAX_PATH] = { 0 };
                GetSystemDirectoryW(sysDir, MAX_PATH);
                result->file = std::wstring(sysDir) + L"\\SHELL32.dll";
                result->number = isDark ? 26 : 44;
            }
            auto op = TrayIcon::PickIconFileAsync(m_hwnd, result);
            auto dq = this->DispatcherQueue();
            auto weakThis = get_weak();
            op.Completed([weakThis, isDark, result, dq](auto&& asyncInfo, auto&&)
            {
                bool ok = false;
                try { ok = asyncInfo.GetResults(); } catch (...) {}
                if (dq)
                {
                    dq.TryEnqueue([weakThis, isDark, result, ok]()
                    {
                        auto strong = weakThis.get();
                        if (!strong || strong->m_isClosing || strong->IsExiting()) return;
                        if (ok && result->picked)
                        {
                            std::wstring& tf = isDark ? g_Settings.darkIconFile : g_Settings.iconFile;
                            int& tn = isDark ? g_Settings.darkIconNumber : g_Settings.iconNumber;
                            tf = result->file;
                            tn = result->number;
                            strong->ScheduleSave();
                            strong->UpdateIconPreviews();
                            TrayIcon::SyncUI();
                        }
                        else
                        {
                            strong->UpdatePresetComboBoxSelections();
                        }
                    });
                }
            });
        };

        // Browse Light Icon (defaults to %SystemRoot%\System32\SHELL32.dll if bundled or empty)
        BrowseLightIconButton().Click([browseCustomIcon](auto&&, auto&&)
        {
            browseCustomIcon(false);
        });

        // Preset Light Icons ComboBox
        LightPresetComboBox().SelectionChanged([this, browseCustomIcon](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            int idx = LightPresetComboBox().SelectedIndex();
            constexpr int presetCount = static_cast<int>(std::size(kLightPresets));
            if (idx == presetCount)
            {
                browseCustomIcon(false);
                return;
            }
            if (idx < 0 || idx > presetCount) return;

            const auto& preset = kLightPresets[idx];
            if (_wcsicmp(preset.file, L"SHELL32.dll") == 0)
            {
                wchar_t sysDir[MAX_PATH] = { 0 };
                GetSystemDirectoryW(sysDir, MAX_PATH);
                g_Settings.iconFile = std::wstring(sysDir) + L"\\SHELL32.dll";
            }
            else
            {
                g_Settings.iconFile = preset.file;
            }
            g_Settings.iconNumber = preset.iconNumber;
            ScheduleSave();
            UpdateIconPreviews();
            TrayIcon::SyncUI();
        });

        // Browse Dark Icon (defaults to %SystemRoot%\System32\SHELL32.dll if bundled or empty)
        BrowseDarkIconButton().Click([browseCustomIcon](auto&&, auto&&)
        {
            browseCustomIcon(true);
        });

        // Preset Dark Icons ComboBox
        DarkPresetComboBox().SelectionChanged([this, browseCustomIcon](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            int idx = DarkPresetComboBox().SelectedIndex();
            constexpr int presetCount = static_cast<int>(std::size(kDarkPresets));
            if (idx == presetCount)
            {
                browseCustomIcon(true);
                return;
            }
            if (idx < 0 || idx > presetCount) return;

            const auto& preset = kDarkPresets[idx];
            if (_wcsicmp(preset.file, L"SHELL32.dll") == 0)
            {
                wchar_t sysDir[MAX_PATH] = { 0 };
                GetSystemDirectoryW(sysDir, MAX_PATH);
                g_Settings.darkIconFile = std::wstring(sysDir) + L"\\SHELL32.dll";
            }
            else
            {
                g_Settings.darkIconFile = preset.file;
            }
            g_Settings.darkIconNumber = preset.iconNumber;
            ScheduleSave();
            UpdateIconPreviews();
            TrayIcon::SyncUI();
        });

        // Hotkey Toggle
        HotkeyToggle().Toggled([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            g_Settings.hotkeyEnabled = HotkeyToggle().IsOn();
            HotkeyStatusText().Text(g_Loc.Get(g_Settings.hotkeyEnabled ? L"Common_On" : L"Common_Off", g_Settings.hotkeyEnabled ? L"On" : L"Off").c_str());
            ScheduleSave();
            if (g_Settings.hotkeyEnabled || g_Settings.forceHotkeysEnabled) HotkeyManager::Register();
            else HotkeyManager::Unregister();
            UpdateHotkeyVisibility();
        });

        // Hotkey OSD Toggle
        HotkeyOsdToggle().Toggled([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            g_Settings.osdHotkeyEnabled = HotkeyOsdToggle().IsOn();
            HotkeyOsdStatusText().Text(g_Loc.Get(g_Settings.osdHotkeyEnabled ? L"Common_On" : L"Common_Off", g_Settings.osdHotkeyEnabled ? L"On" : L"Off").c_str());
            ScheduleSave();
            g_OverlayWindow.SyncWithSystem();
        });

        auto toggleCapture = [this](int target)
        {
            if (m_isCapturing && m_captureTarget == target)
            {
                StopCapture();
            }
            else
            {
                StartCapture(target);
            }
        };

        // Force Dark / Light Hotkeys Toggle
        ForceHotkeysToggle().Toggled([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            g_Settings.forceHotkeysEnabled = ForceHotkeysToggle().IsOn();
            ForceHotkeysStatusText().Text(g_Loc.Get(g_Settings.forceHotkeysEnabled ? L"Common_On" : L"Common_Off", g_Settings.forceHotkeysEnabled ? L"On" : L"Off").c_str());
            ScheduleSave();
            if (g_Settings.hotkeyEnabled || g_Settings.forceHotkeysEnabled) HotkeyManager::Register();
            else HotkeyManager::Unregister();
            UpdateHotkeyVisibility();
        });

        // Force Hotkey OSD Toggle
        ForceHotkeyOsdToggle().Toggled([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            g_Settings.osdForceHotkeyEnabled = ForceHotkeyOsdToggle().IsOn();
            ForceHotkeyOsdStatusText().Text(g_Loc.Get(g_Settings.osdForceHotkeyEnabled ? L"Common_On" : L"Common_Off", g_Settings.osdForceHotkeyEnabled ? L"On" : L"Off").c_str());
            ScheduleSave();
            g_OverlayWindow.SyncWithSystem();
        });

        // Hotkey Capture Buttons
        CaptureHotkeyButton().Click([toggleCapture](auto&&, auto&&) { toggleCapture(0); });
        CaptureDarkHotkeyButton().Click([toggleCapture](auto&&, auto&&) { toggleCapture(1); });
        CaptureLightHotkeyButton().Click([toggleCapture](auto&&, auto&&) { toggleCapture(2); });

        // Reset Hotkeys Button
        ResetHotkeysButton().Click([this](auto&&, auto&&)
        {
            StopCapture();
            g_Settings.hotkey = L"^!t";
            g_Settings.darkHotkey = L"^!d";
            g_Settings.lightHotkey = L"^!l";
            ScheduleSave();
            UpdateHotkeyButtonPreviews();
            if (g_Settings.hotkeyEnabled || g_Settings.forceHotkeysEnabled) HotkeyManager::Register();
            UpdateHotkeyVisibility();
        });

        // Schedule Mode ComboBox
        ScheduleModeComboBox().SelectionChanged([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            auto item = ScheduleModeComboBox().SelectedItem().try_as<ComboBoxItem>();
            if (item)
            {
                auto tag = winrt::unbox_value_or<winrt::hstring>(item.Tag(), L"0");
                try { g_Settings.scheduleMode = std::stoi(tag.c_str()); } catch (...) { g_Settings.scheduleMode = 0; }
                ScheduleSave();
                UpdateScheduleVisibility();
                ScheduleManager::Refresh(true);
            }
        });

        // Schedule Show OSD Toggle
        ScheduleShowOsdToggle().Toggled([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            g_Settings.scheduleShowOsd = ScheduleShowOsdToggle().IsOn();
            ScheduleShowOsdStatusText().Text(g_Loc.Get(g_Settings.scheduleShowOsd ? L"Common_On" : L"Common_Off", g_Settings.scheduleShowOsd ? L"On" : L"Off").c_str());
            ScheduleSave();
            g_OverlayWindow.SyncWithSystem();
        });

        // Defer Scheduled Switch in Fullscreen / Presentation Toggle
        ScheduleDeferFullscreenToggle().Toggled([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            g_Settings.scheduleDeferFullscreen = ScheduleDeferFullscreenToggle().IsOn();
            ScheduleDeferFullscreenStatusText().Text(g_Loc.Get(g_Settings.scheduleDeferFullscreen ? L"Common_On" : L"Common_Off", g_Settings.scheduleDeferFullscreen ? L"On" : L"Off").c_str());
            ScheduleSave();
            ScheduleManager::Refresh(false);
        });

        // Custom Schedule TimePickers
        ScheduleLightTimePicker().TimeChanged([this](auto&&, auto&& e)
        {
            if (m_isUpdatingUI) return;
            auto ts = e.NewTime();
            if (ts.count() < 0) return;
            int64_t totalSec = ts.count() / 10000000LL;
            g_Settings.scheduleLightHour = static_cast<int>((totalSec / 3600) % 24);
            g_Settings.scheduleLightMinute = static_cast<int>((totalSec / 60) % 60);
            ScheduleSave();
            ScheduleManager::Refresh(true);
        });

        ScheduleDarkTimePicker().TimeChanged([this](auto&&, auto&& e)
        {
            if (m_isUpdatingUI) return;
            auto ts = e.NewTime();
            if (ts.count() < 0) return;
            int64_t totalSec = ts.count() / 10000000LL;
            g_Settings.scheduleDarkHour = static_cast<int>((totalSec / 3600) % 24);
            g_Settings.scheduleDarkMinute = static_cast<int>((totalSec / 60) % 60);
            ScheduleSave();
            ScheduleManager::Refresh(true);
        });

        // Solar Coordinates NumberBoxes
        LatitudeNumberBox().ValueChanged([this](auto&&, auto&& e)
        {
            if (m_isUpdatingUI) return;
            double val = e.NewValue();
            if (!std::isnan(val) && val >= -90.0 && val <= 90.0)
            {
                ++s_locationDetectGen;
                g_Settings.scheduleLatitude = val;
                ScheduleSave();
                LocationPresetComboBox().SelectedIndex(-1);
                UpdateDetectedLocationText();
                UpdateSunPreview();
                ScheduleManager::Refresh(true);
            }
            else
            {
                m_isUpdatingUI = true;
                LatitudeNumberBox().Value(g_Settings.scheduleLatitude);
                m_isUpdatingUI = false;
            }
        });

        LongitudeNumberBox().ValueChanged([this](auto&&, auto&& e)
        {
            if (m_isUpdatingUI) return;
            double val = e.NewValue();
            if (!std::isnan(val) && val >= -180.0 && val <= 180.0)
            {
                ++s_locationDetectGen;
                g_Settings.scheduleLongitude = val;
                ScheduleSave();
                LocationPresetComboBox().SelectedIndex(-1);
                UpdateDetectedLocationText();
                UpdateSunPreview();
                ScheduleManager::Refresh(true);
            }
            else
            {
                m_isUpdatingUI = true;
                LongitudeNumberBox().Value(g_Settings.scheduleLongitude);
                m_isUpdatingUI = false;
            }
        });

        // Sun Source ComboBox (0 = Location service, 1 = Geographic coordinates)
        SunSourceComboBox().SelectionChanged([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            auto item = SunSourceComboBox().SelectedItem().try_as<ComboBoxItem>();
            if (item && item.Tag())
            {
                int val = _wtoi(winrt::unbox_value<winrt::hstring>(item.Tag()).c_str());
                g_Settings.scheduleSunSource = val;
                ScheduleSave();
                UpdateScheduleVisibility();
                if (val == 0)
                {
                    DetectLocationAsync();
                }
                else
                {
                    ++s_locationDetectGen;
                    DetectLocationButton().IsEnabled(true);
                    DetectLocationBtnText().Text(g_Loc.Get(L"Schedule_DetectLocation", L"Detect"));
                    UpdateSunPreview();
                    ScheduleManager::Refresh(true);
                }
            }
        });

        // Detect Location Button
        DetectLocationButton().Click([this](auto&&, auto&&)
        {
            DetectLocationAsync();
        });

        // Refresh Sun Times Button
        RefreshSunTimesButton().Click([this](auto&&, auto&&)
        {
            UpdateSunPreview();
        });

        // Quick Location Presets ComboBox
        LocationPresetComboBox().SelectionChanged([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            int idx = LocationPresetComboBox().SelectedIndex();
            if (idx >= 0 && idx < static_cast<int>(s_cityPresets.size()))
            {
                ++s_locationDetectGen;
                m_isUpdatingUI = true;
                g_Settings.scheduleLatitude = s_cityPresets[idx].lat;
                g_Settings.scheduleLongitude = s_cityPresets[idx].lon;
                LatitudeNumberBox().Value(g_Settings.scheduleLatitude);
                LongitudeNumberBox().Value(g_Settings.scheduleLongitude);
                ScheduleSave();
                m_isUpdatingUI = false;

                LocationStatusInfoBar().IsOpen(false);
                LocationStatusInfoBar().Visibility(Visibility::Collapsed);

                UpdateDetectedLocationText();
                UpdateSunPreview();
                ScheduleManager::Refresh(true);
            }
        });

        // Sunrise Offset NumberBox
        SunriseOffsetNumberBox().ValueChanged([this](auto&&, auto&& e)
        {
            if (m_isUpdatingUI) return;
            double val = e.NewValue();
            if (!std::isnan(val) && val >= -180.0 && val <= 180.0)
            {
                int intVal = static_cast<int>(std::round(val));
                g_Settings.scheduleSunriseOffset = intVal;
                if (val != static_cast<double>(intVal))
                {
                    m_isUpdatingUI = true;
                    SunriseOffsetNumberBox().Value(static_cast<double>(intVal));
                    m_isUpdatingUI = false;
                }
                ScheduleSave();
                UpdateSunPreview();
                ScheduleManager::Refresh(true);
            }
            else
            {
                m_isUpdatingUI = true;
                SunriseOffsetNumberBox().Value(g_Settings.scheduleSunriseOffset);
                m_isUpdatingUI = false;
            }
        });

        // Sunset Offset NumberBox
        SunsetOffsetNumberBox().ValueChanged([this](auto&&, auto&& e)
        {
            if (m_isUpdatingUI) return;
            double val = e.NewValue();
            if (!std::isnan(val) && val >= -180.0 && val <= 180.0)
            {
                int intVal = static_cast<int>(std::round(val));
                g_Settings.scheduleSunsetOffset = intVal;
                if (val != static_cast<double>(intVal))
                {
                    m_isUpdatingUI = true;
                    SunsetOffsetNumberBox().Value(static_cast<double>(intVal));
                    m_isUpdatingUI = false;
                }
                ScheduleSave();
                UpdateSunPreview();
                ScheduleManager::Refresh(true);
            }
            else
            {
                m_isUpdatingUI = true;
                SunsetOffsetNumberBox().Value(g_Settings.scheduleSunsetOffset);
                m_isUpdatingUI = false;
            }
        });

        // Auto Updater controls
        AutoCheckUpdatesToggle().Toggled([this](auto&&, auto&&)
        {
            if (m_isUpdatingUI) return;
            bool on = AutoCheckUpdatesToggle().IsOn();
            g_Settings.autoCheckUpdates = on;
            AutoCheckUpdatesStatusText().Text(on ? g_Loc.Get(L"Common_On", L"On") : g_Loc.Get(L"Common_Off", L"Off"));
            g_Settings.Save();
        });

        UpdateStatusInfoBar().Closed([this](auto&&, auto&&)
        {
            UpdateStatusInfoBar().Margin({ 0, 0, 0, 0 });
        });

        CheckUpdatesButton().Click([this](auto&&, auto&&)
        {
            StartUpdateCheck(true);
        });

        DownloadInstallUpdateButton().Click([this](auto&&, auto&&)
        {
            StartUpdateDownloadAndInstall();
        });

        OpenReleasePageButton().Click([this](auto&&, auto&&)
        {
            if (!m_availableUpdate.htmlUrl.empty() && IsSafeWebUrl(m_availableUpdate.htmlUrl))
            {
                ShellExecuteW(nullptr, L"open", m_availableUpdate.htmlUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
            else
            {
                ShellExecuteW(nullptr, L"open", L"https://github.com/andris155/ClickDarkMode/releases", nullptr, nullptr, SW_SHOWNORMAL);
            }
        });

        SkipUpdateButton().Click([this](auto&&, auto&&)
        {
            if (m_updateDownloadInProgress || UpdateManager::IsUpdateDownloadInProgress()) return;
            if (!m_availableUpdate.version.empty())
            {
                g_Settings.skippedUpdateVersion = m_availableUpdate.version;
                g_Settings.Save();
            }
            UpdateManager::ClearPendingBackgroundUpdate();
            m_hasAvailableUpdate = false;
            UpdateAvailableCard().Visibility(Visibility::Collapsed);
            UpdateStatusInfoBar().IsOpen(false);
        });
    }

    void SettingsWindow::PopulateLanguageList()
    {
        m_isUpdatingUI = true;

        auto langs = g_Loc.GetAvailableLanguages();
        auto items = winrt::single_threaded_observable_vector<winrt::hstring>();
        int selectedIndex = 0;
        for (size_t i = 0; i < langs.size(); ++i)
        {
            std::wstring display = langs[i].displayName;
            if (langs[i].code == L"default")
            {
                display = g_Loc.Get(L"Lang_FollowWindows", L"Follow Windows");
                std::wstring winLang = g_Loc.GetWindowsDisplayLanguage();
                if (!winLang.empty())
                {
                    display += L" (" + winLang + L")";
                }
            }
            items.Append(winrt::hstring(display));
            if (_wcsicmp(langs[i].code.c_str(), g_Settings.language.c_str()) == 0)
            {
                selectedIndex = static_cast<int>(i);
            }
        }

        LanguageComboBox().ItemsSource(items);
        LanguageComboBox().SelectedIndex(selectedIndex);
        m_isUpdatingUI = false;
    }

    void SettingsWindow::RefreshComboBoxSelections()
    {
        m_isUpdatingUI = true;
        auto refresh = [](winrt::Microsoft::UI::Xaml::Controls::ComboBox const& cb)
        {
            if (!cb) return;
            int sel = cb.SelectedIndex();
            if (sel >= 0)
            {
                cb.SelectedIndex(-1);
                cb.SelectedIndex(sel);
            }
        };
        refresh(AppThemeComboBox());
        refresh(TrayMenuThemeComboBox());
        refresh(OsdThemeComboBox());
        refresh(TargetComboBox());
        refresh(TrayIconModeComboBox());
        refresh(LightPresetComboBox());
        refresh(DarkPresetComboBox());
        refresh(ScheduleModeComboBox());
        refresh(SunSourceComboBox());
        m_isUpdatingUI = false;
    }

    void SettingsWindow::UpdateLocalizedStrings()
    {
        AppTitleBar().Title(g_Loc.Get(L"App_Title", L"ClickDarkMode"));
        if (m_appWindow) m_appWindow.Title(g_Loc.Get(L"App_Title", L"ClickDarkMode"));
        if (m_hwnd) SetWindowTextW(m_hwnd, g_Loc.Get(L"App_Title", L"ClickDarkMode").c_str());
        SettingsSearchBox().PlaceholderText(g_Loc.Get(L"Search_Placeholder", L"Search settings"));
        SearchResultsHeaderTitle().Text(g_Loc.Get(L"SearchResults_Title", L"Search Results"));
        SearchResultsEmptyText().Text(g_Loc.Get(L"Search_NoResults", L"No results found"));
        if (m_isShowingSearchResults)
        {
            std::wstring subtitleFmt = g_Loc.Get(L"SearchResults_Subtitle", L"Showing results for \"{0}\"");
            size_t ph = subtitleFmt.find(L"{0}");
            if (ph != std::wstring::npos)
            {
                subtitleFmt.replace(ph, 3, m_lastSearchQuery);
            }
            SearchResultsHeaderSubtitle().Text(subtitleFmt);
        }

        NavItemGeneral().Content(winrt::box_value(g_Loc.Get(L"Tab_General", L"General")));
        NavItemTray().Content(winrt::box_value(g_Loc.Get(L"Tab_TrayIcon", L"Tray Icon")));
        NavItemShortcuts().Content(winrt::box_value(g_Loc.Get(L"Tab_Hotkey", L"Shortcuts")));
        NavItemSchedule().Content(winrt::box_value(g_Loc.Get(L"Tab_Schedule", L"Schedule")));
        NavItemOsd().Content(winrt::box_value(g_Loc.Get(L"Tab_Osd", L"OSD")));
        NavItemAbout().Content(winrt::box_value(g_Loc.Get(L"Tab_About", L"About")));

        GeneralHeaderTitle().Text(g_Loc.Get(L"Gen_HeaderTitle", L"General Settings"));
        GeneralHeaderSubtitle().Text(g_Loc.Get(L"Gen_HeaderSubtitle", L"Windows 11 Apps & System Theme Switcher"));
        AppearanceSectionTitle().Text(g_Loc.Get(L"Gen_AppearanceSection", L"Appearance"));
        LanguageTitleText().Text(g_Loc.Get(L"Gen_Language", L"Language"));
        LanguageDescText().Text(g_Loc.Get(L"Gen_LanguageDesc", L"Select application display language. If unsupported, English is used."));
        AppThemeTitleText().Text(g_Loc.Get(L"Gen_AppTheme", L"Application Theme"));
        AppThemeDescText().Text(g_Loc.Get(L"Gen_AppThemeDesc", L"Select the color theme for settings and flyout surfaces"));
        AppThemeItemFollow().Content(winrt::box_value(g_Loc.Get(L"Gen_AppTheme_Follow", L"Follow Windows (app)")));
        AppThemeItemDark().Content(winrt::box_value(g_Loc.Get(L"Gen_AppTheme_Dark", L"Dark")));
        AppThemeItemLight().Content(winrt::box_value(g_Loc.Get(L"Gen_AppTheme_Light", L"Light")));

        TrayMenuThemeTitleText().Text(g_Loc.Get(L"Gen_TrayMenuTheme", L"Tray Menu Theme"));
        TrayMenuThemeDescText().Text(g_Loc.Get(L"Gen_TrayMenuThemeDesc", L"Select the color theme for the notification area tray right-click menu"));
        TrayMenuThemeItemFollow().Content(winrt::box_value(g_Loc.Get(L"Gen_TrayMenuTheme_Follow", L"Follow Windows (system)")));
        TrayMenuThemeItemDark().Content(winrt::box_value(g_Loc.Get(L"Gen_AppTheme_Dark", L"Dark")));
        TrayMenuThemeItemLight().Content(winrt::box_value(g_Loc.Get(L"Gen_AppTheme_Light", L"Light")));
        TransparencyTitleText().Text(g_Loc.Get(L"Gen_Transparency", L"Mica Transparency"));
        TransparencyDescText().Text(g_Loc.Get(L"Gen_TransparencyDesc", L"Enable modern Windows 11 translucent Mica backdrop"));

        TargetSectionTitle().Text(g_Loc.Get(L"Gen_TargetSection", L"Target Theme"));
        TargetTitleText().Text(g_Loc.Get(L"Gen_TargetTheme", L"Theme Switch Mode"));
        TargetDescText().Text(g_Loc.Get(L"Gen_TargetDesc", L"Choose whether switching applies to Apps, Windows System UI (Taskbar/Start), or Both"));
        TargetItemBoth().Content(winrt::box_value(g_Loc.Get(L"Gen_TargetBoth", L"Both (Apps & Windows)")));
        TargetItemApps().Content(winrt::box_value(g_Loc.Get(L"Gen_TargetApps", L"Apps Only")));
        TargetItemSystem().Content(winrt::box_value(g_Loc.Get(L"Gen_TargetSystem", L"Windows Only")));

        BehaviorSectionTitle().Text(g_Loc.Get(L"Gen_BehaviorSection", L"Toggle Behavior"));
        CooldownTitleText().Text(g_Loc.Get(L"Gen_CooldownLabel", L"Accidental Click Cooldown (ms)"));
        CooldownDescText().Text(g_Loc.Get(L"Gen_CooldownDesc", L"Ignores clicks occurring within this delay to prevent rapid double-toggling"));

        OsdHeaderTitle().Text(g_Loc.Get(L"Osd_HeaderTitle", L"OSD Settings"));
        OsdHeaderSubtitle().Text(g_Loc.Get(L"Osd_HeaderSubtitle", L"Customize the appearance and behavior of the on-screen display banner"));
        OsdSectionTitle().Text(g_Loc.Get(L"Gen_OsdSection", L"On-Screen Display (OSD)"));
        OsdThemeTitleText().Text(g_Loc.Get(L"Gen_OsdTheme", L"OSD Theme"));
        OsdThemeDescText().Text(g_Loc.Get(L"Gen_OsdThemeDesc", L"Select the color theme for the on-screen display banner"));
        OsdThemeItemFollow().Content(winrt::box_value(g_Loc.Get(L"Gen_OsdTheme_Follow", L"Follow the theme")));
        OsdThemeItemDark().Content(winrt::box_value(g_Loc.Get(L"Gen_OsdTheme_Dark", L"Dark")));
        OsdThemeItemLight().Content(winrt::box_value(g_Loc.Get(L"Gen_OsdTheme_Light", L"Light")));
        OsdTimeoutTitleText().Text(g_Loc.Get(L"Gen_OsdTimeoutTitle", L"Hide Time (ms)"));
        OsdTimeoutDescText().Text(g_Loc.Get(L"Gen_OsdTimeoutDesc", L"Auto-hide timeout for on-screen banner overlay"));
        OsdDndTitleText().Text(g_Loc.Get(L"Gen_OsdDnd", L"Suppress in Do Not Disturb"));
        OsdDndDescText().Text(g_Loc.Get(L"Gen_OsdDndDesc", L"Do not show on-screen display when Windows Do Not Disturb or Focus Assist is active"));
        OsdDndStatusText().Text(g_Loc.Get(OsdDndToggle().IsOn() ? L"Common_On" : L"Common_Off", OsdDndToggle().IsOn() ? L"On" : L"Off").c_str());
        OsdAnimationTitleText().Text(g_Loc.Get(L"Gen_OsdAnimation", L"Show OSD Animation"));
        OsdAnimationDescText().Text(g_Loc.Get(L"Gen_OsdAnimationDesc", L"Animate the on-screen display banner with a smooth slide effect"));
        OsdAnimationStatusText().Text(g_Loc.Get(OsdAnimationToggle().IsOn() ? L"Common_On" : L"Common_Off", OsdAnimationToggle().IsOn() ? L"On" : L"Off").c_str());
        OsdAboveWinOsdTitleText().Text(g_Loc.Get(L"Gen_OsdAboveWinOsd", L"Show Above Windows 11 OSD"));
        OsdAboveWinOsdDescText().Text(g_Loc.Get(L"Gen_OsdAboveWinOsdDesc", L"Position the on-screen display above the default Windows 11 volume and brightness overlay"));
        OsdAboveWinOsdStatusText().Text(g_Loc.Get(OsdAboveWinOsdToggle().IsOn() ? L"Common_On" : L"Common_Off", OsdAboveWinOsdToggle().IsOn() ? L"On" : L"Off").c_str());

        PowerSectionTitle().Text(g_Loc.Get(L"Gen_PowerSection", L"Power & Battery"));
        DarkOnBatteryTitleText().Text(g_Loc.Get(L"Gen_DarkOnBattery", L"Dark mode on battery"));
        DarkOnBatteryDescText().Text(g_Loc.Get(L"Gen_DarkOnBatteryDesc", L"Switch to dark mode when the device runs only on battery"));
        DarkOnBatteryStatusText().Text(g_Loc.Get(DarkOnBatteryToggle().IsOn() ? L"Common_On" : L"Common_Off", DarkOnBatteryToggle().IsOn() ? L"On" : L"Off").c_str());
        DarkOnEnergySaverTitleText().Text(g_Loc.Get(L"Gen_DarkOnEnergySaver", L"Dark mode on energy saver"));
        DarkOnEnergySaverDescText().Text(g_Loc.Get(L"Gen_DarkOnEnergySaverDesc", L"Switch to dark mode when Windows Energy Saver is enabled"));
        DarkOnEnergySaverStatusText().Text(g_Loc.Get(DarkOnEnergySaverToggle().IsOn() ? L"Common_On" : L"Common_Off", DarkOnEnergySaverToggle().IsOn() ? L"On" : L"Off").c_str());

        StartupSectionTitle().Text(g_Loc.Get(L"Gen_StartupSection", L"Startup & Maintenance"));
        StartupTitleText().Text(g_Loc.Get(L"Gen_StartWithWindows", L"Start with Windows"));
        bool isInstalled = Config::IsInstalledInProgramFiles();
        if (isInstalled)
        {
            StartupDescText().Text(g_Loc.Get(L"Gen_StartWithWindowsDesc", L"Launch ClickDarkMode automatically when Windows starts"));
            StartupToggle().IsEnabled(true);
        }
        else
        {
            StartupDescText().Text(g_Loc.Get(L"Gen_StartWithWindows_NotInstalled", L"Launch ClickDarkMode automatically when Windows starts (Available when installed in Program Files)"));
            StartupToggle().IsEnabled(false);
        }
        StartupStatusText().Text(g_Loc.Get(StartupToggle().IsOn() ? L"Common_On" : L"Common_Off", StartupToggle().IsOn() ? L"On" : L"Off").c_str());
        ImportExportTitleText().Text(g_Loc.Get(L"Gen_ImportExport", L"Import / Export Settings"));
        ImportExportDescText().Text(g_Loc.Get(L"Gen_ImportExportDesc", L"Back up your settings to a file or restore them from a previous backup"));
        ImportSettingsBtnText().Text(g_Loc.Get(L"Gen_ImportSettings", L"Import"));
        ExportSettingsBtnText().Text(g_Loc.Get(L"Gen_ExportSettings", L"Export"));
        RestoreDefaultsTitleText().Text(g_Loc.Get(L"Gen_RestoreDefaults", L"Restore Defaults"));
        RestoreDefaultsDescText().Text(g_Loc.Get(L"Gen_RestoreDefaultsDesc", L"Reset all settings to initial factory defaults"));
        RestoreDefaultsButton().Content(winrt::box_value(g_Loc.Get(L"Gen_RestoreDefaults", L"Restore Defaults")));
        RestoreConfirmText().Text(g_Loc.Get(L"Gen_RestoreConfirmText", L"All settings will be reset. Do you want to continue?"));
        ConfirmRestoreDefaultsButton().Content(winrt::box_value(g_Loc.Get(L"Gen_RestoreConfirmBtn", L"Yes, reset settings")));

        TrayHeaderTitle().Text(g_Loc.Get(L"Icon_HeaderTitle", L"Tray Icon Settings"));
        TrayHeaderSubtitle().Text(g_Loc.Get(L"Icon_HeaderSubtitle", L"Customize system notification area tray icons"));
        IconModeSectionTitle().Text(g_Loc.Get(L"Icon_BehaviorSection", L"Icon Behavior"));
        TrayIconModeTitleText().Text(g_Loc.Get(L"Icon_TrayIconMode", L"Tray Icon"));
        TrayIconModeDescText().Text(g_Loc.Get(L"Icon_TrayIconModeDesc", L"Select tray icon appearance mode"));
        TrayIconModeItemFollow().Content(winrt::box_value(g_Loc.Get(L"Icon_TrayIconMode_Follow", L"Follow Windows (system)")));
        TrayIconModeItemCustom().Content(winrt::box_value(g_Loc.Get(L"Icon_TrayIconMode_Custom", L"Custom")));
        TrayIconModeItemDisabled().Content(winrt::box_value(g_Loc.Get(L"Icon_TrayIconMode_Disabled", L"Disabled")));
        DualIconsTitleText().Text(g_Loc.Get(L"Icon_DualCheckbox", L"Use Separate Icons"));
        DualIconsDescText().Text(g_Loc.Get(L"Icon_DualDesc", L"Display distinct tray icons for Light and Dark modes to indicate current status"));
        TrayOsdTitleText().Text(g_Loc.Get(L"Icon_ShowOsd", L"Show On-Screen Display (OSD)"));
        TrayOsdDescText().Text(g_Loc.Get(L"Icon_ShowOsdDesc", L"Display a floating notification banner when clicking the tray icon"));
        LightIconSectionTitle().Text(g_Loc.Get(L"Icon_LightGroup", L"Light Mode Icon"));
        LightIconTitleText().Text(g_Settings.dualIcons
            ? g_Loc.Get(L"Icon_LightModeIcon", L"Light Mode Icon")
            : g_Loc.Get(L"Icon_CustomIcon", L"Custom Icon"));
        LightIconPathText().Text(g_Loc.Get(L"Icon_LightDesc", L"Choose a preset icon or browse for a custom icon file"));
        BrowseLightIconButton().Content(winrt::box_value(g_Loc.Get(L"Icon_Browse", L"Browse...")));
        LightPresetComboBox().PlaceholderText(g_Loc.Get(L"Icon_SelectPreset", L"Select preset..."));
        {
            bool prev = m_isUpdatingUI;
            m_isUpdatingUI = true;
            PopulatePresetComboBox(LightPresetComboBox(), kLightPresets);
            m_isUpdatingUI = prev;
        }

        DarkIconSectionTitle().Text(g_Loc.Get(L"Icon_DarkGroup", L"Dark Mode Icon"));
        DarkIconTitleText().Text(g_Loc.Get(L"Icon_DarkGroup", L"Dark Mode Icon"));
        DarkIconPathText().Text(g_Loc.Get(L"Icon_DarkDesc", L"Choose a preset icon or browse for a custom icon file in dark mode"));
        BrowseDarkIconButton().Content(winrt::box_value(g_Loc.Get(L"Icon_Browse", L"Browse...")));
        DarkPresetComboBox().PlaceholderText(g_Loc.Get(L"Icon_SelectPreset", L"Select preset..."));
        {
            bool prev = m_isUpdatingUI;
            m_isUpdatingUI = true;
            PopulatePresetComboBox(DarkPresetComboBox(), kDarkPresets);
            m_isUpdatingUI = prev;
        }
        UpdatePresetComboBoxSelections();

        ShortcutsHeaderTitle().Text(g_Loc.Get(L"Hk_HeaderTitle", L"Shortcut Settings"));
        ShortcutsHeaderSubtitle().Text(g_Loc.Get(L"Hk_HeaderSubtitle", L"Configure global keyboard shortcuts to toggle theme anywhere"));
        GlobalShortcutSectionTitle().Text(g_Loc.Get(L"Hk_GlobalSection", L"Global Shortcut"));
        HotkeyEnableTitleText().Text(g_Loc.Get(L"Hk_EnableShortcut", L"Enable Shortcut"));
        HotkeyEnableDescText().Text(g_Loc.Get(L"Hk_EnableDesc", L"Press a keyboard shortcut combination anytime to toggle theme immediately"));
        HotkeyCombinationTitleText().Text(g_Loc.Get(L"Hk_CombinationLabel", L"Shortcut Combination"));
        HotkeyCombinationDescText().Text(g_Loc.Get(L"Hk_CombinationDesc", L"Click the button and press your desired key combination"));
        ForceHotkeysTitleText().Text(g_Loc.Get(L"Hk_ForceHotkeysTitle", L"Force Dark / Light Shortcuts"));
        ForceHotkeysDescText().Text(g_Loc.Get(L"Hk_ForceHotkeysDesc", L"Enable separate shortcuts to switch directly to Dark or Light mode"));
        DarkHotkeyCombinationTitleText().Text(g_Loc.Get(L"Hk_DarkCombinationLabel", L"Force Dark Mode Shortcut"));
        DarkHotkeyCombinationDescText().Text(g_Loc.Get(L"Hk_DarkCombinationDesc", L"Shortcut to switch directly to Dark Mode"));
        LightHotkeyCombinationTitleText().Text(g_Loc.Get(L"Hk_LightCombinationLabel", L"Force Light Mode Shortcut"));
        LightHotkeyCombinationDescText().Text(g_Loc.Get(L"Hk_LightCombinationDesc", L"Shortcut to switch directly to Light Mode"));
        HotkeyOsdTitleText().Text(g_Loc.Get(L"Hk_ShowOsd", L"Show On-Screen Display (OSD)"));
        HotkeyOsdDescText().Text(g_Loc.Get(L"Hk_ShowOsdDesc", L"Display a floating notification banner when toggling theme with shortcut"));
        ForceHotkeyOsdTitleText().Text(g_Loc.Get(L"Hk_ShowOsd", L"Show On-Screen Display (OSD)"));
        ForceHotkeyOsdDescText().Text(g_Loc.Get(L"Hk_ForceShowOsdDesc", L"Display a floating notification banner when switching with Force Dark / Light shortcuts"));
        ResetShortcutsTitleText().Text(g_Loc.Get(L"Hk_ResetShortcutsTitle", L"Reset Shortcuts"));
        ResetShortcutsDescText().Text(g_Loc.Get(L"Hk_ResetShortcutsDesc", L"Restore shortcut to default (Ctrl + Alt + T)"));
        ResetHotkeysButton().Content(winrt::box_value(g_Loc.Get(L"Hk_ResetShortcutsBtn", L"Reset Hotkeys")));

        ScheduleHeaderTitle().Text(g_Loc.Get(L"Schedule_HeaderTitle", L"Schedule Settings"));
        ScheduleHeaderSubtitle().Text(g_Loc.Get(L"Schedule_HeaderSubtitle", L"Automatically transition between Light and Dark themes based on time or solar position"));
        ScheduleModeSectionTitle().Text(g_Loc.Get(L"Schedule_ModeSection", L"Schedule Mode"));
        ScheduleModeTitleText().Text(g_Loc.Get(L"Schedule_ModeTitle", L"Automatic Theme Switching"));
        ScheduleModeDescText().Text(g_Loc.Get(L"Schedule_ModeDesc", L"Choose whether themes change automatically by custom schedule or solar position"));
        ScheduleModeItemDisabled().Content(winrt::box_value(g_Loc.Get(L"Schedule_Mode_Disabled", L"Disabled (Manual only)")));
        ScheduleModeItemCustom().Content(winrt::box_value(g_Loc.Get(L"Schedule_Mode_Custom", L"Custom Time Schedule")));
        ScheduleModeItemSun().Content(winrt::box_value(g_Loc.Get(L"Schedule_Mode_Sun", L"Sunrise / Sunset Sync")));

        ScheduleShowOsdTitleText().Text(g_Loc.Get(L"Schedule_ShowOsd", L"Show OSD On Scheduled Switch"));
        ScheduleShowOsdDescText().Text(g_Loc.Get(L"Schedule_ShowOsdDesc", L"Display the on-screen visual feedback banner when an automatic transition occurs"));
        ScheduleDeferFullscreenTitleText().Text(g_Loc.Get(L"Schedule_DeferFullscreen", L"Defer in Fullscreen / Presentation"));
        ScheduleDeferFullscreenDescText().Text(g_Loc.Get(L"Schedule_DeferFullscreenDesc", L"Delay automatic theme switches while a fullscreen app, game, or presentation is active"));

        CustomScheduleSectionTitle().Text(g_Loc.Get(L"Schedule_CustomSection", L"Custom Time Schedule"));
        ScheduleLightStartTitleText().Text(g_Loc.Get(L"Schedule_LightStart", L"Light Mode Start Time"));
        ScheduleLightStartDescText().Text(g_Loc.Get(L"Schedule_LightStartDesc", L"Time of day when the system switches to Light Theme"));
        ScheduleDarkStartTitleText().Text(g_Loc.Get(L"Schedule_DarkStart", L"Dark Mode Start Time"));
        ScheduleDarkStartDescText().Text(g_Loc.Get(L"Schedule_DarkStartDesc", L"Time of day when the system switches to Dark Theme"));

        SunScheduleSectionTitle().Text(g_Loc.Get(L"Schedule_SunSection", L"Sunrise / Sunset Sync"));
        SunPreviewTitleText().Text(g_Loc.Get(L"Schedule_SunPreviewTitle", L"Today's Solar Times"));
        RefreshSunTimesButton().Content(winrt::box_value(g_Loc.Get(L"Schedule_Refresh", L"Refresh")));

        SunSourceTitleText().Text(g_Loc.Get(L"Schedule_SunSourceTitle", L"Solar Location Source"));
        SunSourceDescText().Text(g_Loc.Get(L"Schedule_SunSourceDesc", L"Select whether to use Windows Location service or manual geographic coordinates"));
        SunSourceItemLocationService().Content(winrt::box_value(g_Loc.Get(L"Schedule_SunSourceLocationService", L"Location service")));
        SunSourceItemCoordinates().Content(winrt::box_value(g_Loc.Get(L"Schedule_SunSourceCoordinates", L"Geographic coordinates")));

        DetectLocationTitleText().Text(g_Loc.Get(L"Schedule_DetectTitle", L"Auto-Detect Location"));
        DetectLocationDescText().Text(g_Loc.Get(L"Schedule_DetectDesc", L"Detect current geographic coordinates using Windows Location"));
        DetectLocationBtnText().Text(g_Loc.Get(L"Schedule_DetectLocation", L"Detect"));
        ToolTipService::SetToolTip(DetectLocationButton(), winrt::box_value(g_Loc.Get(L"Schedule_DetectTooltip", L"Detect current coordinates using Windows Location")));

        SunPresetTitleText().Text(g_Loc.Get(L"Schedule_SunPresetTitle", L"Quick Location Presets"));
        SunPresetDescText().Text(g_Loc.Get(L"Schedule_SunPresetDesc", L"Quickly fill coordinates for major regions"));
        LocationPresetComboBox().PlaceholderText(g_Loc.Get(L"Schedule_PresetSelectPlaceholder", L"Select a city preset..."));

        LatitudeTitleText().Text(g_Loc.Get(L"Schedule_LatitudeTitle", L"Latitude"));
        LatitudeDescText().Text(g_Loc.Get(L"Schedule_LatitudeDesc", L"Geographic coordinate north or south of the equator (-90.0\u00B0 to 90.0\u00B0)"));

        LongitudeTitleText().Text(g_Loc.Get(L"Schedule_LongitudeTitle", L"Longitude"));
        LongitudeDescText().Text(g_Loc.Get(L"Schedule_LongitudeDesc", L"Geographic coordinate east or west of the prime meridian (-180.0\u00B0 to 180.0\u00B0)"));

        SunriseOffsetTitleText().Text(g_Loc.Get(L"Schedule_SunriseOffsetTitle", L"Sunrise Offset (minutes)"));
        SunriseOffsetDescText().Text(g_Loc.Get(L"Schedule_SunriseOffsetDesc", L"Shift Light Mode switch earlier (negative) or later (positive) relative to sunrise"));
        SunsetOffsetTitleText().Text(g_Loc.Get(L"Schedule_SunsetOffsetTitle", L"Sunset Offset (minutes)"));
        SunsetOffsetDescText().Text(g_Loc.Get(L"Schedule_SunsetOffsetDesc", L"Shift Dark Mode switch earlier (negative) or later (positive) relative to sunset"));

        UpdateDetectedLocationText();
        UpdateSunPreview();

        AboutHeaderTitle().Text(g_Loc.Get(L"About_HeaderTitle", L"About ClickDarkMode"));
        AboutHeaderSubtitle().Text(g_Loc.Get(L"About_HeaderSubtitle", L"Lightweight, modern Windows 11 theme switching utility"));
#if defined(_M_ARM64)
        AboutVersionText().Text(L"Version " CDM_VERSION_WSTR L" (ARM64 Release)");
#else
        AboutVersionText().Text(L"Version " CDM_VERSION_WSTR L" (x64 Release)");
#endif
        AboutAppTypeText().Text(g_Loc.Get(L"About_AppType", L"Native WinUI 3 Desktop Application"));
        AboutDescTitleText().Text(g_Loc.Get(L"About_DescTitle", L"Description"));
        AboutDescContentText().Text(g_Loc.Get(L"About_DescContent", L"A modern, lightweight Windows 11 utility for instant switching between Light and Dark themes for applications and system surfaces. Supports custom tray icons, accidental-click cooldown, and global keyboard shortcuts."));
        AboutLicenseTitleText().Text(g_Loc.Get(L"About_LicenseTitle", L"License"));
        AboutLicenseContentText().Text(g_Loc.Get(L"About_LicenseContent", L"Free and Open Source under the MIT License."));

        // Updates
        UpdatesSectionTitle().Text(g_Loc.Get(L"Update_SectionTitle", L"Updates"));
        AutoCheckUpdatesTitleText().Text(g_Loc.Get(L"Update_AutoCheckTitle", L"Automatically check for updates"));
        AutoCheckUpdatesDescText().Text(g_Loc.Get(L"Update_AutoCheckDesc", L"Periodically check GitHub Releases for new versions in the background"));
        AutoCheckUpdatesStatusText().Text(AutoCheckUpdatesToggle().IsOn() ? g_Loc.Get(L"Common_On", L"On") : g_Loc.Get(L"Common_Off", L"Off"));
        UpdateCheckTitleText().Text(g_Loc.Get(L"Update_CheckTitle", L"Software Updates"));
        UpdateCheckDescText().Text(g_Loc.Get(L"Update_CheckDesc", L"Check GitHub Releases for the latest version of ClickDarkMode"));
        if (!m_updateCheckInProgress)
        {
            CheckUpdatesButtonText().Text(g_Loc.Get(L"Update_BtnCheck", L"Check for updates"));
        }
        if (!m_updateDownloadInProgress)
        {
            DownloadInstallUpdateButtonText().Text(g_Loc.Get(L"Update_BtnDownloadInstall", L"Download & Install"));
        }
        OpenReleasePageButtonText().Text(g_Loc.Get(L"Update_BtnOpenRelease", L"View on GitHub"));
        SkipUpdateButtonText().Text(g_Loc.Get(L"Update_BtnSkip", L"Skip version"));
        if (m_hasAvailableUpdate)
        {
            std::wstring titleTmpl = g_Loc.Get(L"Update_StatusAvailableTitle", L"Update available: v%s");
            UpdateAvailableTitleText().Text(LocalizationManager::FormatString(titleTmpl, m_availableUpdate.version));

            std::wstring modeLabel = (m_availableUpdate.mode == UpdateManager::UpdateMode::PortableZip)
                ? g_Loc.Get(L"Update_ModePortable", L"Portable ZIP")
                : g_Loc.Get(L"Update_ModeInstaller", L"MSI Installer");
            if (m_availableUpdate.downloadUrl.empty())
            {
                UpdateAvailableDescText().Text(g_Loc.Get(L"Update_StatusNoAsset", L"No matching package was found for this platform. You can download it from GitHub."));
            }
            else
            {
                std::wstring descTmpl = g_Loc.Get(L"Update_StatusAvailableDesc", L"A newer version is ready to download from GitHub Releases (%s).");
                UpdateAvailableDescText().Text(LocalizationManager::FormatString(descTmpl, modeLabel));
            }
        }

        UpdateThemeStatus();
    }

    void SettingsWindow::SyncTargetSelection()
    {
        bool prev = m_isUpdatingUI;
        m_isUpdatingUI = true;
        for (uint32_t i = 0; i < TargetComboBox().Items().Size(); ++i)
        {
            auto item = TargetComboBox().Items().GetAt(i).try_as<ComboBoxItem>();
            if (item)
            {
                auto tag = winrt::unbox_value_or<winrt::hstring>(item.Tag(), L"");
                if (_wcsicmp(tag.c_str(), g_Settings.target.c_str()) == 0)
                {
                    if (TargetComboBox().SelectedIndex() != static_cast<int>(i))
                    {
                        TargetComboBox().SelectedIndex(i);
                    }
                    break;
                }
            }
        }
        m_isUpdatingUI = prev;
    }

    void SettingsWindow::UpdateThemeStatus()
    {
        SyncTargetSelection();
        int state = ThemeManager::GetState();
        std::wstring lightStr = g_Loc.Get(L"Theme_Light", L"Light");
        std::wstring darkStr = g_Loc.Get(L"Theme_Dark", L"Dark");

        if (state == -1)
        {
            int apps = ThemeManager::ReadRegKey(L"AppsUseLightTheme", 1);
            int sys = ThemeManager::ReadRegKey(L"SystemUsesLightTheme", 1);
            std::wstring msg = g_Loc.Get(L"Gen_StatusMixed", L"Mixed mode: Apps (%s), Windows (%s)");
            const std::wstring& appStr = apps ? lightStr : darkStr;
            const std::wstring& sysStr = sys ? lightStr : darkStr;
            size_t pos = msg.find(L"%s");
            if (pos != std::wstring::npos)
            {
                msg.replace(pos, 2, appStr);
                pos = msg.find(L"%s", pos + appStr.size());
                if (pos != std::wstring::npos)
                {
                    msg.replace(pos, 2, sysStr);
                }
            }
            ThemeStatusInfoBar().Severity(InfoBarSeverity::Warning);
            ThemeStatusInfoBar().Title(g_Loc.Get(L"Gen_StatusTitle", L"Current Theme") + L": " + g_Loc.Get(L"Theme_Mixed", L"Mixed"));
            ThemeStatusInfoBar().Message(msg);
            ThemeStatusInfoBar().IsOpen(true);
            ThemeStatusInfoBar().Visibility(Visibility::Visible);
        }
        else
        {
            // Consistent theme (Dark or Light) is good: do not show green status banner
            ThemeStatusInfoBar().IsOpen(false);
            ThemeStatusInfoBar().Visibility(Visibility::Collapsed);
        }
    }

    void SettingsWindow::LoadSettingsToUI()
    {
        m_isUpdatingUI = true;

        // App Theme
        int themeIdx = g_Settings.appTheme;
        if (themeIdx >= 0 && themeIdx < (int)AppThemeComboBox().Items().Size())
        {
            AppThemeComboBox().SelectedIndex(themeIdx);
        }

        // Tray Menu Theme
        int trayThemeIdx = g_Settings.trayMenuTheme;
        if (trayThemeIdx >= 0 && trayThemeIdx < (int)TrayMenuThemeComboBox().Items().Size())
        {
            TrayMenuThemeComboBox().SelectedIndex(trayThemeIdx);
        }

        // Transparency
        TransparencyToggle().IsOn(g_Settings.transparencyEnabled);
        TransparencyStatusText().Text(g_Loc.Get(g_Settings.transparencyEnabled ? L"Common_On" : L"Common_Off", g_Settings.transparencyEnabled ? L"On" : L"Off").c_str());

        // Auto Updater
        AutoCheckUpdatesToggle().IsOn(g_Settings.autoCheckUpdates);
        AutoCheckUpdatesStatusText().Text(g_Settings.autoCheckUpdates ? g_Loc.Get(L"Common_On", L"On") : g_Loc.Get(L"Common_Off", L"Off"));

        // Target Theme
        SyncTargetSelection();

        // Cooldown
        CooldownSlider().Value(g_Settings.toggleDelayMs);
        CooldownNumberBox().Value(g_Settings.toggleDelayMs);

        // OSD Theme
        int osdThemeIdx = g_Settings.osdTheme;
        if (osdThemeIdx >= 0 && osdThemeIdx < (int)OsdThemeComboBox().Items().Size())
        {
            OsdThemeComboBox().SelectedIndex(osdThemeIdx);
        }

        // OSD Timeout
        OsdTimeoutSlider().Value(g_Settings.osdTimeoutMs);
        OsdTimeoutNumberBox().Value(g_Settings.osdTimeoutMs);

        // OSD Do Not Disturb
        OsdDndToggle().IsOn(g_Settings.osdSuppressOnDnd);
        OsdDndStatusText().Text(g_Loc.Get(g_Settings.osdSuppressOnDnd ? L"Common_On" : L"Common_Off", g_Settings.osdSuppressOnDnd ? L"On" : L"Off").c_str());

        // OSD Animation
        OsdAnimationToggle().IsOn(g_Settings.osdAnimationEnabled);
        OsdAnimationStatusText().Text(g_Loc.Get(g_Settings.osdAnimationEnabled ? L"Common_On" : L"Common_Off", g_Settings.osdAnimationEnabled ? L"On" : L"Off").c_str());

        // Show Above Windows 11 OSD
        OsdAboveWinOsdToggle().IsOn(g_Settings.osdAboveWindowsOsd);
        OsdAboveWinOsdStatusText().Text(g_Loc.Get(g_Settings.osdAboveWindowsOsd ? L"Common_On" : L"Common_Off", g_Settings.osdAboveWindowsOsd ? L"On" : L"Off").c_str());

        // Power & Battery
        DarkOnBatteryToggle().IsOn(g_Settings.darkOnBattery);
        DarkOnBatteryStatusText().Text(g_Loc.Get(g_Settings.darkOnBattery ? L"Common_On" : L"Common_Off", g_Settings.darkOnBattery ? L"On" : L"Off").c_str());
        DarkOnEnergySaverToggle().IsOn(g_Settings.darkOnEnergySaver);
        DarkOnEnergySaverStatusText().Text(g_Loc.Get(g_Settings.darkOnEnergySaver ? L"Common_On" : L"Common_Off", g_Settings.darkOnEnergySaver ? L"On" : L"Off").c_str());

        // Startup
        bool isInstalled = Config::IsInstalledInProgramFiles();
        bool startupEnabled = isInstalled ? Config::IsStartWithWindowsEnabled() : false;
        StartupToggle().IsEnabled(isInstalled);
        StartupToggle().IsOn(startupEnabled);
        StartupStatusText().Text(g_Loc.Get(startupEnabled ? L"Common_On" : L"Common_Off", startupEnabled ? L"On" : L"Off").c_str());

        // Tray Icon Mode
        int trayIconModeIdx = g_Settings.trayIconMode;
        if (trayIconModeIdx >= 0 && trayIconModeIdx < (int)TrayIconModeComboBox().Items().Size())
        {
            TrayIconModeComboBox().SelectedIndex(trayIconModeIdx);
        }

        // Dual Icons
        DualIconsToggle().IsOn(g_Settings.dualIcons);
        DualIconsStatusText().Text(g_Loc.Get(g_Settings.dualIcons ? L"Common_On" : L"Common_Off", g_Settings.dualIcons ? L"On" : L"Off").c_str());
        UpdateIconVisibility();

        // Tray Icon OSD
        TrayOsdToggle().IsOn(g_Settings.osdIconClickEnabled);
        TrayOsdStatusText().Text(g_Loc.Get(g_Settings.osdIconClickEnabled ? L"Common_On" : L"Common_Off", g_Settings.osdIconClickEnabled ? L"On" : L"Off").c_str());

        // Icon Previews (lazy loaded when Tray tab is opened)
        if (m_trayTabLoaded)
        {
            UpdateIconPreviews();
        }

        // Hotkey
        HotkeyToggle().IsOn(g_Settings.hotkeyEnabled);
        HotkeyStatusText().Text(g_Loc.Get(g_Settings.hotkeyEnabled ? L"Common_On" : L"Common_Off", g_Settings.hotkeyEnabled ? L"On" : L"Off").c_str());
        ForceHotkeysToggle().IsOn(g_Settings.forceHotkeysEnabled);
        ForceHotkeysStatusText().Text(g_Loc.Get(g_Settings.forceHotkeysEnabled ? L"Common_On" : L"Common_Off", g_Settings.forceHotkeysEnabled ? L"On" : L"Off").c_str());
        UpdateHotkeyVisibility();

        // Hotkey OSD
        HotkeyOsdToggle().IsOn(g_Settings.osdHotkeyEnabled);
        HotkeyOsdStatusText().Text(g_Loc.Get(g_Settings.osdHotkeyEnabled ? L"Common_On" : L"Common_Off", g_Settings.osdHotkeyEnabled ? L"On" : L"Off").c_str());
        ForceHotkeyOsdToggle().IsOn(g_Settings.osdForceHotkeyEnabled);
        ForceHotkeyOsdStatusText().Text(g_Loc.Get(g_Settings.osdForceHotkeyEnabled ? L"Common_On" : L"Common_Off", g_Settings.osdForceHotkeyEnabled ? L"On" : L"Off").c_str());

        UpdateHotkeyButtonPreviews();

        // Schedule Mode
        int schedMode = g_Settings.scheduleMode;
        if (schedMode >= 0 && schedMode < (int)ScheduleModeComboBox().Items().Size())
        {
            ScheduleModeComboBox().SelectedIndex(schedMode);
        }

        // Schedule Show OSD
        ScheduleShowOsdToggle().IsOn(g_Settings.scheduleShowOsd);
        ScheduleShowOsdStatusText().Text(g_Loc.Get(g_Settings.scheduleShowOsd ? L"Common_On" : L"Common_Off", g_Settings.scheduleShowOsd ? L"On" : L"Off").c_str());

        // Schedule Defer Fullscreen
        ScheduleDeferFullscreenToggle().IsOn(g_Settings.scheduleDeferFullscreen);
        ScheduleDeferFullscreenStatusText().Text(g_Loc.Get(g_Settings.scheduleDeferFullscreen ? L"Common_On" : L"Common_Off", g_Settings.scheduleDeferFullscreen ? L"On" : L"Off").c_str());

        // Custom Times
        winrt::Windows::Foundation::TimeSpan lightTs{
            std::chrono::duration_cast<winrt::Windows::Foundation::TimeSpan>(
                std::chrono::hours(g_Settings.scheduleLightHour) + std::chrono::minutes(g_Settings.scheduleLightMinute))
        };
        ScheduleLightTimePicker().Time(lightTs);

        winrt::Windows::Foundation::TimeSpan darkTs{
            std::chrono::duration_cast<winrt::Windows::Foundation::TimeSpan>(
                std::chrono::hours(g_Settings.scheduleDarkHour) + std::chrono::minutes(g_Settings.scheduleDarkMinute))
        };
        ScheduleDarkTimePicker().Time(darkTs);

        // Sun Settings
        SunSourceComboBox().SelectedIndex(g_Settings.scheduleSunSource == 1 ? 1 : 0);
        LatitudeNumberBox().Value(g_Settings.scheduleLatitude);
        LongitudeNumberBox().Value(g_Settings.scheduleLongitude);
        SunriseOffsetNumberBox().Value(g_Settings.scheduleSunriseOffset);
        SunsetOffsetNumberBox().Value(g_Settings.scheduleSunsetOffset);
        // Location presets and solar preview (lazy loaded when Schedule tab is opened)
        if (m_scheduleTabLoaded)
        {
            PopulateLocationPresets();
            UpdateDetectedLocationText();
            UpdateSunPreview();
        }

        UpdateScheduleVisibility();
        UpdateThemeStatus();
        m_isUpdatingUI = false;
    }

    void SettingsWindow::PopulateLocationPresets()
    {
        if (!LocationPresetComboBox()) return;
        bool prev = m_isUpdatingUI;
        m_isUpdatingUI = true;
        LocationPresetComboBox().Items().Clear();
        for (const auto& city : s_cityPresets)
        {
            LocationPresetComboBox().Items().Append(winrt::box_value(winrt::hstring(city.name)));
        }

        int matchIdx = -1;
        for (size_t i = 0; i < s_cityPresets.size(); ++i)
        {
            if (std::abs(g_Settings.scheduleLatitude - s_cityPresets[i].lat) < 0.001 &&
                std::abs(g_Settings.scheduleLongitude - s_cityPresets[i].lon) < 0.001)
            {
                matchIdx = static_cast<int>(i);
                break;
            }
        }
        LocationPresetComboBox().SelectedIndex(matchIdx);
        m_isUpdatingUI = prev;
    }

    void SettingsWindow::ApplySettingsReload()
    {
        g_Loc.SetLanguage(g_Settings.language);
        ScheduleManager::Refresh(true);
        ScheduleManager::CheckPowerRules(true);
        UpdateLocalizedStrings();
        PopulateLanguageList();
        LoadSettingsToUI();
        RefreshComboBoxSelections();
        ApplyTheme();
        SetupBackdrop();
        TrayIcon::SyncUI();
        g_OverlayWindow.ResetGraphicsResources();
        g_OverlayWindow.SyncWithSystem();
        HotkeyManager::Register();
    }

    void SettingsWindow::ShowSettingsTransferStatus(bool isSuccess, const std::wstring& message)
    {
        SettingsTransferInfoBar().Severity(isSuccess ? InfoBarSeverity::Success : InfoBarSeverity::Error);
        SettingsTransferInfoBar().Title(isSuccess
            ? g_Loc.Get(L"Gen_TransferSuccessTitle", L"Success")
            : g_Loc.Get(L"Gen_TransferErrorTitle", L"Error"));
        SettingsTransferInfoBar().Message(message);
        SettingsTransferInfoBar().IsOpen(true);
        SettingsTransferInfoBar().Visibility(Visibility::Visible);
    }

    winrt::fire_and_forget SettingsWindow::ExportSettingsAsync()
    {
        auto weak = get_weak();
        auto dq = this->DispatcherQueue();
        HWND hwnd = m_hwnd;
        if (!hwnd || !IsWindow(hwnd)) co_return;
        ExportSettingsButton().IsEnabled(false);
        ImportSettingsButton().IsEnabled(false);

        bool succeeded = false;
        bool canceled = false;
        try
        {
            auto windowId = winrt::Microsoft::UI::GetWindowIdFromWindow(hwnd);
            winrt::Microsoft::Windows::Storage::Pickers::FileSavePicker picker(windowId);
            picker.SuggestedStartLocation(winrt::Microsoft::Windows::Storage::Pickers::PickerLocationId::DocumentsLibrary);
            picker.SuggestedFileName(L"ClickDarkMode-settings");
            picker.FileTypeChoices().Insert(L"INI", winrt::single_threaded_vector<winrt::hstring>({ L".ini" }));

            auto result = co_await picker.PickSaveFileAsync();
            if (auto self = weak.get(); !self || self->m_isClosing || self->IsExiting())
            {
                co_return;
            }
            if (!result)
            {
                canceled = true;
            }
            else
            {
                std::wstring path = result.Path().c_str();
                succeeded = g_Settings.ExportToFile(path);
            }
        }
        catch (...)
        {
            succeeded = false;
        }

        if (dq)
        {
            dq.TryEnqueue([weak, succeeded, canceled]()
            {
                auto self = weak.get();
                if (!self || self->m_isClosing || self->IsExiting()) return;
                self->ExportSettingsButton().IsEnabled(true);
                self->ImportSettingsButton().IsEnabled(true);
                if (!canceled)
                {
                    self->ShowSettingsTransferStatus(
                        succeeded,
                        succeeded
                            ? g_Loc.Get(L"Gen_ExportSuccessMsg", L"Settings exported successfully.")
                            : g_Loc.Get(L"Gen_ExportErrorMsg", L"Failed to export settings."));
                }
            });
        }
    }

    winrt::fire_and_forget SettingsWindow::ImportSettingsAsync()
    {
        auto weak = get_weak();
        auto dq = this->DispatcherQueue();
        HWND hwnd = m_hwnd;
        if (!hwnd || !IsWindow(hwnd)) co_return;
        ExportSettingsButton().IsEnabled(false);
        ImportSettingsButton().IsEnabled(false);

        bool succeeded = false;
        bool canceled = false;
        try
        {
            auto windowId = winrt::Microsoft::UI::GetWindowIdFromWindow(hwnd);
            winrt::Microsoft::Windows::Storage::Pickers::FileOpenPicker picker(windowId);
            picker.ViewMode(winrt::Microsoft::Windows::Storage::Pickers::PickerViewMode::List);
            picker.SuggestedStartLocation(winrt::Microsoft::Windows::Storage::Pickers::PickerLocationId::DocumentsLibrary);
            picker.FileTypeFilter().Append(L".ini");

            auto result = co_await picker.PickSingleFileAsync();
            if (auto self = weak.get(); !self || self->m_isClosing || self->IsExiting())
            {
                co_return;
            }
            if (!result)
            {
                canceled = true;
            }
            else
            {
                std::wstring path = result.Path().c_str();
                succeeded = g_Settings.ImportFromFile(path);
            }
        }
        catch (...)
        {
            succeeded = false;
        }

        if (dq)
        {
            dq.TryEnqueue([weak, succeeded, canceled]()
            {
                auto self = weak.get();
                if (!self || self->m_isClosing || self->IsExiting()) return;
                self->ExportSettingsButton().IsEnabled(true);
                self->ImportSettingsButton().IsEnabled(true);
                if (!canceled)
                {
                    if (succeeded)
                    {
                        self->ApplySettingsReload();
                        self->ShowSettingsTransferStatus(true, g_Loc.Get(L"Gen_ImportSuccessMsg", L"Settings imported successfully."));
                    }
                    else
                    {
                        self->ShowSettingsTransferStatus(false, g_Loc.Get(L"Gen_ImportErrorMsg", L"Failed to import settings. Make sure the file is a valid ClickDarkMode settings file."));
                    }
                }
            });
        }
    }

    winrt::fire_and_forget SettingsWindow::DetectLocationAsync()
    {
        auto weak = get_weak();
        auto dq = this->DispatcherQueue();
        uint64_t detectGen = ++s_locationDetectGen;

        DetectLocationButton().IsEnabled(false);
        DetectLocationBtnText().Text(g_Loc.Get(L"Schedule_LocDetecting", L"Detecting..."));

        auto showLocationError = [weak, dq, detectGen](InfoBarSeverity severity, const wchar_t* titleKey, const wchar_t* titleDef, const wchar_t* msgKey, const wchar_t* msgDef)
        {
            if (!dq) return;
            dq.TryEnqueue([weak, detectGen, severity, titleKey, titleDef, msgKey, msgDef]()
            {
                auto self = weak.get();
                if (!self || self->m_isClosing || self->IsExiting()) return;
                if (detectGen != s_locationDetectGen.load()) return;
                self->LocationStatusInfoBar().Severity(severity);
                self->LocationStatusInfoBar().Title(g_Loc.Get(titleKey, titleDef));
                self->LocationStatusInfoBar().Message(g_Loc.Get(msgKey, msgDef));
                self->LocationStatusInfoBar().IsOpen(true);
                self->LocationStatusInfoBar().Visibility(Visibility::Visible);

                self->DetectLocationButton().IsEnabled(true);
                self->DetectLocationBtnText().Text(g_Loc.Get(L"Schedule_DetectLocation", L"Detect"));
            });
        };

        try
        {
            auto access = co_await winrt::Windows::Devices::Geolocation::Geolocator::RequestAccessAsync();
            if (detectGen != s_locationDetectGen.load()) co_return;
            if (access != winrt::Windows::Devices::Geolocation::GeolocationAccessStatus::Allowed)
            {
                showLocationError(
                    InfoBarSeverity::Warning,
                    L"Schedule_LocDeniedTitle", L"Location Access Disabled",
                    L"Schedule_LocDeniedMsg", L"Location access is turned off. Please enable Location in Windows Settings > Privacy & security > Location.");
                co_return;
            }

            winrt::Windows::Devices::Geolocation::Geolocator geolocator;
            geolocator.DesiredAccuracy(winrt::Windows::Devices::Geolocation::PositionAccuracy::Default);

            winrt::Windows::Foundation::TimeSpan maxAge{ std::chrono::minutes(15) };
            winrt::Windows::Foundation::TimeSpan timeout{ std::chrono::seconds(10) };
            auto pos = co_await geolocator.GetGeopositionAsync(maxAge, timeout);
            if (detectGen != s_locationDetectGen.load()) co_return;

            double lat = pos.Coordinate().Point().Position().Latitude;
            double lon = pos.Coordinate().Point().Position().Longitude;

            if (!std::isfinite(lat) || !std::isfinite(lon) ||
                lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0 ||
                (std::abs(lat) < 0.0001 && std::abs(lon) < 0.0001))
            {
                showLocationError(
                    InfoBarSeverity::Error,
                    L"Schedule_LocErrorTitle", L"Location Error",
                    L"Schedule_LocErrorMsg", L"Could not determine your location. Please check your network connection or enter coordinates manually.");
                co_return;
            }

            if (dq)
            {
                dq.TryEnqueue([weak, detectGen, lat, lon]()
                {
                    auto self = weak.get();
                    if (!self || self->m_isClosing || self->IsExiting()) return;
                    if (detectGen != s_locationDetectGen.load() || g_Settings.scheduleSunSource != 0) return;
                    self->m_isUpdatingUI = true;
                    g_Settings.scheduleLatitude = lat;
                    g_Settings.scheduleLongitude = lon;
                    self->LatitudeNumberBox().Value(lat);
                    self->LongitudeNumberBox().Value(lon);
                    self->LocationPresetComboBox().SelectedIndex(-1);
                    g_Settings.Save();
                    self->m_isUpdatingUI = false;

                    self->LocationStatusInfoBar().IsOpen(false);
                    self->LocationStatusInfoBar().Visibility(Visibility::Collapsed);

                    self->UpdateDetectedLocationText();
                    self->UpdateSunPreview();
                    ScheduleManager::Refresh(true);

                    self->DetectLocationButton().IsEnabled(true);
                    self->DetectLocationBtnText().Text(g_Loc.Get(L"Schedule_DetectLocation", L"Detect"));
                });
            }
        }
        catch (winrt::hresult_error const&)
        {
            showLocationError(
                InfoBarSeverity::Error,
                L"Schedule_LocErrorTitle", L"Location Error",
                L"Schedule_LocErrorMsg", L"Could not determine your location. Please check your network connection or enter coordinates manually.");
        }
        catch (...)
        {
            showLocationError(
                InfoBarSeverity::Error,
                L"Schedule_LocErrorTitle", L"Location Error",
                L"Schedule_LocErrorMsg", L"Could not determine your location. Please check your network connection or enter coordinates manually.");
        }
    }

    void SettingsWindow::UpdateScheduleVisibility()
    {
        bool isScheduled = (g_Settings.scheduleMode != 0);
        ScheduleShowOsdCard().Visibility(isScheduled ? Visibility::Visible : Visibility::Collapsed);
        ScheduleDeferFullscreenCard().Visibility(isScheduled ? Visibility::Visible : Visibility::Collapsed);
        CustomScheduleSection().Visibility(g_Settings.scheduleMode == 1 ? Visibility::Visible : Visibility::Collapsed);
        SunScheduleSection().Visibility(g_Settings.scheduleMode == 2 ? Visibility::Visible : Visibility::Collapsed);

        if (g_Settings.scheduleMode == 2)
        {
            bool isLocService = (g_Settings.scheduleSunSource == 0);
            SunLocationServicePanel().Visibility(isLocService ? Visibility::Visible : Visibility::Collapsed);
            SunCoordinatesPanel().Visibility(!isLocService ? Visibility::Visible : Visibility::Collapsed);
        }
    }

    void SettingsWindow::UpdateDetectedLocationText()
    {
        if (!DetectedCoordsText()) return;

        double lat = g_Settings.scheduleLatitude;
        double lon = g_Settings.scheduleLongitude;

        wchar_t buf[128];
        swprintf_s(buf, L"%.4f, %.4f", lat, lon);
        DetectedCoordsText().Text(buf);
    }

    void SettingsWindow::UpdateSunPreview()
    {
        auto info = ScheduleManager::GetTodaySunInfo(g_Settings.scheduleLatitude, g_Settings.scheduleLongitude);
        if (info.valid)
        {
            std::wstring sunriseLabel = g_Loc.Get(L"Schedule_Sunrise", L"Sunrise");
            std::wstring sunsetLabel = g_Loc.Get(L"Schedule_Sunset", L"Sunset");

            wchar_t riseBuf[64];
            if (g_Settings.scheduleSunriseOffset != 0)
            {
                swprintf_s(riseBuf, L"%02d:%02d (\u2192 %02d:%02d)", info.riseHour, info.riseMin, info.effectiveRiseHour, info.effectiveRiseMin);
            }
            else
            {
                swprintf_s(riseBuf, L"%02d:%02d", info.riseHour, info.riseMin);
            }

            wchar_t setBuf[64];
            if (g_Settings.scheduleSunsetOffset != 0)
            {
                swprintf_s(setBuf, L"%02d:%02d (\u2192 %02d:%02d)", info.setHour, info.setMin, info.effectiveSetHour, info.effectiveSetMin);
            }
            else
            {
                swprintf_s(setBuf, L"%02d:%02d", info.setHour, info.setMin);
            }

            std::wstring preview = sunriseLabel + L": " + riseBuf + L"   |   " + sunsetLabel + L": " + setBuf;
            SunPreviewStatusText().Text(preview.c_str());
        }
        else if (info.isPolarDay)
        {
            SunPreviewStatusText().Text(g_Loc.Get(L"Schedule_PolarDay", L"Polar day (always light, no sunset)").c_str());
        }
        else if (info.isPolarNight)
        {
            SunPreviewStatusText().Text(g_Loc.Get(L"Schedule_PolarNight", L"Polar night (always dark, no sunrise)").c_str());
        }
        else
        {
            SunPreviewStatusText().Text(g_Loc.Get(L"Schedule_Polar", L"Polar day / night (no transition)").c_str());
        }
    }

    void SettingsWindow::ApplyTheme()
    {
        bool isDark = ThemeHelper::IsAppInDarkMode(g_Settings.appTheme);
        int curTheme = isDark ? 1 : 0;
        int curTrans = g_Settings.transparencyEnabled ? 1 : 0;
        bool appearanceChanged = (m_lastAppliedTheme != curTheme || m_lastAppliedTransparency != curTrans);
        m_lastAppliedTheme = curTheme;
        m_lastAppliedTransparency = curTrans;

        if (appearanceChanged)
        {
            auto theme = isDark ? ElementTheme::Dark : ElementTheme::Light;
            RootGrid().RequestedTheme(theme);

            if (g_Settings.transparencyEnabled)
            {
                RootGrid().Background(winrt::Microsoft::UI::Xaml::Media::SolidColorBrush(winrt::Microsoft::UI::Colors::Transparent()));
                NavView().Resources().Remove(winrt::box_value(L"NavigationViewDefaultPaneBackground"));
            }
            else
            {
                winrt::Windows::UI::Color solidBg = isDark
                    ? winrt::Microsoft::UI::ColorHelper::FromArgb(255, 32, 32, 32)
                    : winrt::Microsoft::UI::ColorHelper::FromArgb(255, 243, 243, 243);
                RootGrid().Background(winrt::Microsoft::UI::Xaml::Media::SolidColorBrush(solidBg));

                winrt::Windows::UI::Color solidPaneBg = isDark
                    ? winrt::Microsoft::UI::ColorHelper::FromArgb(255, 44, 44, 44)
                    : winrt::Microsoft::UI::ColorHelper::FromArgb(255, 243, 243, 243);
                NavView().Resources().Insert(
                    winrt::box_value(L"NavigationViewDefaultPaneBackground"),
                    winrt::Microsoft::UI::Xaml::Media::SolidColorBrush(solidPaneBg));
            }
            // Force NavigationView to re-resolve {ThemeResource NavigationViewDefaultPaneBackground}
            NavView().RequestedTheme(isDark ? ElementTheme::Light : ElementTheme::Dark);
            NavView().RequestedTheme(ElementTheme::Default);

            if (m_hwnd)
            {
                BOOL darkMode = isDark ? TRUE : FALSE;
                DwmSetWindowAttribute(m_hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));

                COLORREF captionColor = isDark ? RGB(32, 32, 32) : RGB(243, 243, 243);
                DwmSetWindowAttribute(m_hwnd, DWMWA_CAPTION_COLOR, &captionColor, sizeof(captionColor));

                SetWindowPos(m_hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
            }

            UpdateTitleBarButtons(isDark);

            if (m_hasAvailableUpdate && !m_availableUpdate.releaseNotes.empty())
            {
                if (m_updateDownloadInProgress)
                {
                    RenderMarkdownReleaseNotes(UpdateReleaseNotesPanel(), m_availableUpdate.releaseNotes);
                }
                else
                {
                    ShowUpdateAvailableUI(m_availableUpdate);
                }
            }

            if (m_isShowingSearchResults && SearchResultsListPanel())
            {
                auto cardBg = TryGetThemeBrush(L"CardBackgroundFillColorDefaultBrush");
                auto cardStroke = TryGetThemeBrush(L"CardStrokeColorDefaultBrush");
                auto secondaryBrush = TryGetThemeBrush(L"TextFillColorSecondaryBrush");
                for (auto const& child : SearchResultsListPanel().Children())
                {
                    if (auto card = child.try_as<Button>())
                    {
                        if (cardBg) card.Background(cardBg);
                        if (cardStroke) card.BorderBrush(cardStroke);
                        if (auto grid = card.Content().try_as<Grid>())
                        {
                            for (auto const& gridChild : grid.Children())
                            {
                                if (auto textStack = gridChild.try_as<StackPanel>())
                                {
                                    if (textStack.Children().Size() > 1)
                                    {
                                        if (auto catText = textStack.Children().GetAt(1).try_as<TextBlock>())
                                        {
                                            if (secondaryBrush) catText.Foreground(secondaryBrush);
                                        }
                                    }
                                }
                                else if (auto chevron = gridChild.try_as<FontIcon>())
                                {
                                    if (secondaryBrush) chevron.Foreground(secondaryBrush);
                                }
                            }
                        }
                    }
                }
            }
        }

        UpdateThemeStatus();
    }

    void SettingsWindow::UpdateTitleBarButtons(bool isDark)
    {
        if (m_appWindow && m_appWindow.TitleBar())
        {
            auto tb = m_appWindow.TitleBar();
            tb.ButtonBackgroundColor(Microsoft::UI::Colors::Transparent());
            tb.ButtonInactiveBackgroundColor(Microsoft::UI::Colors::Transparent());
            if (isDark)
            {
                tb.ButtonForegroundColor(Microsoft::UI::Colors::White());
                tb.ButtonHoverForegroundColor(Microsoft::UI::Colors::White());
                tb.ButtonPressedForegroundColor(Microsoft::UI::Colors::White());
                tb.ButtonInactiveForegroundColor(winrt::Microsoft::UI::ColorHelper::FromArgb(255, 160, 160, 160));
                tb.ButtonHoverBackgroundColor(winrt::Microsoft::UI::ColorHelper::FromArgb(40, 255, 255, 255));
                tb.ButtonPressedBackgroundColor(winrt::Microsoft::UI::ColorHelper::FromArgb(60, 255, 255, 255));
            }
            else
            {
                tb.ButtonForegroundColor(Microsoft::UI::Colors::Black());
                tb.ButtonHoverForegroundColor(Microsoft::UI::Colors::Black());
                tb.ButtonPressedForegroundColor(Microsoft::UI::Colors::Black());
                tb.ButtonInactiveForegroundColor(winrt::Microsoft::UI::ColorHelper::FromArgb(255, 120, 120, 120));
                tb.ButtonHoverBackgroundColor(winrt::Microsoft::UI::ColorHelper::FromArgb(25, 0, 0, 0));
                tb.ButtonPressedBackgroundColor(winrt::Microsoft::UI::ColorHelper::FromArgb(50, 0, 0, 0));
            }
        }
    }

    LRESULT CALLBACK SettingsWindow::SubclassProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData)
    {
        auto* pThis = reinterpret_cast<SettingsWindow*>(dwRefData);
        if (!pThis) return DefSubclassProc(hWnd, uMsg, wParam, lParam);

        if (uMsg == WM_GETICON)
        {
            if (pThis->m_hIconBig)
            {
                return reinterpret_cast<LRESULT>(pThis->m_hIconBig);
            }
        }
        else if (uMsg == WM_ERASEBKGND)
        {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            if (hdc)
            {
                RECT rc;
                GetClientRect(hWnd, &rc);
                bool isDark = ThemeHelper::IsAppInDarkMode(g_Settings.appTheme);
                COLORREF bg = isDark ? RGB(32, 32, 32) : RGB(243, 243, 243);
                HBRUSH hbr = CreateSolidBrush(bg);
                FillRect(hdc, &rc, hbr);
                DeleteObject(hbr);
                return 1;
            }
        }
        else if (uMsg == WM_SETTINGCHANGE)
        {
            if (ThemeManager::IsThemeSettingChange(lParam))
            {
                if (!ThemeManager::IsBusy())
                {
                    pThis->ApplyTheme();
                }
                return 0; // Prevent WinUI 3 from resetting controls to Application.RequestedTheme
            }
        }
        else if (uMsg == WM_THEMECHANGED || uMsg == WM_SYSCOLORCHANGE || uMsg == WM_DWMCOLORIZATIONCOLORCHANGED)
        {
            // If theme change was initiated by our own program, suppress our own broadcast echo
            if (ThemeManager::IsBusy())
            {
                return 0;
            }

            pThis->ApplyTheme();
            return 0; // Prevent WinUI 3 from resetting controls to Application.RequestedTheme
        }
        else if (uMsg == WM_ACTIVATE && LOWORD(wParam) == WA_INACTIVE)
        {
            if (pThis->m_isCapturing)
            {
                pThis->StopCapture(!pThis->m_isClosing);
            }
        }
        else if (uMsg == WM_GETMINMAXINFO)
        {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            if (mmi)
            {
                UINT dpi = GetDpiForWindow(hWnd);
                if (dpi == 0) dpi = 96;
                mmi->ptMinTrackSize.x = MulDiv(640, dpi, 96);
                mmi->ptMinTrackSize.y = MulDiv(500, dpi, 96);
                return 0;
            }
        }
        else if (uMsg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(hWnd, SubclassProc, uIdSubclass);
        }

        return DefSubclassProc(hWnd, uMsg, wParam, lParam);
    }

    void SettingsWindow::UpdateCaptureHint(UINT mods)
    {
        if (!m_isCapturing) return;

        std::wstring hint = L"[ ";
        if (mods != 0)
        {
            if (mods & MOD_WIN)     hint += L"Win + ";
            if (mods & MOD_CONTROL) hint += L"Ctrl + ";
            if (mods & MOD_ALT)     hint += L"Alt + ";
            if (mods & MOD_SHIFT)   hint += L"Shift + ";
            hint += g_Loc.Get(L"Hk_PressKey", L"Press key...") + L" ]";
        }
        else
        {
            hint += g_Loc.Get(L"Hk_PressAnyKey", L"Press any key...") + L" ]";
        }

        auto targetBtn = (m_captureTarget == 1) ? CaptureDarkHotkeyButton()
            : (m_captureTarget == 2) ? CaptureLightHotkeyButton()
            : CaptureHotkeyButton();
        targetBtn.Content(winrt::box_value(hint));
    }

    LRESULT CALLBACK SettingsWindow::LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam)
    {
        if (nCode == HC_ACTION && s_currentCaptureInstance)
        {
            bool isDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
            bool isUp = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
            if (isDown || isUp)
            {
                KBDLLHOOKSTRUCT* pKey = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
                if (pKey)
                {
                    UINT vkCode = pKey->vkCode;
                    UINT sideBit = 0;
                    if (vkCode == VK_LCONTROL) sideBit = 1u << 0;
                    else if (vkCode == VK_RCONTROL) sideBit = 1u << 1;
                    else if (vkCode == VK_CONTROL) sideBit = (1u << 0) | (1u << 1);
                    else if (vkCode == VK_LMENU) sideBit = 1u << 2;
                    else if (vkCode == VK_RMENU) sideBit = 1u << 3;
                    else if (vkCode == VK_MENU) sideBit = (1u << 2) | (1u << 3);
                    else if (vkCode == VK_LSHIFT) sideBit = 1u << 4;
                    else if (vkCode == VK_RSHIFT) sideBit = 1u << 5;
                    else if (vkCode == VK_SHIFT) sideBit = (1u << 4) | (1u << 5);
                    else if (vkCode == VK_LWIN) sideBit = 1u << 6;
                    else if (vkCode == VK_RWIN) sideBit = 1u << 7;

                    if (sideBit != 0)
                    {
                        if (isDown) s_captureModMask |= sideBit;
                        else s_captureModMask &= ~sideBit;

                        UINT newMods = 0;
                        if (s_captureModMask & ((1u << 0) | (1u << 1))) newMods |= MOD_CONTROL;
                        if (s_captureModMask & ((1u << 2) | (1u << 3))) newMods |= MOD_ALT;
                        if (s_captureModMask & ((1u << 4) | (1u << 5))) newMods |= MOD_SHIFT;
                        if (s_captureModMask & ((1u << 6) | (1u << 7))) newMods |= MOD_WIN;
                        s_captureMods = newMods;

                        auto* instance = s_currentCaptureInstance;
                        if (auto dq = instance->DispatcherQueue())
                        {
                            auto weak = instance->get_weak();
                            dq.TryEnqueue([weak, newMods]()
                            {
                                if (auto strong = weak.get(); strong && !strong->m_isClosing && !strong->IsExiting())
                                {
                                    strong->UpdateCaptureHint(newMods);
                                }
                            });
                        }
                        return isUp ? CallNextHookEx(s_hKeyboardHook, nCode, wParam, lParam) : 1;
                    }

                    if (isDown)
                    {
                        auto* instance = s_currentCaptureInstance;
                        UINT capturedMods = s_captureMods;
                        if (auto dq = instance->DispatcherQueue())
                        {
                            auto weak = instance->get_weak();
                            dq.TryEnqueue([weak, vkCode, capturedMods]()
                            {
                                if (auto strong = weak.get(); strong && !strong->m_isClosing && !strong->IsExiting())
                                {
                                    strong->HandleCapturedKey(vkCode, capturedMods);
                                }
                            });
                            return 1;
                        }
                        return CallNextHookEx(s_hKeyboardHook, nCode, wParam, lParam);
                    }
                    return CallNextHookEx(s_hKeyboardHook, nCode, wParam, lParam);
                }
            }
        }
        return CallNextHookEx(s_hKeyboardHook, nCode, wParam, lParam);
    }

    void SettingsWindow::UpdateHotkeyButtonPreviews()
    {
        auto formatOrNone = [](const std::wstring& hkStr) -> winrt::hstring {
            if (hkStr.empty()) return winrt::hstring(g_Loc.Get(L"Hk_None", L"(None)"));
            return winrt::hstring(HotkeyManager::FormatPreview(HotkeyManager::ParseAhkHotkey(hkStr)));
        };
        CaptureHotkeyButton().Content(winrt::box_value(formatOrNone(g_Settings.hotkey)));
        CaptureDarkHotkeyButton().Content(winrt::box_value(formatOrNone(g_Settings.darkHotkey)));
        CaptureLightHotkeyButton().Content(winrt::box_value(formatOrNone(g_Settings.lightHotkey)));
    }

    void SettingsWindow::StartCapture(int target)
    {
        StopCapture();
        m_isCapturing = true;
        m_captureTarget = target;
        s_currentCaptureInstance = this;
        s_captureMods = 0;
        s_captureModMask = 0;

        UpdateCaptureHint(0);

        s_hKeyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, GetModuleHandleW(NULL), 0);
        if (!s_hKeyboardHook)
        {
            StopCapture(true);
        }
    }

    void SettingsWindow::StopCapture(bool updateUi)
    {
        if (s_hKeyboardHook)
        {
            UnhookWindowsHookEx(s_hKeyboardHook);
            s_hKeyboardHook = NULL;
        }
        s_currentCaptureInstance = nullptr;
        s_captureMods = 0;
        s_captureModMask = 0;
        m_isCapturing = false;

        if (updateUi)
        {
            UpdateHotkeyButtonPreviews();
        }
    }

    void SettingsWindow::HandleCapturedKey(UINT vkCode, UINT mods)
    {
        if (!m_isCapturing) return;

        if (vkCode == VK_ESCAPE)
        {
            StopCapture();
            return;
        }

        // Require at least one modifier key (or F1-F24) so users cannot
        // accidentally bind unmodified keys like Space, Enter, or letters globally.
        bool isFunctionKey = (vkCode >= VK_F1 && vkCode <= VK_F24);
        if (mods == 0 && !isFunctionKey)
        {
            UpdateCaptureHint(0);
            return;
        }

        std::wstring formatted = HotkeyManager::FormatAhkHotkey(vkCode, mods);
        if (m_captureTarget == 1) g_Settings.darkHotkey = formatted;
        else if (m_captureTarget == 2) g_Settings.lightHotkey = formatted;
        else g_Settings.hotkey = formatted;
        g_Settings.Save();

        StopCapture();

        if (g_Settings.hotkeyEnabled || g_Settings.forceHotkeysEnabled)
        {
            HotkeyManager::Register();
        }
        UpdateHotkeyVisibility();
    }

    void SettingsWindow::ShowWindow()
    {
        LoadSettingsToUI();
        ApplyTheme();

        if (m_windowPresenter && m_windowPresenter.State() == Microsoft::UI::Windowing::OverlappedPresenterState::Minimized)
        {
            m_windowPresenter.Restore();
        }
        if (m_appWindow && !m_appWindow.IsVisible())
        {
            m_appWindow.Show();
        }
        this->Activate();
        if (m_hwnd)
        {
            SetForegroundWindow(m_hwnd);
        }
    }

    void SettingsWindow::HideWindow()
    {
        StopCapture();
        FlushPendingSave();
        if (m_appWindow)
        {
            m_appWindow.Hide();
        }
    }
}

void ShowSettingsWindow()
{
    if (s_settingsWindow)
    {
        auto impl = winrt::get_self<winrt::ThemeSwitcherApp::implementation::SettingsWindow>(s_settingsWindow);
        if (impl && impl->IsClosing())
        {
            s_settingsWindow = nullptr;
        }
    }

    if (!s_settingsWindow)
    {
        s_settingsWindow = winrt::make<winrt::ThemeSwitcherApp::implementation::SettingsWindow>();
    }

    auto impl = winrt::get_self<winrt::ThemeSwitcherApp::implementation::SettingsWindow>(s_settingsWindow);
    if (impl)
    {
        impl->ShowWindow();
    }
}

void ShowSettingsAboutPage()
{
    ShowSettingsWindow();
    if (s_settingsWindow)
    {
        auto impl = winrt::get_self<winrt::ThemeSwitcherApp::implementation::SettingsWindow>(s_settingsWindow);
        if (impl)
        {
            impl->ShowAboutPage();
        }
    }
}

void CloseSettingsWindow()
{
    if (s_settingsWindow)
    {
        try
        {
            auto impl = winrt::get_self<winrt::ThemeSwitcherApp::implementation::SettingsWindow>(s_settingsWindow);
            if (impl)
            {
                impl->SetExiting(true);
                impl->StopCapture();
                impl->SetClosing(true);
                try { impl->SystemBackdrop(nullptr); } catch (...) {}
            }
            s_settingsWindow.Close();
            s_settingsWindow = nullptr;
        }
        catch (...) {}
    }
}

void FlushSettingsPendingSave()
{
    if (s_settingsWindow)
    {
        try
        {
            auto impl = winrt::get_self<winrt::ThemeSwitcherApp::implementation::SettingsWindow>(s_settingsWindow);
            if (impl)
            {
                impl->FlushPendingSave();
            }
        }
        catch (...) {}
    }
}

void OnSettingsThemeChanged()
{
    if (s_settingsWindow)
    {
        auto impl = winrt::get_self<winrt::ThemeSwitcherApp::implementation::SettingsWindow>(s_settingsWindow);
        if (impl && !impl->IsClosing())
        {
            auto dq = impl->DispatcherQueue();
            if (!dq) return;
            if (!dq.HasThreadAccess())
            {
                auto weak = impl->get_weak();
                dq.TryEnqueue([weak]()
                {
                    if (auto strong = weak.get(); strong && !strong->IsClosing())
                    {
                        strong->ApplyTheme();
                    }
                });
            }
            else
            {
                impl->ApplyTheme();
            }
        }
    }
}
