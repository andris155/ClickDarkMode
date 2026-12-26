#include "pch.h"
#include "App.xaml.h"
#if __has_include("App.g.cpp")
#include "App.g.cpp"
#endif

#if __has_include("module.g.cpp")
#include "module.g.cpp"
#endif

#if __has_include("XamlMetaDataProvider.g.cpp")
#include "XamlMetaDataProvider.g.cpp"
#endif

#include "XamlTypeInfo.Impl.g.cpp"
#include "XamlTypeInfo.g.cpp"

#include "Settings.h"
#include "LocalizationManager.h"
#include "ThemeManager.h"
#include "TrayIcon.h"
#include "HotkeyManager.h"
#include "SettingsWindow.xaml.h"
#include "OverlayWindow.h"
#include "ThemeHelper.h"
#include "ScheduleManager.h"
#include "UpdateManager.h"
#include "resource.h"

#include <wtsapi32.h>
#pragma comment(lib, "wtsapi32.lib")
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.Windows.System.Power.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <chrono>
#include <thread>
#include <atomic>

static winrt::Windows::UI::ViewManagement::UISettings s_uiSettings{ nullptr };
static winrt::event_token s_uiColorChangedToken{};
static bool s_uiColorChangedSubscribed = false;
static winrt::event_token s_displayStatusToken{};
static winrt::event_token s_suspendStatusToken{};
static bool s_powerManagerSubscribed = false;
static winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer s_gpuResetTimer{ nullptr };
static winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer s_resumeDebounceTimer{ nullptr };
static winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer s_deferredThemeSyncTimer{ nullptr };
static winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer s_autoUpdateTimer{ nullptr };

static const wchar_t* MAIN_WND_CLASS = L"ClickDarkMode_MessageWndClass";
static std::atomic<HWND> g_hMainWnd{ NULL };
static UINT g_uTaskbarRestartMsg = 0;
static std::atomic<bool> s_shuttingDown{ false };
static bool s_pendingFullGpuReset = false;
static HANDLE s_hEvents[5] = { NULL, NULL, NULL, NULL, NULL };
static HANDLE s_hStopEvent = NULL;
static std::atomic<bool> s_ipcRunning{ false };
static std::thread s_ipcThread;
static bool s_displayWasOff = false;

static void OnGpuResetCooldownTick()
{
    if (!g_hMainWnd || s_shuttingDown.load(std::memory_order_acquire)) return;
    bool fullGpuReset = s_pendingFullGpuReset;
    s_pendingFullGpuReset = false;

    try
    {
        if (fullGpuReset)
        {
            g_OverlayWindow.ResetGraphicsResources();
            TrayIcon::CloseTrayMenu();
        }
        else
        {
            g_OverlayWindow.RefreshOnDisplayChange();
        }
        TrayIcon::SyncUI();
    }
    catch (...)
    {
    }
}

static void StartGpuResetTimer(int delayMs)
{
    if (s_shuttingDown.load(std::memory_order_acquire)) return;
    if (!s_gpuResetTimer)
    {
        auto dq = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
        if (!dq) return;
        s_gpuResetTimer = dq.CreateTimer();
        s_gpuResetTimer.IsRepeating(false);
        s_gpuResetTimer.Tick([](auto&&, auto&&)
        {
            OnGpuResetCooldownTick();
        });
    }
    // Never shorten an already-pending full GPU/display reset cooldown (e.g. 1500ms from WM_DISPLAYCHANGE)
    // when a shorter resume notification (e.g. 500ms) arrives while DWM/GPU drivers are still settling.
    if (s_pendingFullGpuReset && s_gpuResetTimer.IsRunning())
    {
        auto curMs = std::chrono::duration_cast<std::chrono::milliseconds>(s_gpuResetTimer.Interval()).count();
        if (curMs > delayMs)
        {
            return;
        }
    }
    s_gpuResetTimer.Stop();
    s_gpuResetTimer.Interval(std::chrono::milliseconds(delayMs));
    s_gpuResetTimer.Start();
}

static void ScheduleResumeDebounce(int delayMs = 750)
{
    if (!s_resumeDebounceTimer)
    {
        auto dq = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
        if (!dq)
        {
            ScheduleManager::OnPowerResume();
            ThemeManager::OnSettingChange(0, false);
            return;
        }
        s_resumeDebounceTimer = dq.CreateTimer();
        s_resumeDebounceTimer.IsRepeating(false);
        s_resumeDebounceTimer.Tick([](auto&&, auto&&)
        {
            if (!g_hMainWnd) return;
            ScheduleManager::OnPowerResume();
            ThemeManager::OnSettingChange(0, false);
        });
    }
    s_resumeDebounceTimer.Stop();
    s_resumeDebounceTimer.Interval(std::chrono::milliseconds(delayMs));
    s_resumeDebounceTimer.Start();
}

