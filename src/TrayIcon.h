#pragma once

#include <windows.h>
#include <shellapi.h>
#include <string>
#include <memory>
#include <winrt/Windows.Foundation.h>

namespace TrayIcon {

bool Init(HWND hWnd);
void Remove();
void SyncUI();
void ShowContextMenu();
void CloseTrayMenu();
void ShowBalloonNotification(const std::wstring& title, const std::wstring& message);
void HandleTrayMessage(WPARAM wParam, LPARAM lParam);

struct PickedIconResult {
    bool picked = false;
    std::wstring file;
    int number = 1;
};

HICON LoadIconResource(const std::wstring& path, int iconNumber, int cx, int cy);
bool PickIcon(HWND hWndParent, std::wstring& inOutFile, int& inOutNumber);
winrt::Windows::Foundation::IAsyncOperation<bool> PickIconFileAsync(HWND hWndParent, std::shared_ptr<PickedIconResult> result);
bool IsBundledIcon(const std::wstring& path);

} // namespace TrayIcon
