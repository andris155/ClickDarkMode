#include "pch.h"
#include "App.xaml.h"
#include "Settings.h"
#include "ThemeManager.h"
#include "UpdateManager.h"
#include "resource.h"
#include <winrt/Microsoft.Windows.AppLifecycle.h>

int WINAPI wWinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE hPrevInstance, _In_ PWSTR pCmdLine, _In_ int nCmdShow)
{
    UNREFERENCED_PARAMETER(hInstance);
    UNREFERENCED_PARAMETER(hPrevInstance);
    UNREFERENCED_PARAMETER(nCmdShow);

    // Ensure Per-Monitor V2 DPI awareness is active
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // Parse optional --simulate-version=X.Y.Z / --simulate-version X.Y.Z for updater testing
    if (pCmdLine && pCmdLine[0] != L'\0')
    {
        std::wstring cmdStr(pCmdLine);
        std::wstring lower = cmdStr;
        CharLowerBuffW(&lower[0], static_cast<DWORD>(lower.size()));
        const wchar_t* keys[] = { L"--simulate-version=", L"--simulate-version " };
        for (const wchar_t* k : keys)
        {
            size_t pos = lower.find(k);
            if (pos != std::wstring::npos)
            {
                size_t valPos = pos + wcslen(k);
                while (valPos < cmdStr.size() && cmdStr[valPos] == L' ') valPos++;
                size_t endPos = valPos;
                while (endPos < cmdStr.size() && cmdStr[endPos] != L' ' && cmdStr[endPos] != L'\t' && cmdStr[endPos] != L'"') endPos++;
                std::wstring verStr = cmdStr.substr(valPos, endPos - valPos);
                if (!verStr.empty() && (verStr[0] == L'v' || verStr[0] == L'V')) verStr.erase(0, 1);
                int maj = 0, min = 0, pat = 0;
                if (!verStr.empty() && UpdateManager::ParseSemVer(verStr, maj, min, pat))
                {
                    g_Settings.cliSimulateVersionOverride = std::to_wstring(maj) + L"." + std::to_wstring(min) + L"." + std::to_wstring(pat);
                }
                break;
            }
        }
    }

    // Check for help switch
    if (ThemeManager::HasCliSwitch(pCmdLine, L"--help") ||
        ThemeManager::HasCliSwitch(pCmdLine, L"-h") ||
        ThemeManager::HasCliSwitch(pCmdLine, L"/?"))
    {
        MessageBoxW(NULL,
            L"ClickDarkMode Command-Line Options:\n\n"
            L"  --dark, -d\t\tSwitch to Dark Mode\n"
            L"  --light, -l\t\tSwitch to Light Mode\n"
            L"  --toggle, -t\tToggle between Dark and Light Mode\n"
            L"  --no-osd\t\tSuppress OSD banner for CLI action\n"
            L"  --status\t\tShow current theme and schedule status\n"
            L"  --settings, -s\tOpen Settings window\n"
            L"  --exit, -e\t\tExit running instance\n"
            L"  --help, -h\t\tShow this help dialog",
            L"ClickDarkMode", MB_OK | MB_ICONINFORMATION);
        return 0;
    }

    // Check for status switch
    if (ThemeManager::HasCliSwitch(pCmdLine, L"--status"))
    {
        g_Settings.Load();
        int appsLight = ThemeManager::ReadRegKey(L"AppsUseLightTheme", 1);
        int sysLight = ThemeManager::ReadRegKey(L"SystemUsesLightTheme", 1);
        const wchar_t* schedName = (g_Settings.scheduleMode == 1) ? L"Custom Time"
            : (g_Settings.scheduleMode == 2) ? L"Sunrise & Sunset" : L"Disabled";

        wchar_t statusBuf[512];
        swprintf_s(statusBuf,
            L"Apps Theme:   %s\n"
            L"System Theme: %s\n"
            L"Target:       %s\n"
            L"Schedule:     %s",
            appsLight ? L"Light" : L"Dark",
            sysLight ? L"Light" : L"Dark",
            g_Settings.target.c_str(),
            schedName);

        auto writeToHandle = [](HANDLE hOut, const std::wstring& line) {
            DWORD mode = 0;
            if (GetConsoleMode(hOut, &mode))
            {
                DWORD written = 0;
                WriteConsoleW(hOut, line.c_str(), static_cast<DWORD>(line.size()), &written, NULL);
            }
            else
            {
                int needed = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), static_cast<int>(line.size()), nullptr, 0, nullptr, nullptr);
                if (needed > 0)
                {
                    std::string utf8(needed, '\0');
                    WideCharToMultiByte(CP_UTF8, 0, line.c_str(), static_cast<int>(line.size()), utf8.data(), needed, nullptr, nullptr);
                    DWORD written = 0;
                    WriteFile(hOut, utf8.data(), static_cast<DWORD>(utf8.size()), &written, NULL);
                }
            }
        };

        std::wstring line = std::wstring(statusBuf) + L"\r\n";
        HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD fileType = (hOut && hOut != INVALID_HANDLE_VALUE) ? GetFileType(hOut) : FILE_TYPE_UNKNOWN;
        if (fileType == FILE_TYPE_PIPE || fileType == FILE_TYPE_DISK)
        {
            writeToHandle(hOut, line);
        }
        else if (AttachConsole(ATTACH_PARENT_PROCESS))
        {
            HANDLE hConOut = GetStdHandle(STD_OUTPUT_HANDLE);
            if (hConOut && hConOut != INVALID_HANDLE_VALUE)
            {
                writeToHandle(hConOut, line);
            }
            FreeConsole();
        }
        else
        {
            MessageBoxW(NULL, statusBuf, L"ClickDarkMode Status", MB_OK | MB_ICONINFORMATION);
        }
        return 0;
    }

    // Check for exit switch upfront: if running, signal exit; if not running, exit cleanly without launching
    if (ThemeManager::HasCliSwitch(pCmdLine, L"--exit") || ThemeManager::HasCliSwitch(pCmdLine, L"-e"))
    {
        HANDLE hEvt = OpenEventW(EVENT_MODIFY_STATE, FALSE, EVENT_NAME_EXIT);
        if (hEvt)
        {
            SetEvent(hEvt);
            CloseHandle(hEvt);
        }

        HWND hExisting = FindWindowW(L"ClickDarkMode_MessageWndClass", L"ClickDarkMode_HiddenMsgWindow");
        if (!hExisting)
        {
            hExisting = FindWindowW(L"ClickDarkMode_MessageWndClass", NULL);
        }
        if (hExisting)
        {
            PostMessageW(hExisting, WM_COMMAND, MAKEWPARAM(IDM_TRAY_EXIT, 0), 0);
        }
        return 0;
    }

    // Initialize WinRT apartment early for AppLifecycle single-instance check
    bool apartmentInitialized = false;
    try
    {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        apartmentInitialized = true;
    }
    catch (...)
    {
    }

    // Single instance check via Windows App SDK AppInstance (with named mutex fallback)
    HANDLE hMutex = NULL;
    bool alreadyRunning = false;
    try
    {
        auto mainInstance = winrt::Microsoft::Windows::AppLifecycle::AppInstance::FindOrRegisterForKey(L"ClickDarkMode_SingleInstance");
        if (!mainInstance.IsCurrent())
        {
            alreadyRunning = true;
        }
    }
    catch (...)
    {
        hMutex = CreateMutexW(NULL, TRUE, L"ClickDarkMode_SingleInstance_Mutex");
        alreadyRunning = (GetLastError() == ERROR_ALREADY_EXISTS);
    }

    if (alreadyRunning)
    {
        if (ThemeManager::HasCliSwitch(pCmdLine, L"--sim-battery") ||
            ThemeManager::HasCliSwitch(pCmdLine, L"--sim-ac"))
        {
            HWND hExisting = FindWindowW(L"ClickDarkMode_MessageWndClass", NULL);
            if (hExisting)
            {
                bool simBattery = ThemeManager::HasCliSwitch(pCmdLine, L"--sim-battery");
                PostMessageW(hExisting, WM_APP + 11, simBattery ? 1 : 0, 0);
            }
            if (hMutex) CloseHandle(hMutex);
            return 0;
        }

        const wchar_t* targetEvent = nullptr;
        if (ThemeManager::HasCliSwitch(pCmdLine, L"--dark") || ThemeManager::HasCliSwitch(pCmdLine, L"-d"))
        {
            targetEvent = EVENT_NAME_DARK;
        }
        else if (ThemeManager::HasCliSwitch(pCmdLine, L"--light") || ThemeManager::HasCliSwitch(pCmdLine, L"-l"))
        {
            targetEvent = EVENT_NAME_LIGHT;
        }
        else if (ThemeManager::HasCliSwitch(pCmdLine, L"--toggle") || ThemeManager::HasCliSwitch(pCmdLine, L"-t"))
        {
            targetEvent = EVENT_NAME_TOGGLE;
        }
        else if (ThemeManager::HasCliSwitch(pCmdLine, L"--settings") || ThemeManager::HasCliSwitch(pCmdLine, L"-s"))
        {
            targetEvent = EVENT_NAME_SHOW_SETTINGS;
        }
        else
        {
            targetEvent = EVENT_NAME_SHOW_SETTINGS;
        }

        if (targetEvent)
        {
            LPARAM lParam = ThemeManager::HasNoOsdSwitch(pCmdLine) ? 1 : 0;

            HWND hExisting = FindWindowW(L"ClickDarkMode_MessageWndClass", L"ClickDarkMode_HiddenMsgWindow");
            if (!hExisting)
            {
                hExisting = FindWindowW(L"ClickDarkMode_MessageWndClass", NULL);
            }
            if (hExisting)
            {
                if (wcscmp(targetEvent, EVENT_NAME_DARK) == 0)
                {
                    PostMessageW(hExisting, WM_COMMAND, MAKEWPARAM(IDM_TRAY_DARK, 0), lParam);
                }
                else if (wcscmp(targetEvent, EVENT_NAME_LIGHT) == 0)
                {
                    PostMessageW(hExisting, WM_COMMAND, MAKEWPARAM(IDM_TRAY_LIGHT, 0), lParam);
                }
                else if (wcscmp(targetEvent, EVENT_NAME_TOGGLE) == 0)
                {
                    PostMessageW(hExisting, WM_COMMAND, MAKEWPARAM(IDM_TRAY_TOGGLE, 0), lParam);
                }
                else if (wcscmp(targetEvent, EVENT_NAME_SHOW_SETTINGS) == 0)
                {
                    PostMessageW(hExisting, WM_COMMAND, MAKEWPARAM(IDM_TRAY_SETTINGS, 0), 0);
                }
            }
            else
            {
                HANDLE hEvt = OpenEventW(EVENT_MODIFY_STATE, FALSE, targetEvent);
                if (hEvt)
                {
                    SetEvent(hEvt);
                    CloseHandle(hEvt);
                }
            }
        }
        if (hMutex) CloseHandle(hMutex);
        return 0;
    }

    try
    {
        if (!apartmentInitialized)
        {
            winrt::init_apartment(winrt::apartment_type::single_threaded);
        }

        winrt::Microsoft::UI::Xaml::Application::Start([](auto&&)
        {
            winrt::make<winrt::ThemeSwitcherApp::implementation::App>();
        });
    }
    catch (...)
    {
    }

    if (hMutex)
    {
        ReleaseMutex(hMutex);
        CloseHandle(hMutex);
    }

    // Clean, instant exit without DLL unload stalls
    ExitProcess(0);
    return 0;
}