static void ScheduleDeferredThemeSync(int delayMs = 250)
{
    if (!s_deferredThemeSyncTimer)
    {
        auto dq = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
        if (!dq) return;
        s_deferredThemeSyncTimer = dq.CreateTimer();
        s_deferredThemeSyncTimer.IsRepeating(false);
        s_deferredThemeSyncTimer.Tick([](auto&&, auto&&)
        {
            try
            {
                if (!g_hMainWnd) return;
                if (ThemeManager::IsBusy())
                {
                    if (s_deferredThemeSyncTimer) s_deferredThemeSyncTimer.Start();
                    return;
                }
                ThemeManager::OnSettingChange(0, false);
            }
            catch (...) {}
        });
    }
    s_deferredThemeSyncTimer.Stop();
    s_deferredThemeSyncTimer.Interval(std::chrono::milliseconds(delayMs));
    s_deferredThemeSyncTimer.Start();
}

static void UnsubscribePowerManager()
{
    if (s_powerManagerSubscribed)
    {
        try
        {
            using namespace winrt::Microsoft::Windows::System::Power;
            PowerManager::DisplayStatusChanged(s_displayStatusToken);
            PowerManager::SystemSuspendStatusChanged(s_suspendStatusToken);
        }
        catch (...) {}
        s_displayStatusToken = {};
        s_suspendStatusToken = {};
        s_powerManagerSubscribed = false;
    }
}

static void HandleDisplayStatusChange()
{
    try
    {
        if (!g_hMainWnd) return;
        using namespace winrt::Microsoft::Windows::System::Power;
        auto status = PowerManager::DisplayStatus();
        if (status == DisplayStatus::Off)
        {
            s_displayWasOff = true;
        }
        else if (s_displayWasOff)
        {
            s_displayWasOff = false;
            ScheduleResumeDebounce();
        }
    }
    catch (...) {}
}

static void HandleSuspendStatusChange()
{
    try
    {
        if (!g_hMainWnd) return;
        using namespace winrt::Microsoft::Windows::System::Power;
        auto status = PowerManager::SystemSuspendStatus();
        if (status == SystemSuspendStatus::AutoResume || status == SystemSuspendStatus::ManualResume)
        {
            ScheduleResumeDebounce();
            StartGpuResetTimer(500);
        }
    }
    catch (...) {}
}

