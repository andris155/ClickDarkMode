#include "pch.h"
#include "ScheduleManager.h"
#include "SolarCalculator.h"
#include "ThemeManager.h"
#include "ThemeHelper.h"
#include "Settings.h"
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.Windows.System.Power.h>
#include <powersetting.h>
#include <atomic>
#include <chrono>

#pragma comment(lib, "Powrprof.lib")

namespace ScheduleManager {

static std::atomic<HWND> s_hWnd{ NULL };
static winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer s_tickTimer{ nullptr };
static bool s_scheduleTimerActive = false;
static bool s_powerRuleDeferred = false;
static bool s_powerRestoreDeferred = false;

static void UpdateScheduleTimer() {
    bool needTimer = (g_Settings.scheduleMode != 0) || s_powerRuleDeferred || s_powerRestoreDeferred;
    if (needTimer && !s_scheduleTimerActive) {
        if (s_tickTimer) {
            s_tickTimer.Start();
            s_scheduleTimerActive = true;
        }
    } else if (!needTimer && s_scheduleTimerActive) {
        if (s_tickTimer) {
            s_tickTimer.Stop();
        }
        s_scheduleTimerActive = false;
    }
}

static int s_lastEvaluatedState = -1;
static int s_manualOverrideDesiredState = -1;
static bool s_lastOnBattery = false;
static bool s_lastEnergySaver = false;
static bool s_powerInitialized = false;
static bool s_switchedToDarkByPower = false;
static std::atomic<bool> s_hasAcDcOverride{ false };
static std::atomic<bool> s_acDcOverride{ false };
static winrt::event_token s_energySaverToken{};
static winrt::event_token s_powerSupplyToken{};
static PVOID s_epmHandle = nullptr;
static std::atomic<int> s_effectivePowerMode{ -1 };

_Function_class_(EFFECTIVE_POWER_MODE_CALLBACK)
static VOID WINAPI EffectivePowerModeCallback(EFFECTIVE_POWER_MODE mode, VOID*) {
    s_effectivePowerMode.store(static_cast<int>(mode));
    HWND hWnd = s_hWnd.load();
    if (hWnd) {
        PostMessageW(hWnd, WM_APP + 10, static_cast<WPARAM>(mode), 0);
    }
}

static bool IsOnBatteryOnly() {
    if (s_hasAcDcOverride) {
        return s_acDcOverride;
    }
    try {
        using namespace winrt::Microsoft::Windows::System::Power;
        if (PowerManager::BatteryStatus() != BatteryStatus::NotPresent) {
            return PowerManager::PowerSupplyStatus() == PowerSupplyStatus::NotPresent;
        }
        return false;
    } catch (...) {}
    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps)) {
        return (sps.ACLineStatus == 0) && ((sps.BatteryFlag & 128) == 0);
    }
    return false;
}

static bool IsEnergySaverEnabled() {
    SYSTEM_POWER_STATUS sps{};
    bool hasSps = (GetSystemPowerStatus(&sps) != FALSE);
    bool noBatteryDesktop = hasSps && ((sps.BatteryFlag & 128) != 0);

    int epm = s_effectivePowerMode.load();
    if (epm == EffectivePowerModeEnergySaverHighSavings ||
        (noBatteryDesktop && epm == EffectivePowerModeEnergySaverStandard)) {
        return true;
    }
    if (hasSps && sps.SystemStatusFlag != 0) {
        return true;
    }
    try {
        return winrt::Microsoft::Windows::System::Power::PowerManager::EnergySaverStatus() ==
               winrt::Microsoft::Windows::System::Power::EnergySaverStatus::On;
    } catch (...) {}
    return false;
}

