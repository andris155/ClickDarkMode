#include "pch.h"
#include "OverlayWindow.h"
#include "OverlayWindow.xaml.h"

OverlayWindow g_OverlayWindow;

static winrt::ThemeSwitcherApp::OverlayWindow s_overlayWindow{ nullptr };

static winrt::ThemeSwitcherApp::implementation::OverlayWindow* GetImpl()
{
    if (!s_overlayWindow)
    {
        try
        {
            s_overlayWindow = winrt::make<winrt::ThemeSwitcherApp::implementation::OverlayWindow>();
        }
        catch (...)
        {
        }
    }
    if (s_overlayWindow)
    {
        return winrt::get_self<winrt::ThemeSwitcherApp::implementation::OverlayWindow>(s_overlayWindow);
    }
    return nullptr;
}

OverlayWindow::~OverlayWindow()
{
    Destroy();
}

bool OverlayWindow::Create()
{
    return (GetImpl() != nullptr);
}

void OverlayWindow::Show(int themeState, const std::wstring& target)
{
    auto p = GetImpl();
    if (p)
    {
        p->Show(themeState, target);
    }
}

void OverlayWindow::PreArm(int nextExpectedState, const std::wstring& target)
{
    if (s_overlayWindow)
    {
        auto p = winrt::get_self<winrt::ThemeSwitcherApp::implementation::OverlayWindow>(s_overlayWindow);
        if (p) p->PreArm(nextExpectedState, target);
    }
}

void OverlayWindow::SyncWithSystem()
{
    if (s_overlayWindow)
    {
        auto p = winrt::get_self<winrt::ThemeSwitcherApp::implementation::OverlayWindow>(s_overlayWindow);
        if (p) p->SyncWithSystem();
    }
}

void OverlayWindow::Destroy()
{
    if (s_overlayWindow)
    {
        auto p = winrt::get_self<winrt::ThemeSwitcherApp::implementation::OverlayWindow>(s_overlayWindow);
        if (p) p->DestroyWindow();
        s_overlayWindow = nullptr;
    }
}

void OverlayWindow::ResetGraphicsResources()
{
    // Create the replacement window BEFORE closing the old one so the WinUI 3 window count
    // never drops to 0 (which can trigger FrameworkApplication::StartDesktop / ShutdownQueue).
    auto oldWindow = s_overlayWindow;
    s_overlayWindow = nullptr;
    Create();
    if (oldWindow)
    {
        auto p = winrt::get_self<winrt::ThemeSwitcherApp::implementation::OverlayWindow>(oldWindow);
        if (p) p->DestroyWindow();
        oldWindow = nullptr;
    }
}

void OverlayWindow::RefreshOnDisplayChange()
{
    if (s_overlayWindow)
    {
        auto p = winrt::get_self<winrt::ThemeSwitcherApp::implementation::OverlayWindow>(s_overlayWindow);
        if (p) p->RefreshOnDisplayChange();
    }
}
