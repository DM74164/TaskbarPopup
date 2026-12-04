#include "checks.h"
#include "../src/common.h"

namespace {

const HWND kStart = reinterpret_cast<HWND>(0x3011);
const HMONITOR kPrimary = reinterpret_cast<HMONITOR>(0x3021);
const HMONITOR kSecondary = reinterpret_cast<HMONITOR>(0x3022);
HMONITOR startMonitor = kPrimary;
HMONITOR hiddenMonitor = kPrimary;
bool taskbarVisible = false;
std::vector<DWORD> taps;
std::vector<std::pair<HWND, bool>> trayClicks;
HWND capturedMouse = nullptr;
bool trayFixture = false;
bool ctrlPressed = false;
LONG eventTime = 0;
int dragImages = 0, dissolves = 0;
bool dragImageOpen = false;
UINT lastTimerMs = 0;
bool captureIncludesPanel = false, ordinaryIncludesPanel = false;
bool FixtureDesktopShot(const RECT& rect, std::vector<DWORD>& pixels, bool includeLayered);

HMONITOR WINAPI MonitorOfStart(HWND hwnd, DWORD) { return hwnd == kStart ? startMonitor : nullptr; }
HWND WINAPI NoForeground() { return nullptr; }
int WINAPI TwoMonitors(int metric) { return metric == SM_CMONITORS ? 2 : GetSystemMetrics(metric); }
UINT_PTR WINAPI FakeTimer(HWND, UINT_PTR id, UINT interval, TIMERPROC) {
    lastTimerMs = interval;
    return id;
}
BOOL WINAPI CancelTimer(HWND, UINT_PTR) { return TRUE; }
BOOL WINAPI FixtureClientToScreen(HWND hwnd, LPPOINT point);
HWND WINAPI FixtureSetCapture(HWND hwnd) {
    HWND old = capturedMouse;
    capturedMouse = hwnd;
    return old;
}
HWND WINAPI FixtureGetCapture() { return capturedMouse; }
BOOL WINAPI FixtureReleaseCapture() {
    capturedMouse = nullptr;
    return TRUE;
}
LONG WINAPI FixtureMessageTime() { return eventTime; }
SHORT WINAPI FixtureKeyState(int key) { return key == VK_CONTROL && ctrlPressed ? -32768 : 0; }
HCURSOR WINAPI FixtureCursor(HCURSOR cursor) { return cursor; }
BOOL WINAPI FixtureShowWindow(HWND, int) { return TRUE; }
BOOL WINAPI FixturePostMessage(HWND, UINT, WPARAM, LPARAM) { return TRUE; }

}  // namespace

namespace app {
bool TaskbarHidden() { return hiddenMonitor != nullptr; }
bool TaskbarHiddenOn(HMONITOR monitor) { return monitor == hiddenMonitor; }
bool VisibleTaskbarOn(HMONITOR monitor) { return monitor == hiddenMonitor && taskbarVisible; }
void KeepTaskbarHidden() {}
void RecordWinTap(DWORD vk) { taps.push_back(vk); }
void RecordTrayClick(const TrayApp& app, bool right, TrayMenuAnchor) { trayClicks.emplace_back(app.iconId.hWnd, right); }
void SkipTrayRefresh() {}
bool BeginDragImage(HWND, POINT, int, std::shared_ptr<Gdiplus::Bitmap>) {
    ++dragImages;
    dragImageOpen = true;
    return true;
}
void MoveDragImage(POINT) {}
void EndDragImage(bool dissolve) {
    if (dragImageOpen && dissolve) ++dissolves;
    dragImageOpen = false;
}
}  // namespace app

#define MonitorFromWindow MonitorOfStart
#define GetForegroundWindow NoForeground
#define GetSystemMetrics TwoMonitors
#define SetTimer FakeTimer
#define KillTimer CancelTimer
#define Fullscreen_TaskbarHidden TaskbarHidden
#define Fullscreen_TaskbarHiddenOn TaskbarHiddenOn
#define Taskbar_IsShownOn VisibleTaskbarOn
#define Fullscreen_QuietStartMenu KeepTaskbarHidden
#define SendWinTap RecordWinTap
#define Tray_Click RecordTrayClick
#define Tray_Refresh SkipTrayRefresh
#define TrayDrag_Begin BeginDragImage
#define TrayDrag_Move MoveDragImage
#define TrayDrag_End EndDragImage
#define ClientToScreen FixtureClientToScreen
#define SetCapture FixtureSetCapture
#define GetCapture FixtureGetCapture
#define ReleaseCapture FixtureReleaseCapture
#define GetMessageTime FixtureMessageTime
#define GetKeyState FixtureKeyState
#define SetCursor FixtureCursor
#define ShowWindow FixtureShowWindow
#define PostMessageW FixturePostMessage
#define CaptureScreen FixtureDesktopShot
#include "../src/popup.cpp"
#undef CaptureScreen
#undef PostMessageW
#undef ShowWindow
#undef SetCursor
#undef GetKeyState
#undef GetMessageTime
#undef ReleaseCapture
#undef GetCapture
#undef SetCapture
#undef ClientToScreen
#undef TrayDrag_End
#undef TrayDrag_Move
#undef TrayDrag_Begin
#undef Tray_Refresh
#undef Tray_Click
#undef SendWinTap
#undef Fullscreen_QuietStartMenu
#undef Taskbar_IsShownOn
#undef Fullscreen_TaskbarHiddenOn
#undef Fullscreen_TaskbarHidden
#undef KillTimer
#undef SetTimer
#undef GetSystemMetrics
#undef GetForegroundWindow
#undef MonitorFromWindow