void Init(HWND hWnd) {
    s_hWnd = hWnd;
    auto dq = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
    if (dq && !s_tickTimer) {
        s_tickTimer = dq.CreateTimer();
        s_tickTimer.Interval(std::chrono::milliseconds(30000));
        s_tickTimer.IsRepeating(true);
        s_tickTimer.Tick([](auto&&, auto&&) {
            Tick();
        });
    }
    UpdateScheduleTimer();
    if (!s_epmHandle) {
        HRESULT hrEpm = PowerRegisterForEffectivePowerModeNotifications(
            EFFECTIVE_POWER_MODE_V2,
            EffectivePowerModeCallback,
            nullptr,
            &s_epmHandle
        );
        if (FAILED(hrEpm)) {
            s_epmHandle = nullptr;
        }
    }
    try {
        using namespace winrt::Microsoft::Windows::System::Power;
        if (s_powerSupplyToken.value == 0) {
            s_powerSupplyToken = PowerManager::PowerSupplyStatusChanged(
                [dq](auto&&, auto&&) {
                    if (dq) {
                        dq.TryEnqueue([]() {
                            if (s_hWnd.load() == NULL) return;
                            s_hasAcDcOverride = false;
                            CheckPowerRules(false);
                        });
                    } else if (HWND h = s_hWnd.load()) {
                        s_hasAcDcOverride = false;
                        PostMessageW(h, WM_POWERBROADCAST, PBT_APMPOWERSTATUSCHANGE, 0);
                    }
                });
        }
        if (s_energySaverToken.value == 0) {
            s_energySaverToken = PowerManager::EnergySaverStatusChanged(
                [dq](auto&&, auto&&) {
                    if (dq) {
                        dq.TryEnqueue([]() {
                            if (s_hWnd.load() == NULL) return;
                            CheckPowerRules(false);
                        });
                    } else if (HWND h = s_hWnd.load()) {
                        PostMessageW(h, WM_POWERBROADCAST, PBT_APMPOWERSTATUSCHANGE, 0);
                    }
                });
        }
    } catch (...) {}
    CheckPowerRules(false);
    Tick();
}

void Uninit() {
    if (s_epmHandle) {
        PowerUnregisterFromEffectivePowerModeNotifications(s_epmHandle);
        s_epmHandle = nullptr;
    }
    if (s_powerSupplyToken.value != 0) {
        try {
            winrt::Microsoft::Windows::System::Power::PowerManager::PowerSupplyStatusChanged(s_powerSupplyToken);
        } catch (...) {}
        s_powerSupplyToken = {};
    }
    if (s_energySaverToken.value != 0) {
        try {
            winrt::Microsoft::Windows::System::Power::PowerManager::EnergySaverStatusChanged(s_energySaverToken);
        } catch (...) {}
        s_energySaverToken = {};
    }
    if (s_tickTimer) {
        s_tickTimer.Stop();
        s_tickTimer = nullptr;
    }
    s_hWnd = NULL;
    s_scheduleTimerActive = false;
    s_lastEvaluatedState = -1;
    s_manualOverrideDesiredState = -1;
    s_powerInitialized = false;
    s_lastOnBattery = false;
    s_lastEnergySaver = false;
    s_switchedToDarkByPower = false;
    s_powerRuleDeferred = false;
    s_powerRestoreDeferred = false;
    s_hasAcDcOverride = false;
    s_acDcOverride = false;
    s_effectivePowerMode.store(-1);
}

TodaySunInfo GetTodaySunInfo(double lat, double lon) {
    TodaySunInfo info;
    SYSTEMTIME st;
    GetLocalTime(&st);
    auto times = SolarCalculator::Calculate(lat, lon, st);
    info.isPolarDay = times.isPolarDay;
    info.isPolarNight = times.isPolarNight;
    if (times.hasSunrise && times.hasSunset) {
        info.valid = true;
        info.riseHour = times.sunriseHour;
        info.riseMin = times.sunriseMinute;
        info.setHour = times.sunsetHour;
        info.setMin = times.sunsetMinute;

        int effRise = (times.sunriseHour * 60 + times.sunriseMinute + g_Settings.scheduleSunriseOffset) % 1440;
        if (effRise < 0) effRise += 1440;
        int effSet = (times.sunsetHour * 60 + times.sunsetMinute + g_Settings.scheduleSunsetOffset) % 1440;
        if (effSet < 0) effSet += 1440;

        info.effectiveRiseHour = effRise / 60;
        info.effectiveRiseMin = effRise % 60;
        info.effectiveSetHour = effSet / 60;
        info.effectiveSetMin = effSet % 60;
    }
    return info;
}

