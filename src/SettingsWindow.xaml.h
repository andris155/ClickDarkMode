#pragma once

#include "SettingsWindow.g.h"
#include "SettingsWindow.xaml.g.h"
#include "UpdateManager.h"
#include <atomic>
#include <memory>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Windowing.h>

namespace winrt::ThemeSwitcherApp::implementation
{
    struct SettingsWindow : SettingsWindowT<SettingsWindow>
    {
        SettingsWindow();
        ~SettingsWindow();

        void ShowWindow();
        void ShowAboutPage();
        void HideWindow();
        void FlushPendingSave();
        void LoadSettingsToUI();
        void ApplyTheme();
        void SetupBackdrop();
        void UpdateThemeStatus();
        void UpdateIconPreviews();
        void UpdateIconVisibility();
        void UpdateHotkeyVisibility();

        void StartCapture(int target = 0);
        void StopCapture(bool updateUi = true);
        void HandleCapturedKey(UINT vkCode, UINT mods);
        void UpdateCaptureHint(UINT mods);
        void UpdateHotkeyButtonPreviews();
        void SetExiting(bool exiting) { m_isAppExiting->store(exiting); }
        bool IsExiting() const { return m_isAppExiting->load(); }
        bool IsClosing() const { return m_isClosing; }
        void SetClosing(bool closing) { m_isClosing = closing; m_isClosingFlag->store(closing); }

    private:
        void InitializeControls();
        void SetupWindow();
        void AdjustNavigationViewMargin(bool force = false);
        void UpdateLocalizedStrings();
        void PopulateLanguageList();
        void RefreshComboBoxSelections();
        void UpdatePresetComboBoxSelections();
        void UpdateTitleBarButtons(bool isDark);
        void SetBackButtonUsable(bool usable);
        void ExitSearchResults();
        UINT GetCurrentDpi();
        void ScheduleSave();

        void UpdateScheduleVisibility();
        void UpdateSunPreview();
        void UpdateDetectedLocationText();
        void PopulateLocationPresets();
        winrt::fire_and_forget DetectLocationAsync();
        void ApplySettingsReload();
        void ShowSettingsTransferStatus(bool isSuccess, const std::wstring& message);
        winrt::fire_and_forget ExportSettingsAsync();
        winrt::fire_and_forget ImportSettingsAsync();

        void EnsureTrayTabLoaded();
        void EnsureScheduleTabLoaded();
        void EnsureAboutTabLoaded();
        void StartUpdateCheck(bool userInitiated);
        void ShowUpdateAvailableUI(const UpdateManager::ReleaseInfo& release);
        void StartUpdateDownloadAndInstall();
        void OnUpdateDownloadFailed(const std::wstring& errorMessage);

        void SyncTargetSelection();

        static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam);
        static LRESULT CALLBACK SubclassProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData);

        HWND m_hwnd{ nullptr };
        Microsoft::UI::Windowing::AppWindow m_appWindow{ nullptr };
        Microsoft::UI::Windowing::OverlappedPresenter m_windowPresenter{ nullptr };
        Microsoft::UI::Windowing::OverlappedPresenterState m_currentWindowState{ Microsoft::UI::Windowing::OverlappedPresenterState::Restored };
        winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer m_saveDebounceTimer{ nullptr };
        winrt::event_token m_saveDebounceToken{};
        bool m_pendingSave{ false };
        HICON m_hIconBig{ nullptr };

        bool m_isCapturing{ false };
        int m_captureTarget{ 0 }; // 0 = Toggle, 1 = Force Dark, 2 = Force Light
        bool m_isUpdatingUI{ false };
        int m_lastAppliedTheme{ -1 };
        int m_lastAppliedTransparency{ -1 };
        std::shared_ptr<std::atomic<bool>> m_isAppExiting{ std::make_shared<std::atomic<bool>>(false) };
        std::shared_ptr<std::atomic<bool>> m_isClosingFlag{ std::make_shared<std::atomic<bool>>(false) };
        bool m_isClosing{ false };
        bool m_trayTabLoaded{ false };
        bool m_scheduleTabLoaded{ false };
        bool m_aboutTabLoaded{ false };
        bool m_updateCheckInProgress{ false };
        bool m_updateDownloadInProgress{ false };
        bool m_hasAvailableUpdate{ false };
        UpdateManager::ReleaseInfo m_availableUpdate;
        std::wstring m_lastNavTag{ L"General" };
        std::wstring m_lastSearchQuery;
        bool m_isShowingSearchResults{ false };

        winrt::Microsoft::UI::Xaml::Controls::StackPanel m_generalPanel{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::StackPanel m_trayPanel{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::StackPanel m_shortcutsPanel{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::StackPanel m_schedulePanel{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::StackPanel m_osdPanel{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::StackPanel m_aboutPanel{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::StackPanel m_searchResultsPanel{ nullptr };
    };
}

namespace winrt::ThemeSwitcherApp::factory_implementation
{
    struct SettingsWindow : SettingsWindowT<SettingsWindow, implementation::SettingsWindow>
    {
    };
}

void ShowSettingsWindow();
void ShowSettingsAboutPage();
void CloseSettingsWindow();
void FlushSettingsPendingSave();
void OnSettingsThemeChanged();