namespace {

bool FixtureDesktopShot(const RECT& rect, std::vector<DWORD>& pixels, bool includeLayered) {
    const bool capturesSelf = includeLayered ? captureIncludesPanel : ordinaryIncludesPanel;
    const LONG width = rect.right - rect.left, height = rect.bottom - rect.top;
    pixels.resize(static_cast<size_t>(width) * height);
    for (LONG y = 0; y < height; ++y)
        for (LONG x = 0; x < width; ++x) {
            const size_t index = static_cast<size_t>(rect.top + y - app::s_pos.y) * app::s_canvasW + rect.left + x - app::s_pos.x;
            pixels[static_cast<size_t>(y) * width + x] = capturesSelf ? app::s_bits[index] : app::s_base[index];
        }
    return true;
}

}  // namespace

void CheckGlassLive(Checks& checks) {
    using namespace app;
    InitPanelStates();
    s_hwnd = reinterpret_cast<HWND>(0x4401);
    s_canvasW = s_width = 100;
    s_canvasH = s_height = 80;
    s_L.panelX = s_L.panelY = 0;
    s_L.panelW = 100;
    s_L.panelH = 80;
    s_lastAlpha = 255;
    s_base.assign(8000, 0xFFFFFFFF);
    s_baseValid = true;
    s_layer.assign(8000, 0);
    std::vector<DWORD> panel = s_base;
    for (int y = 14; y < 24; ++y) {
        for (int x = 14; x < 24; ++x) {
            panel[y * 100 + x] = 0xFF202020;
            s_layer[y * 100 + x] = 0xFF202020;
        }
    }
    s_bits = panel.data();
    checks.Expect(ChooseLiveCaptureMode(true) == LiveCaptureMode::WithLayered,
                  "a plain background the same color as most of the panel is recognized using the icon pixels");
    captureIncludesPanel = true;
    checks.Expect(ChooseLiveCaptureMode(true) == LiveCaptureMode::WithoutLayered,
                  "a visible panel in layered capture switches only that panel to ordinary desktop capture");
    s_liveMode = LiveCaptureMode::WithoutLayered;
    {
        InPanel peer(1);
        checks.Expect(s_liveMode == LiveCaptureMode::Unchecked, "each mini bar checks capture independently");
    }
    StopLive();
    ordinaryIncludesPanel = true;
    s_open = true;
    LiveTick();
    checks.Expect(s_liveMode == LiveCaptureMode::Unchecked && lastTimerMs == 1000,
                  "when both captures show the panel, the timer retries instead of feeding back or disabling all bars");
    ordinaryIncludesPanel = false;
    checks.Expect(ChooseLiveCaptureMode(false) == LiveCaptureMode::WithoutLayered, "the next check can recover without affinity");
    s_pos = {-1300, -150};
    const RECT area{s_pos.x - 9, s_pos.y - 11, s_pos.x + 111, s_pos.y + 89};
    std::vector<DWORD> frame(120 * 100, 0xFFFFFFFF);
    checks.Expect(!SamplePanelCapture(area, frame).ContainsPanelContent(),
                  "a matching glass color alone keeps the new background frame");
    for (int y = 0; y < 80; ++y)
        std::copy_n(panel.data() + y * 100, 100, frame.data() + (y + 11) * 120 + 9);
    checks.Expect(SamplePanelCapture(area, frame).ContainsPanelContent(),
                  "a later padded capture on a negative-origin screen can identify the mini bar's own controls");
    s_bits = nullptr;
}

void SetTrayFixture(std::vector<app::TrayApp> apps);

namespace {

BOOL WINAPI FixtureClientToScreen(HWND hwnd, LPPOINT point) {
    if (!trayFixture) return ::ClientToScreen(hwnd, point);
    point->x += app::s_pos.x;
    point->y += app::s_pos.y;
    return TRUE;
}

}  // namespace

