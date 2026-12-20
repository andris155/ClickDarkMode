#pragma once

#include <windows.h>
#include <shellscalingapi.h>
#include <winrt/Microsoft.UI.Interop.h>
#include <winrt/Microsoft.UI.Windowing.h>

#pragma comment(lib, "shcore.lib")

class DpiHelper {
public:
    static UINT GetDpiForDisplayArea(winrt::Microsoft::UI::Windowing::DisplayArea const& displayArea) {
        if (displayArea) {
            HMONITOR hMon = winrt::Microsoft::UI::GetMonitorFromDisplayId(displayArea.DisplayId());
            return GetDpiForMonitor(hMon);
        }
        return 0;
    }

    static UINT GetDpiForMonitor(HMONITOR hMon) {
        if (hMon) {
            UINT dpiX = 0, dpiY = 0;
            if (SUCCEEDED(::GetDpiForMonitor(hMon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) && dpiY > 0) {
                return dpiY;
            }
        }
        return 0;
    }

    static int Scale(int value, UINT dpi) {
        return MulDiv(value, dpi, 96);
    }
};
