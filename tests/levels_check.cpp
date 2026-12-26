#include "checks.h"
#include "../src/common.h"

#include <highlevelmonitorconfigurationapi.h>
#include <physicalmonitorenumerationapi.h>

namespace {
HANDLE reading, resumeRead, notified;
int reads = 0, writes = 0, replies = 0;
DWORD lastWrite = 0;
WPARAM lastReply = 0;

BOOL WINAPI CountMonitors(HMONITOR, LPDWORD n) {
    *n = 1;
    return TRUE;
}
BOOL WINAPI OpenMonitor(HMONITOR, DWORD, LPPHYSICAL_MONITOR monitor) {
    monitor->hPhysicalMonitor = reinterpret_cast<HANDLE>(0x5001);
    return TRUE;
}
BOOL WINAPI CloseMonitors(DWORD, LPPHYSICAL_MONITOR) { return TRUE; }
BOOL WINAPI ReadMonitor(HANDLE, LPDWORD lo, LPDWORD cur, LPDWORD hi) {
    *lo = 0;
    if (++reads == 1) {
        *hi = 100;
        *cur = 17;
        SetEvent(reading);
        WaitForSingleObject(resumeRead, 5000);
    } else {
        *hi = MAXDWORD;
        *cur = 0x80000000u;
    }
    return TRUE;
}
BOOL WINAPI WriteMonitor(HANDLE, DWORD value) {
    ++writes;
    lastWrite = value;
    return TRUE;
}
BOOL WINAPI ValidTarget(HWND) { return TRUE; }
BOOL WINAPI RecordReply(HWND, UINT msg, WPARAM value, LPARAM) {
    if (msg == app::WM_APP_BRIGHTNESS) {
        lastReply = value;
        ++replies;
        SetEvent(notified);
    }
    return TRUE;
}
}  // namespace

#define GetNumberOfPhysicalMonitorsFromHMONITOR CountMonitors
#define GetPhysicalMonitorsFromHMONITOR OpenMonitor
#define DestroyPhysicalMonitors CloseMonitors
#define GetMonitorBrightness ReadMonitor
#define SetMonitorBrightness WriteMonitor
#define IsWindow ValidTarget
#define PostMessageW RecordReply
#include "../src/levels.cpp"
#undef PostMessageW
#undef IsWindow
#undef SetMonitorBrightness
#undef GetMonitorBrightness
#undef DestroyPhysicalMonitors
#undef GetPhysicalMonitorsFromHMONITOR
#undef GetNumberOfPhysicalMonitorsFromHMONITOR

void CheckBrightness(Checks& checks) {
    using namespace app;
    const HWND target = reinterpret_cast<HWND>(0x5011);
    const HMONITOR monitor = reinterpret_cast<HMONITOR>(0x5021);
    reading = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    resumeRead = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    notified = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    // 让旧读取在换屏前开始、换屏后才返回。新显示器复用旧句柄，但 DDC 范围不同。
    Brightness_Query(target, monitor);
    checks.Expect(WaitForSingleObject(reading, 3000) == WAIT_OBJECT_0, "the old monitor query is in flight");
    Brightness_Set(monitor, 23);
    Brightness_DisplayChanged();
    Brightness_Set(monitor, 50);
    Brightness_Query(target, monitor);
    SetEvent(resumeRead);
    checks.Expect(WaitForSingleObject(notified, 3000) == WAIT_OBJECT_0, "a new query survives the pending monitor reset");
    checks.Expect(!Brightness_Result(MAKEWPARAM(17, 0)), "an old notification already in the message queue is ignored");
    checks.Expect(Brightness_Result(lastReply) == 50, "the new monitor's DDC read uses the full range");
    checks.Expect(Brightness_Result(MAKEWPARAM(-1, HIWORD(lastReply))) == -1, "unsupported stays a signed result");
    Brightness_Stop();
    checks.Expect(writes == 1 && lastWrite == 0x80000000u, "writes use the new DDC range without 32-bit overflow");
    checks.Expect(replies == 1, "only the new monitor reading is delivered");
    CloseHandle(notified);
    CloseHandle(resumeRead);
    CloseHandle(reading);
}