static LRESULT CALLBACK MainWndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    try
    {
        if (uMsg == g_uTaskbarRestartMsg && g_uTaskbarRestartMsg != 0)
        {
            TrayIcon::Init(hwnd);
            return 0;
        }

        switch (uMsg)
        {
        case WM_SETTINGCHANGE:
        {
            if (ThemeManager::IsBusy())
            {
                ScheduleDeferredThemeSync();
                return 0; // Coalesce echo while applying our own theme change
            }
            ThemeManager::OnSettingChange(lParam);
            return 0;
        }

        case WM_DWMCOLORIZATIONCOLORCHANGED:
        {
            ThemeManager::OnSettingChange(0, false);
            return 0;
        }

        case WM_THEMECHANGED:
        case WM_SYSCOLORCHANGE:
        {
            if (ThemeManager::IsBusy())
            {
                ScheduleDeferredThemeSync();
                return 0; // Coalesce echo while applying our own theme change
            }
            ThemeManager::OnSettingChange(0, uMsg == WM_THEMECHANGED); // Explicit fallback sync: lParam is numeric, not a string
            return 0;
        }

        case WM_DISPLAYCHANGE:
        {
            // GPU driver update / mode switch occurred: debounce full graphics recreation
            s_pendingFullGpuReset = true;
            StartGpuResetTimer(1500);
            return 0;
        }

        case WM_DWMCOMPOSITIONCHANGED:
        {
            // DWM restarted (e.g. GPU driver update or TDR): recreate WinUI 3 / DComp surfaces
            s_pendingFullGpuReset = true;
            StartGpuResetTimer(1500);
            return 0;
        }

        case WM_POWERBROADCAST:
        {
            if (wParam == PBT_APMPOWERSTATUSCHANGE)
            {
                // Always handle: ScheduleManager posts this on EnergySaverStatusChanged
                // and PowerSupplyStatusChanged fallback even when s_powerManagerSubscribed is true.
                ScheduleManager::CheckPowerRules();
            }
            else if (!s_powerManagerSubscribed &&
                     (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND))
            {
                // Computer woke up from sleep or hibernation: debounce so shell/power state settles first
                ScheduleResumeDebounce();
                StartGpuResetTimer(500);
            }
            return TRUE;
        }

        case WM_APP + 10:
        {
            ScheduleManager::CheckPowerRules();
            return 0;
        }

        case WM_APP + 11:
        {
            ScheduleManager::OnAcDcBroadcast(wParam != 0);
            return 0;
        }

        case WM_APP_TRAYMSG:
        {
            TrayIcon::HandleTrayMessage(wParam, lParam);
            return 0;
        }

        case WM_HOTKEY:
        {
            if (wParam == ID_HOTKEY_TOGGLE)
            {
                ThemeManager::Toggle(true);
            }
            else if (wParam == ID_HOTKEY_DARK)
            {
                ScheduleManager::ClearPowerDarkOverride();
                ThemeManager::SetState(0, g_Settings.osdForceHotkeyEnabled);
            }
            else if (wParam == ID_HOTKEY_LIGHT)
            {
                ScheduleManager::ClearPowerDarkOverride();
                ThemeManager::SetState(1, g_Settings.osdForceHotkeyEnabled);
            }
            return 0;
        }

        case WM_COMMAND:
        {
            WORD id = LOWORD(wParam);
            bool noOsd = (lParam == 1);
            switch (id)
            {
            case IDM_TRAY_TOGGLE:
                ThemeManager::Toggle(false, noOsd);
                break;
            case IDM_TRAY_DARK:
                ScheduleManager::ClearPowerDarkOverride();
                ThemeManager::SetState(0, !noOsd && g_Settings.osdIconClickEnabled);
                break;
            case IDM_TRAY_LIGHT:
                ScheduleManager::ClearPowerDarkOverride();
                ThemeManager::SetState(1, !noOsd && g_Settings.osdIconClickEnabled);
                break;
            case IDM_TRAY_SETTINGS:
                ShowSettingsWindow();
                break;
            case IDM_TRAY_EXIT:
                ExitApp();
                break;
            }
            return 0;
        }

        case WM_TIMECHANGE:
        {
            ScheduleManager::Refresh(false);
            return 0;
        }

        case WM_WTSSESSION_CHANGE:
        {
            if (wParam == WTS_SESSION_UNLOCK)
            {
                ScheduleResumeDebounce();
            }
            return 0;
        }

        case WM_QUERYENDSESSION:
        {
            return TRUE;
        }

        case WM_ENDSESSION:
        {
            if (wParam != FALSE)
            {
                FlushSettingsPendingSave();
                g_Settings.Save();
            }
            return 0;
        }

        case WM_CLOSE:
        {
            ExitApp();
            return 0;
        }

        case WM_DESTROY:
        {
            s_shuttingDown.store(true, std::memory_order_release);
            HWND expected = hwnd;
            g_hMainWnd.compare_exchange_strong(expected, NULL);
            s_ipcRunning = false;
            if (s_hStopEvent)
            {
                SetEvent(s_hStopEvent);
            }
            if (s_gpuResetTimer)
            {
                try { s_gpuResetTimer.Stop(); } catch (...) {}
                s_gpuResetTimer = nullptr;
            }
            if (s_resumeDebounceTimer)
            {
                try { s_resumeDebounceTimer.Stop(); } catch (...) {}
                s_resumeDebounceTimer = nullptr;
            }
            if (s_deferredThemeSyncTimer)
            {
                try { s_deferredThemeSyncTimer.Stop(); } catch (...) {}
                s_deferredThemeSyncTimer = nullptr;
            }
            if (s_autoUpdateTimer)
            {
                try { s_autoUpdateTimer.Stop(); } catch (...) {}
                s_autoUpdateTimer = nullptr;
            }
            UnsubscribePowerManager();
            if (s_uiColorChangedSubscribed && s_uiSettings)
            {
                try { s_uiSettings.ColorValuesChanged(s_uiColorChangedToken); } catch (...) {}
                s_uiColorChangedToken = {};
                s_uiColorChangedSubscribed = false;
            }
            s_uiSettings = nullptr;
            WTSUnRegisterSessionNotification(hwnd);
            ScheduleManager::Uninit();
            TrayIcon::Remove();
            HotkeyManager::Unregister(hwnd);
            g_OverlayWindow.Destroy();
            return 0;
        }
        }
    }
    catch (...)
    {
    }

    return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}