static int GetScheduleOnlyDesiredState() {
    if (g_Settings.scheduleMode == 0) {
        return -1; // Disabled (Manual only)
    }

    SYSTEMTIME st;
    GetLocalTime(&st);
    int nowM = st.wHour * 60 + st.wMinute;

    if (g_Settings.scheduleMode == 1) {
        // Custom Time Schedule
        int lightM = g_Settings.scheduleLightHour * 60 + g_Settings.scheduleLightMinute;
        int darkM = g_Settings.scheduleDarkHour * 60 + g_Settings.scheduleDarkMinute;

        if (lightM < darkM) {
            // Light during day, Dark during night
            return (nowM >= lightM && nowM < darkM) ? 1 : 0;
        } else if (darkM < lightM) {
            // Inverted schedule
            return (nowM >= darkM && nowM < lightM) ? 0 : 1;
        } else {
            return -1;
        }
    } else if (g_Settings.scheduleMode == 2) {
        // Sunrise / Sunset Sync
        auto times = SolarCalculator::Calculate(g_Settings.scheduleLatitude, g_Settings.scheduleLongitude, st);
        if (times.hasSunrise && times.hasSunset) {
            int riseM = (times.sunriseHour * 60 + times.sunriseMinute + g_Settings.scheduleSunriseOffset) % 1440;
            if (riseM < 0) riseM += 1440;
            int setM = (times.sunsetHour * 60 + times.sunsetMinute + g_Settings.scheduleSunsetOffset) % 1440;
            if (setM < 0) setM += 1440;

            if (riseM < setM) {
                return (nowM >= riseM && nowM < setM) ? 1 : 0;
            } else if (setM < riseM) {
                return (nowM >= setM && nowM < riseM) ? 0 : 1;
            } else {
                return -1;
            }
        } else if (times.isPolarNight) {
            return 0;
        } else if (times.isPolarDay) {
            return 1;
        }
    }

    return -1;
}

int GetDesiredThemeState() {
    int schedDesired = GetScheduleOnlyDesiredState();
    if (schedDesired == -1) {
        return -1; // Disabled or no active schedule target
    }

    if ((g_Settings.darkOnBattery && IsOnBatteryOnly()) ||
        (g_Settings.darkOnEnergySaver && IsEnergySaverEnabled())) {
        return 0; // Power/Battery rule keeps Dark mode active
    }

    return schedDesired;
}

void Tick() {
    if (s_powerRuleDeferred || s_powerRestoreDeferred) {
        CheckPowerRules(false);
    }

    int desired = GetDesiredThemeState();
    if (desired == -1) {
        s_lastEvaluatedState = -1;
        s_manualOverrideDesiredState = -1;
        return;
    }

    int schedDesired = GetScheduleOnlyDesiredState();
    if (s_manualOverrideDesiredState != -1) {
        if (schedDesired == s_manualOverrideDesiredState) {
            s_lastEvaluatedState = desired;
            return;
        }
        s_manualOverrideDesiredState = -1;
    }

    if (s_lastEvaluatedState != desired) {
        int current = ThemeManager::GetState();
        if (current != desired) {
            if (g_Settings.scheduleDeferFullscreen && ThemeHelper::IsFullscreenOrPresentationActive()) {
                return;
            }
            ThemeManager::SetState(desired, g_Settings.scheduleShowOsd);
        }
        s_lastEvaluatedState = desired;
    }
}

void Refresh(bool clearManualOverride) {
    if (clearManualOverride) {
        s_manualOverrideDesiredState = -1;
    }
    s_lastEvaluatedState = -1;
    UpdateScheduleTimer();
    Tick();
}

