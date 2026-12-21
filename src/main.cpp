#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>
#include <objidl.h>
#include <shellapi.h>
#include <mmsystem.h>
#include <psapi.h>
#include <string>
#include <vector>
#include <map>
#include <thread>
#include <mutex>
#include <atomic>
#include <cmath>
#include <algorithm>

#include "config.hpp"
#include "providers.hpp"
#include "render.hpp"
#include "settings_wnd.hpp"

static constexpr UINT WM_QUOTA_UPDATED = WM_APP + 1;
static constexpr UINT_PTR TIMER_DOCK       = 1;
static constexpr UINT_PTR TIMER_ANIM       = 2;
static constexpr UINT_PTR TIMER_REFRESH    = 4;
static constexpr UINT_PTR TIMER_BLINK      = 5;
static constexpr UINT_PTR TIMER_TOAST      = 6;
static constexpr UINT_PTR TIMER_SET_ANIM   = 7;

static constexpr UINT IDM_SETTINGS   = 1001;
static constexpr UINT IDM_REFRESH    = 1002;
static constexpr UINT IDM_TEST_RESET = 1003;
static constexpr UINT IDM_EXIT       = 1004;

struct AppState {
    appcfg::AppConfig cfg;
    HWND hwndIcon = nullptr;
    HWND hwndFlyout = nullptr;
    HWND hwndSettings = nullptr;
    HWND hwndToast = nullptr;

    std::mutex dataMutex;
    std::vector<quota::AgentQuota> agents;
    std::map<std::wstring, double> lastRemainingMap;
    bool hasBaseline = false;

    std::atomic<bool> refreshing{ false };
    std::atomic<bool> shuttingDown{ false };

    // Icon geometry & hover state (driven by geometric GetCursorPos so it NEVER sticks!)
    int iconX = 0, iconY = 0, iconW = 34, iconH = 36;
    bool iconVisible = false;
    bool iconHovered = false;
    bool flyoutHovered = false;
    DWORD lastInsideTick = 0;

    // Dragging vs short click on taskbar icon
    bool pointerDown = false;
    bool dragging = false;
    int dragStartMouseX = 0;
    int dragStartOffset = 128;

    // High-precision animation timer refcount (1ms only while animating, 0% overhead when idle!)
    int activeAnimCount = 0;

    // Flyout state
    HBITMAP flyoutBmp = nullptr;
    uirender::FlyoutRenderResult flyoutInfo;
    int flyoutX = 0;
    int flyoutTargetY = 0;
    bool flyoutWanted = false;
    float flyoutProgress = 0.0f;
    DWORD lastAnimTick = 0;
    bool flyoutShown = false;

    // Reset blink animation on taskbar icon
    bool blinking = false;
    DWORD blinkStartTick = 0;
    float blinkIntensity = 0.0f;

    // Reset toast banner state
    HBITMAP toastBmp = nullptr;
    int toastW = 0, toastH = 0, toastX = 0, toastTargetY = 0;
    bool toastActive = false;
    DWORD toastStartTick = 0;

    // Settings window state + smooth fade/slide + hover highlights
    HBITMAP settingsBmp = nullptr;
    settingsui::SettingsRenderResult settingsInfo;
    int settingsX = 0, settingsTargetY = 0;
    bool settingsShown = false;
    bool settingsWanted = false;
    float settingsProgress = 0.0f;
    DWORD lastSetAnimTick = 0;
    int settingsHoverIdx = -1;
    bool settingsDragging = false;
    POINT settingsDragOffset{};
};

static AppState g_app;

static void acquire_hi_res_timer() {
    if (g_app.activeAnimCount++ == 0) timeBeginPeriod(1);
}

static void release_hi_res_timer() {
    if (g_app.activeAnimCount > 0 && --g_app.activeAnimCount == 0) timeEndPeriod(1);
}

static float get_dpi_scale(HWND hwnd) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    auto fn = (GetDpiForWindowFn)GetProcAddress(user32, "GetDpiForWindow");
    if (fn && hwnd) {
        UINT dpi = fn(hwnd);
        if (dpi > 0) return dpi / 96.0f;
    }
    return 1.0f;
}