void CheckStartMonitor(Checks& checks) {
    using namespace app;
    checks.Expect(StartCompanionMonitor(kStart) == kPrimary, "the companion follows the actual native Start window");
    startMonitor = kSecondary;
    checks.Expect(!StartCompanionMonitor(kStart), "no companion when Start is on a screen with an ordinary taskbar");
    hiddenMonitor = kSecondary;
    checks.Expect(StartCompanionMonitor(kStart) == kSecondary, "Start on a hidden secondary taskbar gets a companion on that screen");
    taskbarVisible = true;
    checks.Expect(!StartCompanionMonitor(kStart), "a visible secondary taskbar does not get a duplicate");

    InitPanelStates();
    s_hwnd = reinterpret_cast<HWND>(0x3031);
    s_panels[1].v_s_hwnd = reinterpret_cast<HWND>(0x3032);
    s_panels[1].v_s_monitor = kSecondary;
    s_panels[1].v_s_open = true;
    Popup_StartMenu(VK_RWIN);
    checks.Expect(taps == std::vector<DWORD>{VK_RWIN} && !s_panels[1].v_s_open && !s_followStart,
                  "short Win with only the secondary side bar open closes it and sends one native tap");

    taps.clear();
    Popup_StartMenu(VK_LWIN);
    checks.Expect(taps == std::vector<DWORD>{VK_LWIN} && s_followStart && !s_open,
                  "a short press waits for the actual Start monitor before opening a companion");
}

