#pragma once

#include "App.xaml.g.h"

namespace winrt::ThemeSwitcherApp::implementation
{
    struct App : AppT<App>
    {
        App();

        void OnLaunched(Microsoft::UI::Xaml::LaunchActivatedEventArgs const&);
    };
}

void ShowSettingsWindow();
void ShowSettingsAboutPage();
void CloseSettingsWindow();
void FlushSettingsPendingSave();
void OnSettingsThemeChanged();
void ExitApp();