static void trim_memory() {
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

static bool get_taskbar_geometry(RECT& tbRect, RECT& trayRect, bool& visible) {
    visible = false;
    HWND tb = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!tb || !GetWindowRect(tb, &tbRect)) return false;

    HMONITOR mon = MonitorFromWindow(tb, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{ sizeof(mi) };
    bool onScreen = true;
    if (mon && GetMonitorInfoW(mon, &mi)) {
        int interTop = std::max(tbRect.top, mi.rcMonitor.top);
        int interBot = std::min(tbRect.bottom, mi.rcMonitor.bottom);
        onScreen = (interBot - interTop) >= 20;
    }

    visible = IsWindowVisible(tb) && (tbRect.bottom - tbRect.top) >= 24 && onScreen;

    HWND tray = FindWindowExW(tb, nullptr, L"TrayNotifyWnd", nullptr);
    if (tray && GetWindowRect(tray, &trayRect)) return true;

    trayRect = { tbRect.right - 220, tbRect.top, tbRect.right, tbRect.bottom };
    return true;
}

// Ensure hwndIcon is strictly ABOVE Shell_TrayWnd in Z-order (prevents taskbar stealing cursor!)
static void ensure_above_taskbar(HWND hwnd) {
    HWND tb = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!tb || !hwnd) return;

    // Walk upwards from Shell_TrayWnd; if we encounter hwnd, hwnd is already above tb.
    bool alreadyAbove = false;
    HWND cur = GetWindow(tb, GW_HWNDPREV);
    int limit = 24;
    while (cur && limit-- > 0) {
        if (cur == hwnd) { alreadyAbove = true; break; }
        cur = GetWindow(cur, GW_HWNDPREV);
    }

    if (!alreadyAbove) {
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

static void repaint_icon() {
    if (!g_app.hwndIcon || !g_app.iconVisible) return;
    float scale = get_dpi_scale(g_app.hwndIcon);
    int w = 0, h = 0;
    HBITMAP hbm = uirender::render_taskbar_icon(scale, g_app.cfg, g_app.iconHovered, g_app.blinkIntensity, w, h);
    g_app.iconW = w;
    g_app.iconH = h;
    uirender::present_layered(g_app.hwndIcon, hbm, g_app.iconX, g_app.iconY, w, h, 255);
    DeleteObject(hbm);
}

static void start_icon_blink() {
    if (!g_app.cfg.blinkOnReset) return;
    if (!g_app.blinking) acquire_hi_res_timer();
    g_app.blinking = true;
    g_app.blinkStartTick = GetTickCount();
    SetTimer(g_app.hwndIcon, TIMER_BLINK, 16, nullptr);
}

static void stop_icon_blink() {
    if (!g_app.blinking) return;
    g_app.blinking = false;
    g_app.blinkIntensity = 0.0f;
    KillTimer(g_app.hwndIcon, TIMER_BLINK);
    release_hi_res_timer();
    repaint_icon();
}

static void show_reset_toast(quota::ProviderId id, const std::wstring& title, const std::wstring& body) {
    if (!g_app.cfg.notifyOnReset || !g_app.hwndToast) return;

    if (g_app.toastBmp) { DeleteObject(g_app.toastBmp); g_app.toastBmp = nullptr; }

    float scale = get_dpi_scale(g_app.hwndIcon);
    g_app.toastBmp = uirender::render_reset_toast(scale, id, title, body, g_app.toastW, g_app.toastH);

    int scrW = GetSystemMetrics(SM_CXSCREEN);
    int scrH = GetSystemMetrics(SM_CYSCREEN);
    g_app.toastX = scrW - g_app.toastW - (int)(12.0f * scale);
    g_app.toastTargetY = scrH - g_app.toastH - (int)(54.0f * scale);

    if (!g_app.toastActive) acquire_hi_res_timer();
    g_app.toastActive = true;
    g_app.toastStartTick = GetTickCount();

    ShowWindow(g_app.hwndToast, SW_SHOWNOACTIVATE);
    SetTimer(g_app.hwndIcon, TIMER_TOAST, 12, nullptr);
    MessageBeep(MB_OK);
}

static void dismiss_toast() {
    if (g_app.toastActive) release_hi_res_timer();
    g_app.toastActive = false;
    KillTimer(g_app.hwndIcon, TIMER_TOAST);
    if (g_app.hwndToast) ShowWindow(g_app.hwndToast, SW_HIDE);
    if (g_app.toastBmp) { DeleteObject(g_app.toastBmp); g_app.toastBmp = nullptr; }
}

static void rebuild_flyout_bitmap() {
    if (g_app.flyoutBmp) { DeleteObject(g_app.flyoutBmp); g_app.flyoutBmp = nullptr; }
    std::vector<quota::AgentQuota> snap;
    {
        std::lock_guard<std::mutex> lk(g_app.dataMutex);
        snap = g_app.agents;
    }
    if (snap.empty()) {
        quota::AgentQuota loading;
        loading.name = g_app.cfg.russian ? L"Загрузка…" : L"Loading…";
        loading.status = quota::Status::NeedsSetup;
        snap.push_back(loading);
    }
    float scale = get_dpi_scale(g_app.hwndIcon);
    g_app.flyoutBmp = uirender::render_flyout_card(scale, snap, g_app.cfg.showUsedPercent, g_app.refreshing.load(), g_app.cfg.russian, g_app.flyoutInfo);

    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int fx = g_app.iconX + (g_app.iconW - g_app.flyoutInfo.widthPx) / 2;
    if (fx + g_app.flyoutInfo.widthPx > screenW - 4) fx = screenW - g_app.flyoutInfo.widthPx - 4;
    if (fx < 4) fx = 4;

    int fy = g_app.iconY - g_app.flyoutInfo.heightPx + (int)(8.0f * scale);
    if (fy < 4) fy = 4;

    g_app.flyoutX = fx;
    g_app.flyoutTargetY = fy;
}

// Smooth easing curves for the 4 animation modes
static void eval_flyout_anim(float p, int animStyle, bool opening, float scale, int& outSlidePx, BYTE& outAlpha) {
    p = std::clamp(p, 0.0f, 1.0f);
    if (animStyle == 3) { // None
        outSlidePx = 0;
        outAlpha = p > 0.01f ? 255 : 0;
        return;
    }
    if (animStyle == 2) { // Pure Fade
        float e = 1.0f - std::pow(1.0f - p, 3.0f);
        outSlidePx = 0;
        outAlpha = (BYTE)std::clamp((int)std::round(e * 255.0f), 0, 255);
        return;
    }
    if (animStyle == 1) { // Crisp Spring (overshoots ~2.5px softly on open!)
        float eAlpha = 1.0f - std::pow(1.0f - p, 3.0f);
        outAlpha = (BYTE)std::clamp((int)std::round(eAlpha * 255.0f), 0, 255);
        if (opening) {
            // Back-ease-out overshoot
            const float c1 = 1.65f;
            const float c3 = c1 + 1.0f;
            float u = p - 1.0f;
            float back = 1.0f + c3 * u * u * u + c1 * u * u;
            outSlidePx = (int)std::round((1.0f - back) * 12.0f * scale);
        } else {
            float e = 1.0f - std::pow(1.0f - p, 3.0f);
            outSlidePx = (int)std::round((1.0f - e) * 8.0f * scale);
        }
        return;
    }
    // Default 0: Silky Win11 Quartic Ease-Out Slide
    float e = 1.0f - std::pow(1.0f - p, 4.0f);
    outSlidePx = (int)std::round((1.0f - e) * 10.0f * scale);
    outAlpha = (BYTE)std::clamp((int)std::round(e * 255.0f), 0, 255);
}

static void render_flyout_frame() {
    if (!g_app.flyoutBmp || !g_app.hwndFlyout) return;
    float scale = get_dpi_scale(g_app.hwndIcon);
    int slideOffset = 0;
    BYTE alpha = 255;
    eval_flyout_anim(g_app.flyoutProgress, g_app.cfg.animStyle, g_app.flyoutWanted, scale, slideOffset, alpha);

    if (!g_app.flyoutShown && alpha > 0) {
        ShowWindow(g_app.hwndFlyout, SW_SHOWNOACTIVATE);
        g_app.flyoutShown = true;
    }

    uirender::present_layered(
        g_app.hwndFlyout,
        g_app.flyoutBmp,
        g_app.flyoutX,
        g_app.flyoutTargetY + slideOffset,
        g_app.flyoutInfo.widthPx,
        g_app.flyoutInfo.heightPx,
        alpha);

    SetWindowPos(g_app.hwndFlyout, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

static bool g_flyoutTimerRunning = false;

static void start_flyout_anim_timer() {
    if (!g_flyoutTimerRunning) {
        g_flyoutTimerRunning = true;
        acquire_hi_res_timer();
        SetTimer(g_app.hwndIcon, TIMER_ANIM, 10, nullptr);
    }
    g_app.lastAnimTick = GetTickCount();
}

static void stop_flyout_anim_timer() {
    if (g_flyoutTimerRunning) {
        g_flyoutTimerRunning = false;
        KillTimer(g_app.hwndIcon, TIMER_ANIM);
        release_hi_res_timer();
    }
}

static void open_flyout() {
    stop_icon_blink();
    g_app.lastInsideTick = GetTickCount();
    if (!g_app.flyoutWanted) {
        g_app.flyoutWanted = true;
        rebuild_flyout_bitmap();
        if (g_app.cfg.animStyle == 3) {
            g_app.flyoutProgress = 1.0f;
            render_flyout_frame();
        } else {
            start_flyout_anim_timer();
        }
    }
}

static void close_flyout_animated() {
    if (g_app.flyoutWanted) {
        g_app.flyoutWanted = false;
        if (g_app.cfg.animStyle == 3) {
            stop_flyout_anim_timer();
            g_app.flyoutProgress = 0.0f;
            if (g_app.flyoutShown) {
                ShowWindow(g_app.hwndFlyout, SW_HIDE);
                g_app.flyoutShown = false;
            }
            if (g_app.flyoutBmp) { DeleteObject(g_app.flyoutBmp); g_app.flyoutBmp = nullptr; }
            trim_memory();
        } else {
            start_flyout_anim_timer();
        }
    }
}

// ======================= SETTINGS WINDOW + SMOOTH ANIMATION =======================
static bool g_setAnimRunning = false;

static void start_settings_anim() {
    if (!g_setAnimRunning) {
        g_setAnimRunning = true;
        acquire_hi_res_timer();
        SetTimer(g_app.hwndIcon, TIMER_SET_ANIM, 10, nullptr);
    }
    g_app.lastSetAnimTick = GetTickCount();
}

static void stop_settings_anim() {
    if (g_setAnimRunning) {
        g_setAnimRunning = false;
        KillTimer(g_app.hwndIcon, TIMER_SET_ANIM);
        release_hi_res_timer();
    }
}

static void render_settings_frame() {
    if (!g_app.settingsBmp || !g_app.hwndSettings) return;
    float scale = get_dpi_scale(g_app.hwndIcon);
    float p = std::clamp(g_app.settingsProgress, 0.0f, 1.0f);
    float e = 1.0f - std::pow(1.0f - p, 4.0f);
    int slide = (int)std::round((1.0f - e) * 10.0f * scale);
    BYTE alpha = (BYTE)std::clamp((int)std::round(e * 255.0f), 0, 255);

    if (!g_app.settingsShown && alpha > 0) {
        ShowWindow(g_app.hwndSettings, SW_SHOW);
        SetForegroundWindow(g_app.hwndSettings);
        g_app.settingsShown = true;
    }

    uirender::present_layered(g_app.hwndSettings, g_app.settingsBmp,
                              g_app.settingsX, g_app.settingsTargetY + slide,
                              g_app.settingsInfo.widthPx, g_app.settingsInfo.heightPx, alpha);
}

static void repaint_settings_window() {
    if (!g_app.hwndSettings || (!g_app.settingsShown && !g_app.settingsWanted)) return;
    if (g_app.settingsBmp) { DeleteObject(g_app.settingsBmp); g_app.settingsBmp = nullptr; }
    float scale = get_dpi_scale(g_app.hwndIcon);
    g_app.settingsBmp = settingsui::render_settings_window(
        scale, g_app.cfg, appcfg::is_autostart_enabled(), g_app.settingsHoverIdx, g_app.settingsInfo);
    render_settings_frame();
}

static void open_settings_window() {
    close_flyout_animated();
    g_app.settingsHoverIdx = -1;
    g_app.settingsWanted = true;

    float scale = get_dpi_scale(g_app.hwndIcon);
    if (g_app.settingsBmp) { DeleteObject(g_app.settingsBmp); g_app.settingsBmp = nullptr; }
    g_app.settingsBmp = settingsui::render_settings_window(
        scale, g_app.cfg, appcfg::is_autostart_enabled(), -1, g_app.settingsInfo);

    if (!g_app.settingsShown) {
        int scrW = GetSystemMetrics(SM_CXSCREEN);
        int scrH = GetSystemMetrics(SM_CYSCREEN);
        g_app.settingsX = (scrW - g_app.settingsInfo.widthPx) / 2;
        g_app.settingsTargetY = (scrH - g_app.settingsInfo.heightPx) / 2;
        g_app.settingsProgress = 0.0f;
    }
    SetWindowPos(g_app.hwndSettings, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    start_settings_anim();
}

static void close_settings_window() {
    if (!g_app.settingsWanted && !g_app.settingsShown) return;
    g_app.settingsWanted = false;
    g_app.settingsHoverIdx = -1;
    start_settings_anim();
}

// ======================= BULLETPROOF TASKBAR DOCK + GEOMETRIC HOVER =======================
static void poll_dock_and_hover() {
    RECT tbRect{}, trayRect{};
    bool visible = false;
    if (!get_taskbar_geometry(tbRect, trayRect, visible)) return;

    if (!visible) {
        if (g_app.iconVisible) {
            ShowWindow(g_app.hwndIcon, SW_HIDE);
            g_app.iconVisible = false;
            g_app.iconHovered = false;
        }
        // Keep flyout open ONLY if mouse is actively inside the flyout!
        if (g_app.flyoutWanted) {
            POINT pt{};
            GetCursorPos(&pt);
            RECT fR{ g_app.flyoutX, g_app.flyoutTargetY, g_app.flyoutX + g_app.flyoutInfo.widthPx, g_app.flyoutTargetY + g_app.flyoutInfo.heightPx };
            if (!PtInRect(&fR, pt)) {
                g_app.flyoutHovered = false;
                close_flyout_animated();
            }
        }
        return;
    }

    float scale = get_dpi_scale(g_app.hwndIcon);
    g_app.iconW = (int)std::round(34.0f * scale);
    g_app.iconH = (int)std::round(36.0f * scale);

    int targetRight = trayRect.left - g_app.cfg.offsetFromTrayPx;
    int targetLeft = std::max((int)tbRect.left + 4, targetRight - g_app.iconW);
    int targetTop = tbRect.top + ((tbRect.bottom - tbRect.top) - g_app.iconH) / 2;

    bool moved = (targetLeft != g_app.iconX || targetTop != g_app.iconY || !g_app.iconVisible);
    g_app.iconX = targetLeft;
    g_app.iconY = targetTop;

    if (!g_app.iconVisible) {
        g_app.iconVisible = true;
        repaint_icon();
        ShowWindow(g_app.hwndIcon, SW_SHOWNOACTIVATE);
    } else if (moved) {
        repaint_icon();
    }

    // ALWAYS keep icon strictly above Shell_TrayWnd so taskbar NEVER steals hover!
    ensure_above_taskbar(g_app.hwndIcon);

    if (g_app.dragging || g_app.settingsWanted) return;

    // BULLETPROOF geometric cursor polling (never misses hover, never gets stuck!)
    POINT pt{};
    if (!GetCursorPos(&pt)) return;

    // Generous hit-box for the taskbar icon (covers full taskbar height vertically!)
    RECT iconHit{
        g_app.iconX - 2,
        tbRect.top,
        g_app.iconX + g_app.iconW + 2,
        tbRect.bottom
    };
    bool inIcon = PtInRect(&iconHit, pt) != FALSE;

    // Flyout rect + invisible vertical hover bridge down to the icon so moving straight up NEVER closes!
    bool inFlyout = false;
    if (g_app.flyoutShown || g_app.flyoutWanted) {
        RECT flyHit{
            g_app.flyoutX + 4,
            g_app.flyoutTargetY + 4,
            g_app.flyoutX + g_app.flyoutInfo.widthPx - 4,
            tbRect.bottom
        };
        inFlyout = PtInRect(&flyHit, pt) != FALSE;
    }

    bool prevIconHov = g_app.iconHovered;
    g_app.iconHovered = inIcon;
    g_app.flyoutHovered = inFlyout;

    if (prevIconHov != g_app.iconHovered) {
        repaint_icon();
    }

    if (inIcon) {
        g_app.lastInsideTick = GetTickCount();
        if (!g_app.flyoutWanted) {
            open_flyout();
        }
    } else if (inFlyout) {
        g_app.lastInsideTick = GetTickCount();
    } else if (g_app.flyoutWanted) {
        // Close smoothly after a short 190ms grace period
        if (GetTickCount() - g_app.lastInsideTick > 190) {
            close_flyout_animated();
        }
    }
}

static void detect_limit_resets(const std::vector<quota::AgentQuota>& fresh) {
    if (!g_app.hasBaseline) {
        for (const auto& a : fresh)
            for (const auto& b : a.bars)
                g_app.lastRemainingMap[a.name + L"|" + b.label] = b.remainingPct;
        g_app.hasBaseline = !fresh.empty();
        return;
    }

    for (const auto& a : fresh) {
        for (const auto& b : a.bars) {
            std::wstring key = a.name + L"|" + b.label;
            auto it = g_app.lastRemainingMap.find(key);
            if (it != g_app.lastRemainingMap.end()) {
                double prev = it->second;
                if (prev <= 10.0 && b.remainingPct >= 60.0) {
                    bool ru = g_app.cfg.russian;
                    std::wstring title = a.name + (ru ? L" · лимит сброшен!" : L" · quota reset!");
                    std::wstring body = ru
                        ? (L"Окно «" + b.label + L"» обновлено · " + std::to_wstring((int)std::round(b.remainingPct)) + L"%")
                        : (b.label + L" window refreshed · " + std::to_wstring((int)std::round(b.remainingPct)) + L"%");
                    show_reset_toast(a.id, title, body);
                    start_icon_blink();
                }
            }
            g_app.lastRemainingMap[key] = b.remainingPct;
        }
    }
}

static void trigger_refresh_async() {
    if (g_app.refreshing.exchange(true)) return;
    bool includeAgy = g_app.cfg.showAntigravity;
    bool ru = g_app.cfg.russian;

    std::thread([includeAgy, ru]() {
        quota::AgentQuota codex, claude, agy;
        std::thread t1([&]() { codex = quota::fetch_codex(ru); });
        std::thread t2([&]() { claude = quota::fetch_claude(ru); });
        std::thread t3([&]() { if (includeAgy) agy = quota::fetch_antigravity(ru); });

        t1.join();
        t2.join();
        t3.join();

        std::vector<quota::AgentQuota> results;
        results.push_back(std::move(codex));
        results.push_back(std::move(claude));
        if (includeAgy) results.push_back(std::move(agy));

        {
            std::lock_guard<std::mutex> lk(g_app.dataMutex);
            g_app.agents = std::move(results);
        }

        g_app.refreshing.store(false);
        if (!g_app.shuttingDown.load() && g_app.hwndIcon) {
            PostMessageW(g_app.hwndIcon, WM_QUOTA_UPDATED, 0, 0);
        }
    }).detach();
}

static void show_context_menu(HWND hwnd) {
    close_flyout_animated();
    bool ru = g_app.cfg.russian;

    HMENU hMenu = CreatePopupMenu();
    AppendMenuW(hMenu, MF_STRING, IDM_SETTINGS,   ru ? L"Настройки…" : L"Settings…");
    AppendMenuW(hMenu, MF_STRING, IDM_REFRESH,    ru ? L"Обновить сейчас" : L"Refresh now");
    AppendMenuW(hMenu, MF_STRING, IDM_TEST_RESET, ru ? L"Тест уведомления о сбросе" : L"Test reset alert");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, IDM_EXIT,       ru ? L"Выход" : L"Exit");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    UINT cmd = TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(hMenu);

    switch (cmd) {
        case IDM_SETTINGS:
            open_settings_window();
            break;
        case IDM_REFRESH:
            trigger_refresh_async();
            break;
        case IDM_TEST_RESET:
            show_reset_toast(quota::ProviderId::Codex,
                             ru ? L"Codex · лимит сброшен!" : L"Codex · quota reset!",
                             ru ? L"Окно «5 часов» обновлено · 100%" : L"5 hours window refreshed · 100%");
            start_icon_blink();
            break;
        case IDM_EXIT:
            g_app.shuttingDown.store(true);
            PostQuitMessage(0);
            break;
    }
}

static LRESULT CALLBACK IconWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_TIMER:
            if (wp == TIMER_DOCK) {
                poll_dock_and_hover();
            } else if (wp == TIMER_REFRESH) {
                trigger_refresh_async();
            } else if (wp == TIMER_BLINK) {
                DWORD elapsed = GetTickCount() - g_app.blinkStartTick;
                if (elapsed > 14000) {
                    stop_icon_blink();
                } else {
                    double phase = (elapsed % 1050) / 1050.0 * 2.0 * 3.1415926535;
                    g_app.blinkIntensity = (float)(0.5 - 0.5 * std::cos(phase));
                    repaint_icon();
                }
            } else if (wp == TIMER_TOAST) {
                if (!g_app.toastActive || !g_app.toastBmp) { dismiss_toast(); return 0; }
                DWORD elapsed = GetTickCount() - g_app.toastStartTick;
                float scale = get_dpi_scale(hwnd);
                float p = 1.0f;
                if (elapsed < 220) p = elapsed / 220.0f;
                else if (elapsed > 4600 && elapsed < 4950) p = 1.0f - (elapsed - 4600) / 350.0f;
                else if (elapsed >= 4950) { dismiss_toast(); return 0; }

                float eased = 1.0f - std::pow(1.0f - p, 4.0f);
                int slide = (int)std::round((1.0f - eased) * 14.0f * scale);
                BYTE alpha = (BYTE)std::clamp((int)std::round(eased * 255.0f), 0, 255);
                uirender::present_layered(g_app.hwndToast, g_app.toastBmp,
                                          g_app.toastX, g_app.toastTargetY + slide,
                                          g_app.toastW, g_app.toastH, alpha);
                SetWindowPos(g_app.hwndToast, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            } else if (wp == TIMER_SET_ANIM) {
                DWORD now = GetTickCount();
                float dt = std::min(0.05f, (now - g_app.lastSetAnimTick) / 1000.0f);
                g_app.lastSetAnimTick = now;
                if (g_app.settingsWanted) {
                    g_app.settingsProgress = std::min(1.0f, g_app.settingsProgress + dt / 0.16f);
                    render_settings_frame();
                    if (g_app.settingsProgress >= 1.0f) stop_settings_anim();
                } else {
                    g_app.settingsProgress = std::max(0.0f, g_app.settingsProgress - dt / 0.12f);
                    if (g_app.settingsProgress <= 0.0f) {
                        stop_settings_anim();
                        if (g_app.settingsShown) {
                            ShowWindow(g_app.hwndSettings, SW_HIDE);
                            g_app.settingsShown = false;
                        }
                        if (g_app.settingsBmp) { DeleteObject(g_app.settingsBmp); g_app.settingsBmp = nullptr; }
                        trim_memory();
                    } else {
                        render_settings_frame();
                    }
                }
            } else if (wp == TIMER_ANIM) {
                DWORD now = GetTickCount();
                float dt = std::min(0.04f, (now - g_app.lastAnimTick) / 1000.0f);
                g_app.lastAnimTick = now;

                float openDur  = (g_app.cfg.animStyle == 1) ? 0.24f : (g_app.cfg.animStyle == 2 ? 0.14f : 0.18f);
                float closeDur = 0.13f;

                if (g_app.flyoutWanted) {
                    g_app.flyoutProgress = std::min(1.0f, g_app.flyoutProgress + dt / openDur);
                    render_flyout_frame();
                    if (g_app.flyoutProgress >= 1.0f) stop_flyout_anim_timer();
                } else {
                    g_app.flyoutProgress = std::max(0.0f, g_app.flyoutProgress - dt / closeDur);
                    if (g_app.flyoutProgress <= 0.0f) {
                        stop_flyout_anim_timer();
                        if (g_app.flyoutShown) {
                            ShowWindow(g_app.hwndFlyout, SW_HIDE);
                            g_app.flyoutShown = false;
                        }
                        if (g_app.flyoutBmp) {
                            DeleteObject(g_app.flyoutBmp);
                            g_app.flyoutBmp = nullptr;
                        }
                        trim_memory();
                    } else {
                        render_flyout_frame();
                    }
                }
            }
            return 0;

        case WM_QUOTA_UPDATED: {
            std::vector<quota::AgentQuota> snap;
            {
                std::lock_guard<std::mutex> lk(g_app.dataMutex);
                snap = g_app.agents;
            }
            detect_limit_resets(snap);
            repaint_icon();
            if (g_app.flyoutShown || g_app.flyoutWanted) {
                rebuild_flyout_bitmap();
                render_flyout_frame();
            } else {
                trim_memory();
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            POINT pt{};
            GetCursorPos(&pt);
            g_app.pointerDown = true;
            g_app.dragging = false;
            g_app.dragStartMouseX = pt.x;
            g_app.dragStartOffset = g_app.cfg.offsetFromTrayPx;
            SetCapture(hwnd);
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (g_app.pointerDown) {
                POINT pt{};
                GetCursorPos(&pt);
                int delta = g_app.dragStartMouseX - pt.x;
                if (!g_app.dragging && std::abs(delta) > 4) {
                    g_app.dragging = true;
                    close_flyout_animated();
                }
                if (g_app.dragging) {
                    g_app.cfg.offsetFromTrayPx = std::clamp(g_app.dragStartOffset + delta, 4, 1400);
                    poll_dock_and_hover();
                }
            }
            return 0;
        }

        case WM_LBUTTONUP:
            if (g_app.pointerDown) {
                bool wasDrag = g_app.dragging;
                g_app.pointerDown = false;
                g_app.dragging = false;
                ReleaseCapture();
                if (wasDrag) {
                    appcfg::save(g_app.cfg);
                } else {
                    // Short click toggles flyout immediately!
                    if (g_app.flyoutWanted) close_flyout_animated();
                    else open_flyout();
                }
            }
            return 0;

        case WM_RBUTTONUP:
            show_context_menu(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK FlyoutWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_SETCURSOR: {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            for (const auto& z : g_app.flyoutInfo.clickZones) {
                if (PtInRect(&z.rect, pt)) {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return TRUE;
        }

        case WM_LBUTTONUP: {
            POINT pt{ (short)LOWORD(lp), (short)HIWORD(lp) };
            for (const auto& z : g_app.flyoutInfo.clickZones) {
                if (PtInRect(&z.rect, pt)) {
                    if (z.actionType == 1) {
                        trigger_refresh_async();
                        rebuild_flyout_bitmap();
                        render_flyout_frame();
                    } else if (z.actionType == 2 && !z.command.empty()) {
                        std::wstring args = L"-NoExit -Command \"" + z.command + L"\"";
                        ShellExecuteW(nullptr, L"open", L"powershell.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
                    }
                    break;
                }
            }
            return 0;
        }

        case WM_RBUTTONUP:
            show_context_menu(g_app.hwndIcon);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK ToastWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_LBUTTONUP || msg == WM_RBUTTONUP) {
        dismiss_toast();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK SettingsWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_SETCURSOR: {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            for (const auto& z : g_app.settingsInfo.zones) {
                if (PtInRect(&z.rect, pt)) {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return TRUE;
        }

        case WM_LBUTTONDOWN: {
            POINT pt{ (short)LOWORD(lp), (short)HIWORD(lp) };
            if (PtInRect(&g_app.settingsInfo.dragBarRect, pt)) {
                g_app.settingsDragging = true;
                POINT scr{};
                GetCursorPos(&scr);
                g_app.settingsDragOffset.x = scr.x - g_app.settingsX;
                g_app.settingsDragOffset.y = scr.y - g_app.settingsTargetY;
                SetCapture(hwnd);
                return 0;
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (g_app.settingsDragging) {
                POINT scr{};
                GetCursorPos(&scr);
                g_app.settingsX = scr.x - g_app.settingsDragOffset.x;
                g_app.settingsTargetY = scr.y - g_app.settingsDragOffset.y;
                render_settings_frame();
                return 0;
            }

            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);

            POINT pt{ (short)LOWORD(lp), (short)HIWORD(lp) };
            int newHover = -1;
            for (int i = 0; i < (int)g_app.settingsInfo.zones.size(); ++i) {
                if (PtInRect(&g_app.settingsInfo.zones[i].rect, pt)) {
                    newHover = i;
                    break;
                }
            }
            if (newHover != g_app.settingsHoverIdx) {
                g_app.settingsHoverIdx = newHover;
                repaint_settings_window();
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            if (g_app.settingsHoverIdx != -1) {
                g_app.settingsHoverIdx = -1;
                repaint_settings_window();
            }
            return 0;

        case WM_LBUTTONUP: {
            if (g_app.settingsDragging) {
                g_app.settingsDragging = false;
                ReleaseCapture();
                return 0;
            }
            POINT pt{ (short)LOWORD(lp), (short)HIWORD(lp) };
            for (const auto& z : g_app.settingsInfo.zones) {
                if (!PtInRect(&z.rect, pt)) continue;

                switch (z.actionType) {
                    case settingsui::ACT_CLOSE:
                        close_settings_window();
                        return 0;

                    case settingsui::ACT_ICON_STYLE:
                        if (z.param == 3) {
                            std::wstring chosen;
                            if (settingsui::pick_custom_icon_file(hwnd, g_app.cfg.russian, chosen)) {
                                g_app.cfg.customIconPath = chosen;
                                g_app.cfg.iconStyle = 3;
                                appcfg::save(g_app.cfg);
                                repaint_icon();
                                repaint_settings_window();
                            }
                        } else {
                            g_app.cfg.iconStyle = z.param;
                            appcfg::save(g_app.cfg);
                            repaint_icon();
                            repaint_settings_window();
                        }
                        return 0;

                    case settingsui::ACT_ACCENT:
                        g_app.cfg.accentIndex = z.param;
                        appcfg::save(g_app.cfg);
                        repaint_icon();
                        repaint_settings_window();
                        return 0;

                    case settingsui::ACT_ANIM:
                        g_app.cfg.animStyle = z.param;
                        appcfg::save(g_app.cfg);
                        repaint_settings_window();
                        return 0;

                    case settingsui::ACT_USED_MODE:
                        g_app.cfg.showUsedPercent = (z.param == 1);
                        appcfg::save(g_app.cfg);
                        repaint_settings_window();
                        return 0;

                    case settingsui::ACT_TOGGLE_NOTIFY:
                        g_app.cfg.notifyOnReset = !g_app.cfg.notifyOnReset;
                        appcfg::save(g_app.cfg);
                        repaint_settings_window();
                        return 0;

                    case settingsui::ACT_TOGGLE_BLINK:
                        g_app.cfg.blinkOnReset = !g_app.cfg.blinkOnReset;
                        appcfg::save(g_app.cfg);
                        repaint_settings_window();
                        return 0;

                    case settingsui::ACT_TOGGLE_AUTOSTART:
                        appcfg::set_autostart(!appcfg::is_autostart_enabled());
                        repaint_settings_window();
                        return 0;

                    case settingsui::ACT_TOGGLE_LANG:
                        g_app.cfg.russian = !g_app.cfg.russian;
                        appcfg::save(g_app.cfg);
                        repaint_settings_window();
                        trigger_refresh_async();
                        return 0;

                    case settingsui::ACT_TEST_RESET:
                        show_reset_toast(quota::ProviderId::Antigravity,
                                         g_app.cfg.russian ? L"Antigravity · лимит сброшен!" : L"Antigravity · quota reset!",
                                         g_app.cfg.russian ? L"Окно «5 часов» обновлено · 100%" : L"5 hours window refreshed · 100%");
                        start_icon_blink();
                        return 0;

                    case settingsui::ACT_RESET_POS:
                        g_app.cfg.offsetFromTrayPx = 12;
                        appcfg::save(g_app.cfg);
                        poll_dock_and_hover();
                        return 0;
                }
            }
            return 0;
        }

        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) { close_settings_window(); return 0; }
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    using SetDpiCtxFn = BOOL(WINAPI*)(HANDLE);
    if (auto fn = (SetDpiCtxFn)GetProcAddress(user32, "SetProcessDpiAwarenessContext")) {
        fn((HANDLE)-4);
    }

    HANDLE hMutex = CreateMutexW(nullptr, TRUE, L"Local\\AiQuotaBar_Native_v4");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (hMutex) CloseHandle(hMutex);
        return 0;
    }

    if (!uirender::g_d2d.init()) {
        if (hMutex) CloseHandle(hMutex);
        return 1;
    }

    appcfg::load(g_app.cfg);

    WNDCLASSEXW wcIcon{ sizeof(wcIcon) };
    wcIcon.lpfnWndProc = IconWndProc;
    wcIcon.hInstance = hInst;
    wcIcon.hCursor = LoadCursorW(nullptr, IDC_HAND);
    wcIcon.lpszClassName = L"AiQuotaBarIconWnd";
    RegisterClassExW(&wcIcon);

    WNDCLASSEXW wcFly{ sizeof(wcFly) };
    wcFly.lpfnWndProc = FlyoutWndProc;
    wcFly.hInstance = hInst;
    wcFly.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcFly.lpszClassName = L"AiQuotaBarFlyoutWnd";
    RegisterClassExW(&wcFly);

    WNDCLASSEXW wcToast{ sizeof(wcToast) };
    wcToast.lpfnWndProc = ToastWndProc;
    wcToast.hInstance = hInst;
    wcToast.hCursor = LoadCursorW(nullptr, IDC_HAND);
    wcToast.lpszClassName = L"AiQuotaBarToastWnd";
    RegisterClassExW(&wcToast);

    WNDCLASSEXW wcSet{ sizeof(wcSet) };
    wcSet.lpfnWndProc = SettingsWndProc;
    wcSet.hInstance = hInst;
    wcSet.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcSet.lpszClassName = L"AiQuotaBarSettingsWnd";
    RegisterClassExW(&wcSet);

    DWORD exOverlay = WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    DWORD exSettings = WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW;

    g_app.hwndIcon = CreateWindowExW(exOverlay, L"AiQuotaBarIconWnd", L"AiQuotaBar",
        WS_POPUP, 0, 0, 34, 36, nullptr, nullptr, hInst, nullptr);

    g_app.hwndFlyout = CreateWindowExW(exOverlay, L"AiQuotaBarFlyoutWnd", L"AiQuotaBarFlyout",
        WS_POPUP, 0, 0, 344, 320, nullptr, nullptr, hInst, nullptr);

    g_app.hwndToast = CreateWindowExW(exOverlay, L"AiQuotaBarToastWnd", L"AiQuotaBarToast",
        WS_POPUP, 0, 0, 314, 80, nullptr, nullptr, hInst, nullptr);

    g_app.hwndSettings = CreateWindowExW(exSettings, L"AiQuotaBarSettingsWnd", L"Настройки AiQuotaBar",
        WS_POPUP, 0, 0, 380, 506, nullptr, nullptr, hInst, nullptr);

    poll_dock_and_hover();
    SetTimer(g_app.hwndIcon, TIMER_DOCK, 40, nullptr);
    SetTimer(g_app.hwndIcon, TIMER_REFRESH, 60000, nullptr);

    trigger_refresh_async();
    trim_memory();

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_app.activeAnimCount > 0) timeEndPeriod(1);
    if (g_app.flyoutBmp) DeleteObject(g_app.flyoutBmp);
    if (g_app.settingsBmp) DeleteObject(g_app.settingsBmp);
    if (g_app.toastBmp) DeleteObject(g_app.toastBmp);
    DestroyWindow(g_app.hwndSettings);
    DestroyWindow(g_app.hwndToast);
    DestroyWindow(g_app.hwndFlyout);
    DestroyWindow(g_app.hwndIcon);
    uirender::g_d2d.shutdown();
    if (hMutex) {
        ReleaseMutex(hMutex);
        CloseHandle(hMutex);
    }
    return 0;
}