void CheckPowerRules(bool triggeredByToggleChange) {
    bool onBattery = IsOnBatteryOnly();
    bool energySaver = IsEnergySaverEnabled();

    bool batteryActive = g_Settings.darkOnBattery && onBattery;
    bool energyActive = g_Settings.darkOnEnergySaver && energySaver;
    bool anyPowerRuleActive = batteryActive || energyActive;

    bool batteryJustActivated = batteryActive && (!s_powerInitialized || !s_lastOnBattery || triggeredByToggleChange);
    bool energySaverJustActivated = energyActive && (!s_powerInitialized || !s_lastEnergySaver || triggeredByToggleChange);

    bool powerReleased = (s_powerInitialized && !onBattery && s_lastOnBattery && g_Settings.darkOnBattery) ||
                         (s_powerInitialized && !energySaver && s_lastEnergySaver && g_Settings.darkOnEnergySaver);

    if (batteryJustActivated || energySaverJustActivated) {
        if (ThemeManager::GetState() != 0) {
            if (g_Settings.scheduleDeferFullscreen && ThemeHelper::IsFullscreenOrPresentationActive()) {
                s_powerRuleDeferred = true;
                UpdateScheduleTimer();
                return;
            }
            ThemeManager::SetState(0, g_Settings.scheduleShowOsd);
            s_switchedToDarkByPower = true;
        }
        s_powerRuleDeferred = false;
        s_powerRestoreDeferred = false;
        UpdateScheduleTimer();
        s_lastOnBattery = onBattery;
        s_lastEnergySaver = energySaver;
        s_powerInitialized = true;
        if (g_Settings.scheduleMode != 0) {
            s_lastEvaluatedState = 0;
        }
    } else if (powerReleased && !anyPowerRuleActive) {
        bool wasSwitchedByPower = s_switchedToDarkByPower;

        if (!wasSwitchedByPower) {
            s_powerRuleDeferred = false;
            s_powerRestoreDeferred = false;
            UpdateScheduleTimer();
            s_lastOnBattery = onBattery;
            s_lastEnergySaver = energySaver;
            s_powerInitialized = true;
            if (g_Settings.scheduleMode != 0) {
                Refresh(false);
            }
            return;
        }

        int schedDesired = GetScheduleOnlyDesiredState();
        if (schedDesired == 0) {
            // Schedule is enabled and currently in Dark mode period: stay Dark
            s_switchedToDarkByPower = false;
            s_powerRuleDeferred = false;
            s_powerRestoreDeferred = false;
            UpdateScheduleTimer();
            s_lastOnBattery = onBattery;
            s_lastEnergySaver = energySaver;
            s_powerInitialized = true;
            s_lastEvaluatedState = 0;
            return;
        }

        if (ThemeManager::GetState() != 1) {
            if (g_Settings.scheduleDeferFullscreen && ThemeHelper::IsFullscreenOrPresentationActive()) {
                s_powerRestoreDeferred = true;
                UpdateScheduleTimer();
                return;
            }
            s_switchedToDarkByPower = false;
            ThemeManager::SetState(1, g_Settings.scheduleShowOsd);
        } else {
            s_switchedToDarkByPower = false;
        }
        s_powerRuleDeferred = false;
        s_powerRestoreDeferred = false;
        UpdateScheduleTimer();
        s_lastOnBattery = onBattery;
        s_lastEnergySaver = energySaver;
        s_powerInitialized = true;
        if (schedDesired == 1) {
            s_lastEvaluatedState = 1;
        }
    } else {
        bool pendingRestore = (triggeredByToggleChange || s_powerRestoreDeferred) && !anyPowerRuleActive && s_switchedToDarkByPower;
        s_powerRuleDeferred = false;
        s_lastOnBattery = onBattery;
        s_lastEnergySaver = energySaver;
        s_powerInitialized = true;
        if (pendingRestore) {
            if (g_Settings.scheduleMode != 0) {
                s_powerRestoreDeferred = false;
                s_switchedToDarkByPower = false;
                Refresh();
            } else if (ThemeManager::GetState() != 1) {
                if (g_Settings.scheduleDeferFullscreen && ThemeHelper::IsFullscreenOrPresentationActive()) {
                    s_powerRestoreDeferred = true;
                } else {
                    s_powerRestoreDeferred = false;
                    s_switchedToDarkByPower = false;
                    ThemeManager::SetState(1, g_Settings.scheduleShowOsd);
                }
            } else {
                s_powerRestoreDeferred = false;
                s_switchedToDarkByPower = false;
            }
        } else {
            s_powerRestoreDeferred = false;
        }
        UpdateScheduleTimer();
    }
}

void OnPowerResume() {
    s_hasAcDcOverride = false;
    CheckPowerRules(false);
    Refresh(false);
}

void ClearPowerDarkOverride() {
    s_switchedToDarkByPower = false;
    if (s_powerRuleDeferred || s_powerRestoreDeferred) {
        s_powerRuleDeferred = false;
        s_powerRestoreDeferred = false;
        s_lastOnBattery = IsOnBatteryOnly();
        s_lastEnergySaver = IsEnergySaverEnabled();
        s_powerInitialized = true;
        UpdateScheduleTimer();
    }
    int schedDesired = GetScheduleOnlyDesiredState();
    if (schedDesired != -1) {
        s_manualOverrideDesiredState = schedDesired;
    }
}

void OnAcDcBroadcast(bool onBattery) {
    s_hasAcDcOverride = true;
    s_acDcOverride = onBattery;
    CheckPowerRules(false);
}

} // namespace ScheduleManager
