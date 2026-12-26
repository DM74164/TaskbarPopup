#include "checks.h"
#include "../src/common.h"

namespace {
int windowChecks = 0, timers = 0, cancelled = 0;
BOOL WINAPI CountVisible(HWND) {
    ++windowChecks;
    return FALSE;
}
UINT_PTR WINAPI CountTimer(HWND, UINT_PTR, UINT, TIMERPROC) { return ++timers; }
BOOL WINAPI CancelTimer(HWND, UINT_PTR) {
    ++cancelled;
    return TRUE;
}
}  // namespace

#define IsWindowVisible CountVisible
#define SetTimer CountTimer
#define KillTimer CancelTimer
#include "../src/float_windows.cpp"
#undef KillTimer
#undef SetTimer
#undef IsWindowVisible

void CheckFloatWindows(Checks& checks) {
    using namespace app;
    const HWND big = reinterpret_cast<HWND>(0x5123);
    for (int i = 0; i < 100; ++i) {
        BeforeClick(big);
        Watch(big);
        OnEvent(nullptr, EVENT_SYSTEM_FOREGROUND, big, OBJID_WINDOW, 0, 0, 0);
        OnEvent(nullptr, EVENT_SYSTEM_CAPTURESTART, big, OBJID_WINDOW, 0, 0, 0);
        OnEvent(nullptr, EVENT_SYSTEM_CAPTUREEND, big, OBJID_WINDOW, 0, 0, 0);
    }
    checks.Expect(!windowChecks && !timers && !s_big, "no window checks or timer rounds when nothing is pinned");
    s_floats.push_back(big);
    Watch(big);
    const UINT_PTR first = s_timer;
    Watch(big);
    OnCheck(nullptr, WM_TIMER, first, 0);
    checks.Expect(timers == 2 && s_timer == 2 && cancelled == 1, "a stale timer cannot cancel the current check");
    s_floats.clear();
    OnCheck(nullptr, WM_TIMER, s_timer, 0);
    checks.Expect(!s_timer && timers == 2, "unpinning the last window ends scheduled checks");
    s_raisedTimer = 77;
    OnRaisedCheck(nullptr, WM_TIMER, 76, 0);
    checks.Expect(s_raisedTimer == 77, "stale topmost checks leave the replacement timer alone");
}