void ExitApp()
{
    static bool s_exiting = false;
    if (s_exiting) return;
    s_exiting = true;
    s_shuttingDown.store(true, std::memory_order_release);

    // 1. Terminate IPC listener thread
    s_ipcRunning = false;
    if (s_hStopEvent)
    {
        SetEvent(s_hStopEvent);
    }
    if (s_ipcThread.joinable())
    {
        s_ipcThread.join();
    }
    if (s_hStopEvent)
    {
        CloseHandle(s_hStopEvent);
        s_hStopEvent = NULL;
    }
    for (int i = 0; i < 5; ++i)
    {
        if (s_hEvents[i])
        {
            CloseHandle(s_hEvents[i]);
            s_hEvents[i] = NULL;
        }
    }

    // 2. Tear down UI windows cleanly
    CloseSettingsWindow();
    g_OverlayWindow.Destroy();
    TrayIcon::CloseTrayMenu();

    // 3. Destroy message window
    ScheduleManager::Uninit();
    UnsubscribePowerManager();
    if (s_gpuResetTimer)
    {
        try { s_gpuResetTimer.Stop(); } catch (...) {}
        s_gpuResetTimer = nullptr;
    }
    if (s_resumeDebounceTimer)
    {
        try { s_resumeDebounceTimer.Stop(); } catch (...) {}
        s_resumeDebounceTimer = nullptr;
    }
    if (s_deferredThemeSyncTimer)
    {
        try { s_deferredThemeSyncTimer.Stop(); } catch (...) {}
        s_deferredThemeSyncTimer = nullptr;
    }
    if (s_autoUpdateTimer)
    {
        try { s_autoUpdateTimer.Stop(); } catch (...) {}
        s_autoUpdateTimer = nullptr;
    }
    if (HWND h = g_hMainWnd.exchange(NULL))
    {
        DestroyWindow(h);
    }

    // 4. Request WinUI 3 message loop exit
    try
    {
        winrt::Microsoft::UI::Xaml::Application::Current().Exit();
    }
    catch (...) {}
}

namespace winrt::ThemeSwitcherApp::implementation
{
    App::App()
    {
        UnhandledException([](auto const&, Microsoft::UI::Xaml::UnhandledExceptionEventArgs const& args)
        {
            std::wstring msg = L"[ClickDarkMode] Unhandled XAML exception: ";
            msg += args.Message().c_str();
            msg += L"\n";
            OutputDebugStringW(msg.c_str());
            args.Handled(true);
        });

        g_Settings.Load();
        g_Loc.Initialize();
        g_Loc.SetLanguage(g_Settings.language);
        bool isDark = ThemeHelper::IsAppInDarkMode(g_Settings.appTheme);
        RequestedTheme(isDark ? Microsoft::UI::Xaml::ApplicationTheme::Dark : Microsoft::UI::Xaml::ApplicationTheme::Light);

        try
        {
            InitializeComponent();
        }
        catch (...)
        {
        }
    }