void CheckTrayDrag(Checks& checks) {
    using namespace app;
    trayFixture = true;
    g_settings = Settings{};
    TrayApp first;
    first.exe = L"C:\\Apps\\QQ.exe";
    first.iconId = {sizeof(NOTIFYICONIDENTIFIER), reinterpret_cast<HWND>(0x4101), 3, {}};
    first.ownerPid = 11;
    first.ownerStart = 301;
    TrayApp second = first;
    second.iconId.hWnd = reinterpret_cast<HWND>(0x4102);
    second.ownerPid = 22;
    second.ownerStart = 302;
    SetTrayFixture({first, second});

    InitPanelStates();
    auto openFixture = [](int panel, int edge, RECT bounds) {
        InPanel scope(panel);
        s_hwnd = reinterpret_cast<HWND>(0x4201 + static_cast<INT_PTR>(panel));
        s_panelHwnd[panel] = s_hwnd;
        s_open = true;
        s_anim = Anim::Showing;  // 事件路径不需要在测试进程里显示窗口或画动画
        s_edge = edge;
        s_align = kAlignCenter;
        s_bounds = bounds;
        g_settings.modules[ModuleSideOf(edge)].tray = true;
        s_look = LookFromSettings();
        s_trayStyle = s_look.trayStyle;
        s_tray = Tray_Hidden();
        s_trayPage = s_trayFirst = 0;
        FitTiles();
        UpdatePlacement();
    };
    openFixture(0, kEdgeBottom, {0, 0, 900, 600});
    openFixture(1, kEdgeLeft, {-700, 0, 0, 600});

    auto trayPosition = [](int index) {
        const RectF box = ModRect(kModTray, TrayCellRect(index));
        return POINT{static_cast<LONG>(box.X + box.Width / 2), static_cast<LONG>(box.Y + box.Height / 2)};
    };
    auto mouse = [](UINT msg, POINT point, LONG time) {
        eventTime = time;
        const WPARAM keys = msg == WM_LBUTTONDOWN || msg == WM_MOUSEMOVE ? MK_LBUTTON : 0;
        PanelProc(s_hwnd, msg, keys, MAKELPARAM(static_cast<WORD>(point.x), static_cast<WORD>(point.y)));
    };
    auto key = [](WPARAM vk, LPARAM flags = 0) { PanelProc(s_hwnd, WM_KEYDOWN, vk, flags); };
    const POINT outside{450, -100};

    mouse(WM_LBUTTONDOWN, trayPosition(0), 1000);
    checks.Expect(capturedMouse == s_hwnd, "tray press captures input for release outside the window");
    mouse(WM_MOUSEMOVE, outside, 1199);
    mouse(WM_LBUTTONUP, outside, 1600);
    checks.Expect(!dragImages && s_tray.size() == 2 && trayClicks.empty(), "a swipe after 199 ms does not start a drag");

    RECT peer = PeerRect(1);
    POINT overPeer{(peer.left + peer.right) / 2 - s_pos.x, (peer.top + peer.bottom) / 2 - s_pos.y};
    mouse(WM_LBUTTONDOWN, trayPosition(0), 2000);
    mouse(WM_MOUSEMOVE, outside, 2450);
    mouse(WM_LBUTTONUP, overPeer, 2500);
    checks.Expect(s_tray.size() == 2 && trayClicks.empty(), "dropping over another mini bar does not hide the icon");

    mouse(WM_LBUTTONDOWN, trayPosition(0), 2600);
    mouse(WM_MOUSEMOVE, outside, 3050);
    mouse(WM_LBUTTONUP, trayPosition(0), 3100);
    checks.Expect(s_tray.size() == 2 && trayClicks.empty(), "dragging back onto the same icon cancels without opening it");

    mouse(WM_LBUTTONDOWN, trayPosition(0), 3200);
    mouse(WM_MOUSEMOVE, outside, 3650);
    key(VK_ESCAPE);
    mouse(WM_LBUTTONUP, trayPosition(1), 3700);
    checks.Expect(!capturedMouse && s_tray.size() == 2 && trayClicks.empty(), "Escape cancels the drop and consumes release");

    mouse(WM_LBUTTONDOWN, trayPosition(0), 4000);
    mouse(WM_MOUSEMOVE, outside, 4450);
    capturedMouse = nullptr;
    PanelProc(s_hwnd, WM_CAPTURECHANGED, 0, 0);
    mouse(WM_LBUTTONUP, outside, 4500);
    checks.Expect(s_tray.size() == 2 && trayClicks.empty(), "losing capture cancels the drop");

    mouse(WM_LBUTTONDOWN, trayPosition(0), 5000);
    mouse(WM_MOUSEMOVE, outside, 5200);
    checks.Expect(dragImageOpen && !dissolves && Tray_Hidden().size() == 2,
                  "200 ms starts the drag image and cancelled drags never dissolve");
    mouse(WM_LBUTTONUP, outside, 5500);
    checks.Expect(dissolves == 1 && s_tray.size() == 1 && Tray_SameIcon(s_tray[0], second) &&
                      s_panels[1].v_s_tray.size() == 1 && Tray_SameIcon(s_panels[1].v_s_tray[0], second),
                  "releasing outside hides one instance on both bars");
    if (s_tray.size() != 1) return;
    mouse(WM_LBUTTONDOWN, trayPosition(0), 6000);
    mouse(WM_MOUSEMOVE, outside, 6450);
    mouse(WM_LBUTTONUP, outside, 6500);
    checks.Expect(s_tray.empty() && s_open, "the last visible icon can be hidden while keeping the bar open for undo");
    ctrlPressed = true;
    key('Z');
    key('Z', 1L << 30);
    checks.Expect(s_tray.size() == 1 && Tray_SameIcon(s_tray[0], second), "Ctrl+Z restores the latest hide once");
    key('Z');
    ctrlPressed = false;
    checks.Expect(s_tray.size() == 2 && s_panels[1].v_s_tray.size() == 2, "another Ctrl+Z restores the first icon");
    if (s_tray.size() != 2) return;

    mouse(WM_RBUTTONUP, trayPosition(1), 7000);
    mouse(WM_LBUTTONDOWN, trayPosition(0), 8000);
    mouse(WM_LBUTTONUP, trayPosition(0), 8050);
    checks.Expect(trayClicks == std::vector<std::pair<HWND, bool>>{{second.iconId.hWnd, true}, {first.iconId.hWnd, false}},
                  "right click and an ordinary left click still reach their original instances");

    std::vector<TrayApp> many{first, second};
    for (int i = 3; i <= 5; ++i) {
        TrayApp icon = first;
        icon.iconId.uID = static_cast<UINT>(i + 1);
        many.push_back(std::move(icon));
    }
    SetTrayFixture(many);
    openFixture(0, kEdgeBottom, {0, 0, 900, 600});
    s_trayPage = 1;
    mouse(WM_LBUTTONDOWN, trayPosition(4), 9000);
    mouse(WM_MOUSEMOVE, outside, 9450);
    mouse(WM_LBUTTONUP, outside, 9500);
    checks.Expect(s_tray.size() == 4 && s_trayPage == 0, "hiding the last icon on a page returns to the previous page");
    s_compact = true;
    openFixture(0, kEdgeBottom, {0, 0, 900, 600});
    checks.Expect(s_tray.size() == 4, "reopening the bar keeps the icon hidden");
    ctrlPressed = true;
    key('Z');
    ctrlPressed = false;
    checks.Expect(s_tray.size() == 5 && TrayOnPage(4) && Tray_SameIcon(s_tray[4], many.back()),
                  "undo after reopening in the compact bar reveals the restored icon on its original page");
    SetTrayFixture({});
}
