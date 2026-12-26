#include "checks.h"
#include "../src/common.h"

namespace {

const HWND kFirst = reinterpret_cast<HWND>(0x2011);
const HWND kSecond = reinterpret_cast<HWND>(0x2012);
const HWND kSide = reinterpret_cast<HWND>(0x2013);
const HMONITOR kPrimary = reinterpret_cast<HMONITOR>(0x2021);
const HMONITOR kSecondary = reinterpret_cast<HMONITOR>(0x2022);
constexpr RECT kPrimaryBounds{0, 0, 1920, 1080};
constexpr RECT kSecondaryBounds{-2560, -100, 0, 1340};
constexpr RECT kRestored{120, 120, 800, 600};
HWND fixtureForeground;

struct Window {
    HWND handle;
    HMONITOR monitor;
    RECT bounds;
    bool hasTitle;
    bool visible = true;
};
// 副屏在枚举顺序里靠前，给同屏交接制造竞争。
Window windows[] = {{kSide, kSecondary, kSecondaryBounds, true},
                    {kSecond, kPrimary, kPrimaryBounds, true},
                    {kFirst, kPrimary, kPrimaryBounds, false}};

Window* WindowData(HWND hwnd) {
    for (Window& window : windows)
        if (window.handle == hwnd) return &window;
    return nullptr;
}

BOOL WINAPI Enumerate(WNDENUMPROC each, LPARAM param) {
    for (const Window& window : windows)
        if (!each(window.handle, param)) return FALSE;
    return TRUE;
}

HWND WINAPI Foreground() { return fixtureForeground; }
HWND WINAPI NoExplorer(LPCWSTR, LPCWSTR) { return nullptr; }
HWND WINAPI NoSecondaryTaskbar(HWND, HWND, LPCWSTR, LPCWSTR) { return nullptr; }
BOOL WINAPI NoZoomOrMinimize(HWND) { return FALSE; }
BOOL WINAPI Visible(HWND hwnd) {
    auto* window = WindowData(hwnd);
    return window && window->visible;
}

BOOL WINAPI Bounds(HWND hwnd, LPRECT rect) {
    auto* window = WindowData(hwnd);
    if (!window) return FALSE;
    *rect = window->bounds;
    return TRUE;
}

HMONITOR WINAPI MonitorOf(HWND hwnd, DWORD) {
    auto* window = WindowData(hwnd);
    return window ? window->monitor : nullptr;
}

BOOL WINAPI MonitorInfo(HMONITOR monitor, LPMONITORINFO info) {
    if (monitor != kPrimary && monitor != kSecondary) return FALSE;
    info->rcMonitor = info->rcWork = monitor == kPrimary ? kPrimaryBounds : kSecondaryBounds;
    return TRUE;
}

bool Eligible(HWND hwnd, bool requireTitle) {
    auto* window = WindowData(hwnd);
    return window && window->visible && (!requireTitle || window->hasTitle);
}

}  // namespace

#define EnumWindows Enumerate
#define GetForegroundWindow Foreground
#define FindWindowW NoExplorer
#define FindWindowExW NoSecondaryTaskbar
#define IsZoomed NoZoomOrMinimize
#define IsIconic NoZoomOrMinimize
#define IsWindowVisible Visible
#define IsWindow Visible
#define GetWindowRect Bounds
#define MonitorFromWindow MonitorOf
#define GetMonitorInfoW MonitorInfo
#define IsTaskbarWindow Eligible
#include "../src/fullscreen.cpp"
#undef IsTaskbarWindow
#undef GetMonitorInfoW
#undef MonitorFromWindow
#undef GetWindowRect
#undef IsWindow
#undef IsWindowVisible
#undef IsIconic
#undef IsZoomed
#undef FindWindowW
#undef FindWindowExW
#undef GetForegroundWindow
#undef EnumWindows

void CheckFullscreen(Checks& checks) {
    using namespace app;
    for (UINT_PTR i = 1; i <= 32; ++i) RecordEverHidden(reinterpret_cast<HWND>(i));
    RecordEverHidden(kFirst);
    RecordEverHidden(kFirst);
    checks.Expect(WasEverHidden(kFirst) && !WasEverHidden(kSecond) && s_everHidden.size() == 33,
                  "restoration still tracks new handles after many Explorer restarts");
    Stretched item{};
    {
        RestoreWrite guard;
        s_stretched.push_back({kFirst, kPrimary, {}, kPrimaryBounds});
        checks.Expect(!ReadStretched(0, item) && WasEverHidden(kSecond),
                      "crash recovery never waits for a writer and favors showing the taskbar");
        s_everHidden.clear();
    }
    checks.Expect(ReadStretched(0, item) && item.hwnd == kFirst && !ReadStretched(1, item),
                  "only complete stretch records are returned outside a write");
    s_stretched.clear();
    StuckRectsSettings savedTaskbar{};
    savedTaskbar[0] = static_cast<BYTE>(savedTaskbar.size());
    savedTaskbar[8] = ABS_AUTOHIDE | ABS_ALWAYSONTOP;
    savedTaskbar[12] = ABE_BOTTOM;
    savedTaskbar[25] = 0x80;
    auto expected = savedTaskbar;
    expected[8] = ABS_ALWAYSONTOP;
    checks.Expect(ClearPersistedAutoHide(savedTaskbar) && savedTaskbar == expected,
                  "syncing the known Explorer record only clears the auto-hide bit");
    checks.Expect(!ClearPersistedAutoHide(savedTaskbar), "the persisted off state needs no write");
    auto unknown = expected;
    unknown[0] = 40;
    unknown[8] |= ABS_AUTOHIDE;
    checks.Expect(!ClearPersistedAutoHide(unknown) && (unknown[8] & ABS_AUTOHIDE),
                  "an unrecognized Explorer record is preserved");
    const std::wstring desktopUser = L"S-1-5-21-100-200-300-1001";
    const std::wstring otherUser = L"S-1-5-21-100-200-300-1002";
    checks.Expect(TaskbarSettingsPath(desktopUser, desktopUser) ==
                      desktopUser + L"\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StuckRects3",
                  "auto-hide sync targets the Explorer user's hive");
    checks.Expect(TaskbarSettingsPath(otherUser, desktopUser).empty() &&
                      TaskbarSettingsPath(desktopUser, L"").empty() && TaskbarSettingsPath(L"", desktopUser).empty(),
                  "auto-hide sync leaves settings alone when account verification fails");

    g_settings = Settings{};
    fixtureForeground = kFirst;
    EvaluateNow(true);
    checks.Expect(s_targetWindow == kFirst && s_targetMonitor == kPrimary, "first full-screen window owns the primary taskbar");
    fixtureForeground = kSecond;
    EvaluateNow(true);
    checks.Expect(s_targetWindow == kSecond, "the front full-screen window becomes the active target");
    WindowData(kSecond)->bounds = kRestored;
    EvaluateNow(true);
    checks.Expect(s_targetWindow == kFirst && s_targetMonitor == kPrimary,
                  "restoring the upper window selects the titleless full-screen window below it on the same monitor");

    fixtureForeground = kSide;
    WindowData(kSide)->bounds = {-2200, 100, -1200, 650};
    EvaluateNow(true);
    checks.Expect(s_targetWindow == kFirst && s_targetMonitor == kPrimary,
                  "an ordinary foreground window on the secondary monitor leaves the primary target intact");
    WindowData(kFirst)->visible = false;
    EvaluateNow(true);
    checks.Expect(!s_targetWindow && !s_targetMonitor, "restores the taskbar state after the final full-screen window exits");
}