    void App::OnLaunched(Microsoft::UI::Xaml::LaunchActivatedEventArgs const&)
    {
        static bool s_launched = false;
        if (s_launched) return;
        s_launched = true;
        try
        {
            if (g_hMainWnd) return;

            g_uTaskbarRestartMsg = RegisterWindowMessageW(L"TaskbarCreated");

            HINSTANCE hInstance = GetModuleHandleW(NULL);
            WNDCLASSEXW wc = { sizeof(WNDCLASSEXW) };
            wc.lpfnWndProc = MainWndProc;
            wc.hInstance = hInstance;
            wc.lpszClassName = MAIN_WND_CLASS;
            RegisterClassExW(&wc);

            g_hMainWnd = CreateWindowExW(
                0,
                MAIN_WND_CLASS,
                L"ClickDarkMode_HiddenMsgWindow",
                WS_OVERLAPPED,
                0, 0, 0, 0,
                NULL, NULL, hInstance, NULL
            );

            if (g_hMainWnd)
            {
                WTSRegisterSessionNotification(g_hMainWnd, NOTIFY_FOR_THIS_SESSION);
                TrayIcon::Init(g_hMainWnd);
                HotkeyManager::Register(g_hMainWnd);
                g_OverlayWindow.Create();
                ThemeManager::SyncObservedState();
                ScheduleManager::Init(g_hMainWnd);
            }

            if (!s_powerManagerSubscribed)
            {
                try
                {
                    auto dq = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
                    using namespace winrt::Microsoft::Windows::System::Power;
                    bool displaySub = false;
                    winrt::event_token displayToken = {};
                    try
                    {
                        if (s_displayStatusToken.value == 0)
                        {
                            displayToken = PowerManager::DisplayStatusChanged([dq](auto&&, auto&&)
                            {
                                if (dq) dq.TryEnqueue([]() { HandleDisplayStatusChange(); });
                            });
                            displaySub = true;
                            s_displayStatusToken = displayToken;
                        }
                        if (s_suspendStatusToken.value == 0)
                        {
                            s_suspendStatusToken = PowerManager::SystemSuspendStatusChanged([dq](auto&&, auto&&)
                            {
                                if (dq) dq.TryEnqueue([]() { HandleSuspendStatusChange(); });
                            });
                        }
                        s_powerManagerSubscribed = true;
                    }
                    catch (...)
                    {
                        if (displaySub)
                        {
                            try { PowerManager::DisplayStatusChanged(displayToken); } catch (...) {}
                            s_displayStatusToken = {};
                        }
                    }
                }
                catch (...) {}
            }

            if (!s_uiColorChangedSubscribed)
            {
                try
                {
                    auto dq = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
                    s_uiSettings = winrt::Windows::UI::ViewManagement::UISettings();
                    s_uiColorChangedToken = s_uiSettings.ColorValuesChanged([dq](auto&&, auto&&)
                    {
                        if (dq)
                        {
                            dq.TryEnqueue([]()
                            {
                                if (!g_hMainWnd || ThemeManager::IsBusy()) return;
                                ThemeManager::OnSettingChange(0);
                            });
                        }
                    });
                    s_uiColorChangedSubscribed = true;
                }
                catch (...)
                {
                }
            }

            // Setup IPC named events and dedicated termination event
            s_hStopEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
            s_hEvents[0] = CreateEventW(NULL, FALSE, FALSE, EVENT_NAME_SHOW_SETTINGS);
            s_hEvents[1] = CreateEventW(NULL, FALSE, FALSE, EVENT_NAME_EXIT);
            s_hEvents[2] = CreateEventW(NULL, FALSE, FALSE, EVENT_NAME_TOGGLE);
            s_hEvents[3] = CreateEventW(NULL, FALSE, FALSE, EVENT_NAME_DARK);
            s_hEvents[4] = CreateEventW(NULL, FALSE, FALSE, EVENT_NAME_LIGHT);
            bool ipcHandlesReady = (s_hStopEvent != NULL);
            for (int i = 0; i < 5; ++i)
            {
                if (!s_hEvents[i])
                {
                    ipcHandlesReady = false;
                }
                else
                {
                    ResetEvent(s_hEvents[i]);
                }
            }
            if (ipcHandlesReady)
            {
                s_ipcRunning = true;

                s_ipcThread = std::thread([]()
                {
                    HANDLE waitHandles[6] = {};
                    int actions[6] = {};
                    DWORD count = 0;

                    waitHandles[count] = s_hStopEvent;
                    actions[count] = -1; // Stop
                    ++count;
                    for (int i = 0; i < 5; ++i)
                    {
                        waitHandles[count] = s_hEvents[i];
                        actions[count] = i;
                        ++count;
                    }

                    while (s_ipcRunning)
                    {
                        DWORD dwWait = WaitForMultipleObjects(count, waitHandles, FALSE, INFINITE);
                        if (!s_ipcRunning || dwWait == WAIT_FAILED || dwWait < WAIT_OBJECT_0 || dwWait >= WAIT_OBJECT_0 + count) break;

                        int action = actions[dwWait - WAIT_OBJECT_0];
                        if (action == -1) break;

                        HWND hTarget = g_hMainWnd.load();
                        if (!hTarget) continue;

                        if (action == 0) // Show Settings
                        {
                            PostMessageW(hTarget, WM_COMMAND, MAKEWPARAM(IDM_TRAY_SETTINGS, 0), 0);
                        }
                        else if (action == 1) // Exit
                        {
                            PostMessageW(hTarget, WM_COMMAND, MAKEWPARAM(IDM_TRAY_EXIT, 0), 0);
                            break;
                        }
                        else if (action == 2) // Toggle
                        {
                            PostMessageW(hTarget, WM_COMMAND, MAKEWPARAM(IDM_TRAY_TOGGLE, 0), 0);
                        }
                        else if (action == 3) // Set Dark
                        {
                            PostMessageW(hTarget, WM_COMMAND, MAKEWPARAM(IDM_TRAY_DARK, 0), 0);
                        }
                        else if (action == 4) // Set Light
                        {
                            PostMessageW(hTarget, WM_COMMAND, MAKEWPARAM(IDM_TRAY_LIGHT, 0), 0);
                        }
                    }
                });
            }
            else
            {
                if (s_hStopEvent)
                {
                    CloseHandle(s_hStopEvent);
                    s_hStopEvent = NULL;
                }
                for (int i = 0; i < 5; ++i)
                {
                    if (s_hEvents[i])
                    {
                        CloseHandle(s_hEvents[i]);
                        s_hEvents[i] = NULL;
                    }
                }
            }

            // Check command line for --settings / -s, --dark / -d, --light / -l, or --toggle / -t
            LPWSTR cmdLine = GetCommandLineW();
            bool openSettings = ThemeManager::HasCliSwitch(cmdLine, L"--settings") || ThemeManager::HasCliSwitch(cmdLine, L"-s");
            bool darkImmediate = ThemeManager::HasCliSwitch(cmdLine, L"--dark") || ThemeManager::HasCliSwitch(cmdLine, L"-d");
            bool lightImmediate = ThemeManager::HasCliSwitch(cmdLine, L"--light") || ThemeManager::HasCliSwitch(cmdLine, L"-l");
            bool toggleImmediate = ThemeManager::HasCliSwitch(cmdLine, L"--toggle") || ThemeManager::HasCliSwitch(cmdLine, L"-t");
            bool noOsd = ThemeManager::HasNoOsdSwitch(cmdLine);

            if (openSettings)
            {
                ShowSettingsWindow();
            }
            else if (darkImmediate)
            {
                ScheduleManager::ClearPowerDarkOverride();
                ThemeManager::SetState(0, !noOsd && g_Settings.osdIconClickEnabled);
            }
            else if (lightImmediate)
            {
                ScheduleManager::ClearPowerDarkOverride();
                ThemeManager::SetState(1, !noOsd && g_Settings.osdIconClickEnabled);
            }
            else if (toggleImmediate)
            {
                ThemeManager::Toggle(false, noOsd);
            }

            if (UpdateManager::ShouldAutoCheckNow())
            {
                auto dq = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
                if (dq)
                {
                    s_autoUpdateTimer = dq.CreateTimer();
                    s_autoUpdateTimer.Interval(std::chrono::seconds(15));
                    s_autoUpdateTimer.IsRepeating(false);
                    s_autoUpdateTimer.Tick([dq](auto&&, auto&&)
                    {
                        if (s_autoUpdateTimer)
                        {
                            try { s_autoUpdateTimer.Stop(); } catch (...) {}
                            s_autoUpdateTimer = nullptr;
                        }
                        if (!UpdateManager::ShouldAutoCheckNow()) return;
                        UpdateManager::CheckForUpdatesAsync([dq](UpdateManager::CheckResult res)
                        {
                            dq.TryEnqueue([dq, res = std::move(res)]()
                            {
                                if (!g_hMainWnd) return;
                                if (res.status == UpdateManager::CheckStatus::UpdateAvailable)
                                {
                                    g_Settings.lastUpdateCheckUnix = UpdateManager::GetCurrentUnixTime();
                                    g_Settings.Save();
                                    if (!g_Settings.skippedUpdateVersion.empty() &&
                                        _wcsicmp(g_Settings.skippedUpdateVersion.c_str(), res.release.version.c_str()) == 0)
                                    {
                                        return;
                                    }
                                    UpdateManager::SetPendingBackgroundUpdate(res.release);
                                    std::wstring title = g_Loc.Get(L"Update_TrayTitle", L"ClickDarkMode update available");
                                    std::wstring msgTmpl = g_Loc.Get(L"Update_TrayMessage", L"Version v%s is available on GitHub Releases. Click to open About.");
                                    std::wstring msg = LocalizationManager::FormatString(msgTmpl, res.release.version);
                                    TrayIcon::ShowBalloonNotification(title, msg);
                                }
                                else if (res.status == UpdateManager::CheckStatus::UpToDate)
                                {
                                    g_Settings.lastUpdateCheckUnix = UpdateManager::GetCurrentUnixTime();
                                    g_Settings.Save();
                                }
                            });
                        });
                    });
                    s_autoUpdateTimer.Start();
                }
            }
        }
        catch (...)
        {
        }
    }
}
