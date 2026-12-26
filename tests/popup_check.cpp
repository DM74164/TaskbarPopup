#include "checks.h"
#include "../src/common.h"

#include <utility>

namespace {

const HWND kStart = reinterpret_cast<HWND>(0x3011);
const HWND kEdgeForeground = reinterpret_cast<HWND>(0x3012);
const HMONITOR kPrimary = reinterpret_cast<HMONITOR>(0x3021);
const HMONITOR kSecondary = reinterpret_cast<HMONITOR>(0x3022);
HMONITOR startMonitor = kPrimary;
HMONITOR fixtureForegroundMonitor = kSecondary;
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
bool failTimer = false;
bool blockFocus = false;
bool captureIncludesPanel = false, ordinaryIncludesPanel = false;
bool taskbarLight = false;
float fixtureScale = 1.0f;
HWND fixtureForeground = nullptr, queriedIme = nullptr, toggledIme = nullptr;
HWND fixtureFocus = nullptr, fixtureFullscreen = nullptr;
int showCommand = SW_HIDE;
std::optional<POINT> fixtureCursorPos;
bool popupClickFixture = false, watchingPopupClicks = false;
HWND popupClickTarget = nullptr, thumbnailOwner = nullptr;
RECT thumbnailBounds{};
bool fixtureNative = false;
bool statusFixture = false;
int imeReads = 0, volumeReads = 0, batteryReads = 0, mediaQueries = 0, postedFrames = 0;
float fixtureVolume = 0.5f;
app::MediaInfo fixtureMedia;
bool FixtureDesktopShot(const RECT& rect, std::vector<DWORD>& pixels, bool includeLayered);

HMONITOR WINAPI MonitorOfStart(HWND hwnd, DWORD) {
    if (hwnd == kEdgeForeground) return fixtureForegroundMonitor;
    return hwnd == kStart ? startMonitor : nullptr;
}
BOOL WINAPI FixtureMonitorInfo(HMONITOR monitor, LPMONITORINFO info) {
    if (monitor != kPrimary) return ::GetMonitorInfoW(monitor, info);
    info->rcMonitor = {0, 0, 1200, 800};
    info->rcWork = {0, 0, 1200, 750};
    return TRUE;
}
float FixtureMonitorScale(HMONITOR monitor) { return monitor == kPrimary ? fixtureScale : app::MonitorScale(monitor); }
HWND WINAPI ForegroundForPopup() { return fixtureForeground; }
HWND WINAPI FocusForPopup(HWND hwnd) { return std::exchange(fixtureFocus, hwnd); }
BOOL WINAPI VisibleForPopup(HWND hwnd) { return hwnd == kEdgeForeground || ::IsWindowVisible(hwnd); }
BOOL WINAPI ReadPopupCursor(LPPOINT point) {
    if (!fixtureCursorPos) return ::GetCursorPos(point);
    *point = *fixtureCursorPos;
    return TRUE;
}
HWND WINAPI PopupWindowAtPoint(POINT point) { return popupClickFixture ? popupClickTarget : ::WindowFromPoint(point); }
HWND WINAPI PopupWindowRoot(HWND hwnd, UINT flags) { return popupClickFixture ? hwnd : ::GetAncestor(hwnd, flags); }
int WINAPI TwoMonitors(int metric) { return metric == SM_CMONITORS ? 2 : GetSystemMetrics(metric); }
UINT_PTR WINAPI FakeTimer(HWND, UINT_PTR id, UINT interval, TIMERPROC) {
    lastTimerMs = interval;
    return failTimer ? 0 : id;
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
BOOL WINAPI FixtureShowWindow(HWND, int command) {
    showCommand = command;
    return TRUE;
}
BOOL WINAPI FixturePostMessage(HWND, UINT message, WPARAM, LPARAM) {
    if (message == WM_APP + 20) ++postedFrames;
    return TRUE;
}
bool FixtureTheme(int theme, bool taskbar) {
    return theme == app::kThemeLight || (theme == app::kThemeSystem && taskbar && taskbarLight);
}

int WINAPI FixtureLocaleInfo(LPCWSTR, LCTYPE field, LPWSTR text, int size) {
    if (field != LOCALE_SSHORTTIME) return 0;
    lstrcpynW(text, L"h:mm tt", size);
    return lstrlenW(text) + 1;
}

int WINAPI FixtureTimeFormat(LPCWSTR, DWORD flags, const SYSTEMTIME*, LPCWSTR pattern, LPWSTR text, int size) {
    if (pattern && wcscmp(pattern, L"h:mm tt") == 0) lstrcpynW(text, L"1:02 PM", size);
    else lstrcpynW(text, flags & TIME_NOSECONDS ? L"13:02" : L"13:02:03", size);
    return lstrlenW(text) + 1;
}

int WINAPI FixtureDateFormat(LPCWSTR, DWORD flags, const SYSTEMTIME*, LPCWSTR, LPWSTR text, int size, LPCWSTR) {
    lstrcpynW(text, flags == DATE_MONTHDAY ? L"7 December" : L"07/12/2026", size);
    return lstrlenW(text) + 1;
}

}  // namespace

namespace app {
bool TaskbarHidden() { return hiddenMonitor != nullptr; }
bool TaskbarHiddenOn(HMONITOR monitor) { return monitor == hiddenMonitor; }
bool VisibleTaskbarOn(HMONITOR monitor) { return monitor == hiddenMonitor && taskbarVisible; }
void RecordPopupClickWatch(bool enabled) { watchingPopupClicks = enabled; }
bool PopupThumbAtPoint(HWND hwnd, POINT point) {
    if (popupClickFixture) return hwnd == thumbnailOwner && PtInRect(&thumbnailBounds, point);
    return Thumb_ContainsPoint(hwnd, point);
}
void ActivatePopupForCheck(HWND hwnd) { if (!blockFocus) fixtureForeground = hwnd; }
BOOL WINAPI RequestForeground(HWND hwnd) {
    ActivatePopupForCheck(hwnd);
    return !blockFocus;
}
bool FullscreenForPopup(HWND hwnd) { return hwnd && (hwnd == fixtureFullscreen || IsFullscreenApp(hwnd)); }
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
ImeInfo ReadPanelIme(HWND target) {
    ++imeReads;
    queriedIme = target;
    return {fixtureNative ? L"中" : L"英", L"测试", true};
}
bool ReadPanelVolume(float& level, bool& muted) {
    if (!statusFixture) return Volume_Get(level, muted);
    ++volumeReads;
    level = fixtureVolume;
    muted = false;
    return true;
}
BatteryInfo ReadPanelBattery() {
    if (!statusFixture) return Battery_Get();
    ++batteryReads;
    return {true, 78, false, false, 1800};
}
MediaInfo ReadPanelMedia() { return statusFixture ? fixtureMedia : Media_Get(); }
void QueryPanelMedia() {
    if (statusFixture) ++mediaQueries;
    else Media_Query();
}
bool TogglePanelIme(HWND target) {
    toggledIme = target;
    fixtureNative = !fixtureNative;
    return true;
}
void EndDragImage(bool dissolve) {
    if (dragImageOpen && dissolve) ++dissolves;
    dragImageOpen = false;
}
}  // namespace app

#define MonitorFromWindow MonitorOfStart
#define GetMonitorInfoW FixtureMonitorInfo
#define MonitorScale FixtureMonitorScale
#define GetForegroundWindow ForegroundForPopup
#define SetFocus FocusForPopup
#define IsWindowVisible VisibleForPopup
#define GetCursorPos ReadPopupCursor
#define WindowFromPoint PopupWindowAtPoint
#define GetAncestor PopupWindowRoot
#define Hook_WatchPopupClicks RecordPopupClickWatch
#define Thumb_ContainsPoint PopupThumbAtPoint
#define ForceForeground ActivatePopupForCheck
#define SetForegroundWindow RequestForeground
#define IsFullscreenApp FullscreenForPopup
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
#define GetAsyncKeyState FixtureKeyState
#define SetCursor FixtureCursor
#define ShowWindow FixtureShowWindow
#define PostMessageW FixturePostMessage
#define CaptureScreen FixtureDesktopShot
#define Ime_Get ReadPanelIme
#define Ime_Toggle TogglePanelIme
#define Volume_Get ReadPanelVolume
#define Battery_Get ReadPanelBattery
#define Media_Get ReadPanelMedia
#define Media_Query QueryPanelMedia
#define ThemeIsLight FixtureTheme
#define GetLocaleInfoEx FixtureLocaleInfo
#define GetTimeFormatEx FixtureTimeFormat
#define GetDateFormatEx FixtureDateFormat
#include "../src/popup.cpp"
#undef Media_Query
#undef Media_Get
#undef Battery_Get
#undef Volume_Get
#undef GetDateFormatEx
#undef GetTimeFormatEx
#undef ThemeIsLight
#undef GetLocaleInfoEx
#undef CaptureScreen
#undef Ime_Toggle
#undef Ime_Get
#undef PostMessageW
#undef ShowWindow
#undef SetCursor
#undef GetAsyncKeyState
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
#undef IsFullscreenApp
#undef ForceForeground
#undef SetForegroundWindow
#undef Thumb_ContainsPoint
#undef Hook_WatchPopupClicks
#undef GetAncestor
#undef WindowFromPoint
#undef GetCursorPos
#undef IsWindowVisible
#undef SetFocus
#undef GetForegroundWindow
#undef MonitorScale
#undef GetMonitorInfoW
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

void CheckPanelStatusPolling(Checks& checks) {
    using namespace app;
    statusFixture = true;
    InitPanelStates();
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        s_hwnd = s_panelHwnd[panel] = reinterpret_cast<HWND>(0x4530 + static_cast<INT_PTR>(panel));
        s_open = s_showIme = s_showBattery = s_showMedia = s_hasVolume = s_sliderOn[0] = true;
        s_layerValid = true;
        s_volume = fixtureVolume;
        s_ime = {L"英", L"测试", true};
        s_battery = {true, 78, false, false, 1800};
        s_L.clockW = 48;
        SYSTEMTIME now{};
        s_clockPainted = ClockText(now);
    }
    fixtureForeground = s_statusTimerWindow = s_hwnd;
    auto tick = [&] { PanelProc(s_hwnd, WM_TIMER, kTimerClock, 0); };
    tick();
    checks.Expect(imeReads == 1 && volumeReads == 1 && batteryReads == 1 && mediaQueries == 1,
                  "one status tick shares the same system reads across three visible bars");
    checks.Expect(postedFrames == 0 && s_layerValid && s_panels[1].v_s_layerValid && s_panels[2].v_s_layerValid,
                  "unchanged system values and clock text leave the content layers valid");
    PanelProc(s_hwnd, WM_APP_MEDIA, 0, 0);
    checks.Expect(s_layerValid && postedFrames == 0, "an unchanged media response cannot redraw a static bar");

    fixtureVolume = 0.62f;
    s_panels[1].v_s_drag = kVolumeTrack;
    tick();
    checks.Expect(postedFrames == 2 && s_volume == fixtureVolume && s_panels[2].v_s_volume == fixtureVolume &&
                      s_panels[1].v_s_layerValid && s_panels[1].v_s_volume == 0.5f,
                  "external volume changes refresh the other bars without interrupting a slider drag");
    s_panels[1].v_s_clockPainted = L"old time";
    tick();
    checks.Expect(postedFrames == 3 && !s_panels[1].v_s_layerValid,
                  "a visible clock whose text changed schedules its own redraw");

    s_open = false;
    StopStatusTimerIfIdle();
    checks.Expect(s_statusTimerWindow != nullptr, "the timer survives closing its host while other bars are open");
    s_panels[1].v_s_open = s_panels[2].v_s_open = false;
    StopStatusTimerIfIdle();
    checks.Expect(s_statusTimerWindow == nullptr, "the last closed bar releases the shared timer");
}

void CheckPanelHostSettings(Checks& checks) {
    using namespace app;
    InitPanelStates();
    s_hwnd = reinterpret_cast<HWND>(0x4501);
    s_open = true;
    s_look.theme = kThemeSystem;
    s_baseValid = s_layerValid = true;
    taskbarLight = true;
    PanelProc(s_hwnd, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"ImmersiveColorSet"));
    checks.Expect(s_look.light && !s_baseValid && !s_layerValid && s_framePosted,
                  "a live panel repaints after the Windows taskbar theme changes");
    s_look.theme = kThemeLight;
    taskbarLight = false;
    PanelProc(s_hwnd, WM_THEMECHANGED, 0, 0);
    checks.Expect(s_look.light, "a fixed panel theme survives a system theme change");

    SYSTEMTIME when{};
    s_look.clockDate = true;
    s_look.clockSeconds = false;
    s_edge = kEdgeBottom;
    checks.Expect(ClockText(when) == L"1:02 PM\n07/12/2026", "the bottom clock uses Windows time and date formats");
    s_look.clockSeconds = true;
    s_edge = kEdgeLeft;
    checks.Expect(ClockText(when) == L"13:02:03\n7 December", "side bars use a localized month and day and can show seconds");

    s_monitor = kPrimary;
    s_edge = kEdgeBottom;
    s_placed = kEdgeAll;
    s_align = kAlignCenter;
    g_settings.popupScale = 100;
    s_bounds = {0, 0, 1200, 800};
    s_lockedItemsW = 80;
    s_scale = s_monitorScale = 1.0f;
    FitTiles();
    UpdatePlacement();
    const int oldHeight = s_height;
    const UINT oldShot = s_shotSeq;
    s_panels[1].v_s_open = true;
    s_panels[1].v_s_edge = kEdgeLeft;
    s_panels[1].v_s_monitor = kPrimary;
    GlassShot background;
    background.area = {-300, -300, 1500, 1100};
    background.w = background.area.right - background.area.left;
    background.h = background.area.bottom - background.area.top;
    background.raw.assign(static_cast<size_t>(background.w) * background.h, 0xFF202024);
    s_glass.Adopt(std::move(background), 1.0f);

    s_framePosted = false;
    s_drag = kVolumeTrack;
    fixtureScale = 1.5f;
    taskbarVisible = true;
    PanelProc(s_hwnd, WM_DPICHANGED, MAKEWPARAM(144, 144), 0);
    ApplyPanelDpi();
    checks.Expect(s_framePosted && s_dpiPending && s_height == oldHeight, "DPI changes defer while a control is dragged");
    s_drag = kNone;
    ApplyPanelDpi();
    checks.Expect(!s_dpiPending && s_scale == 1.5f && s_height > oldHeight && s_lockedItemsW == 120 &&
                      s_pos.y + s_height == 750 && s_shotSeq == oldShot + 1,
                  "the open bar refits its scaled tiles and rejects a capture taken at the old DPI");
    checks.Expect(s_panels[1].v_s_dpiPending, "resizing the bottom bar also updates the side bar's available height");

    PanelProc(s_hwnd, WM_DPICHANGED, MAKEWPARAM(96, 96), 0);
    ApplyPanelDpi();
    checks.Expect(s_shotSeq == oldShot + 1 && s_scale == 1.5f, "transient DPI notifications cannot move the bar off its target monitor");
}

void CheckPanelIme(Checks& checks) {
    using namespace app;
    InitPanelStates();
    s_hwnd = reinterpret_cast<HWND>(0x4511);
    s_prevForeground = reinterpret_cast<HWND>(0x4512);
    s_open = s_showIme = true;
    RefreshIme();
    checks.Expect(queriedIme == s_prevForeground, "without an active window the indicator uses the previous foreground");

    fixtureForeground = s_hwnd;
    fixtureNative = true;
    s_panels[1].v_s_open = s_panels[1].v_s_showIme = true;
    PanelProc(s_hwnd, WM_IME_NOTIFY, IMN_SETCONVERSIONMODE, 0);
    checks.Expect(lastTimerMs == 45, "conversion notifications schedule a quick update");
    PanelProc(s_hwnd, WM_TIMER, kTimerIme, 0);
    checks.Expect(queriedIme == s_hwnd && s_ime.label == L"中" && s_panels[1].v_s_ime.label == L"中",
                  "all open bars follow the IME of the currently focused panel");
    s_anim = Anim::Showing;
    ClickExtra(kExtraIme);
    checks.Expect(toggledIme == s_hwnd && s_ime.label == L"英", "clicking changes the active window's conversion mode");
    fixtureForeground = nullptr;
}

void CheckEdgeFilter(Checks& checks) {
    using namespace app;
    InitPanelStates();
    g_settings = ThreeBarDefaults();
    g_settings.popupEdge = kEdgeAll;
    s_hwnd = s_panelHwnd[0] = reinterpret_cast<HWND>(0x4513);
    s_monitor = kPrimary;
    s_multiBar = true;
    s_placed = kEdgeAll;
    s_edge = kEdgeBottom;
    s_bounds = {0, 0, 1200, 800};
    s_look = LookFromSettings();
    Tile editor, calculator;
    editor.title = editor.search = L"中文编辑器";
    calculator.title = calculator.search = L"计算器";
    s_allItems = s_items = {editor, calculator};
    FitTiles();
    UpdatePlacement();

    auto showOnEdge = [&] {
        s_open = true;
        s_anim = Anim::Showing;
        s_refocused = s_hideAlone = false;
        s_shownAt = NowMs() - 5;
        fixtureFocus = nullptr;
        fixtureForeground = s_prevForeground = kEdgeForeground;
        ShowPanelWindow(false, true);
    };
    showOnEdge();
    checks.Expect(showCommand == SW_SHOW && fixtureForeground == s_hwnd && fixtureFocus == s_hwnd,
                  "a bar with a window list accepts keyboard input from edge reveal");
    PanelProc(s_hwnd, WM_ACTIVATE, WA_ACTIVE, reinterpret_cast<LPARAM>(kEdgeForeground));
    checks.Expect(s_hoverOpen, "giving focus alone keeps mouse-away dismissal armed");
    fixtureForeground = kEdgeForeground;
    PanelProc(s_hwnd, WM_ACTIVATE, WA_INACTIVE, reinterpret_cast<LPARAM>(kEdgeForeground));
    checks.Expect(s_open && s_refocused && s_hoverOpen && lastTimerMs == kRefocusDelayMs,
                  "a brief focus bounce right after edge reveal retries focus instead of dismissing in 5ms");
    PanelProc(s_hwnd, WM_TIMER, kTimerRefocus, 0);
    checks.Expect(s_open && fixtureForeground == s_hwnd && s_hoverOpen, "the retry recovers focus without pinning the bar");
    PanelProc(s_hwnd, WM_CHAR, L'中', 0);
    checks.Expect(s_filter == L"中" && s_items.size() == 1 && s_items.front().title == editor.title && !s_hoverOpen,
                  "committed search text filters immediately and keeps the bar open");

    showOnEdge();
    fixtureCursorPos = POINT{0, 799};
    s_hoverAwayAt = GetTickCount() - kHoverLeaveMs;
    WatchHoverLeave();
    checks.Expect(s_open && s_hoverAwayAt == 0, "resting on the triggering edge keeps the bar ready for typing");
    fixtureCursorPos = POINT{0, 300};
    s_hoverAwayAt = GetTickCount() - kHoverLeaveMs;
    WatchHoverLeave();
    checks.Expect(!s_open && s_hideAlone && fixtureForeground == kEdgeForeground,
                  "leaving an unused edge bar closes only that bar and returns focus");
    fixtureCursorPos.reset();

    showOnEdge();
    fixtureForeground = kEdgeForeground;
    PanelProc(s_hwnd, WM_TIMER, kTimerRefocus, 0);
    checks.Expect(s_open && fixtureForeground == kEdgeForeground, "an old retry cannot activate a newly opened bar");
    failTimer = true;
    PanelProc(s_hwnd, WM_ACTIVATE, WA_INACTIVE, reinterpret_cast<LPARAM>(kEdgeForeground));
    failTimer = false;
    checks.Expect(!s_open && s_hideAlone, "if a retry cannot be scheduled the edge bar still dismisses");

    showOnEdge();
    fixtureForeground = kEdgeForeground;
    PanelProc(s_hwnd, WM_ACTIVATE, WA_INACTIVE, reinterpret_cast<LPARAM>(kEdgeForeground));
    blockFocus = true;
    s_panels[1].v_s_open = true;
    PanelProc(s_hwnd, WM_TIMER, kTimerRefocus, 0);
    checks.Expect(!s_open && s_hideAlone && s_panels[1].v_s_open, "a failed retry closes only the edge bar");
    s_panels[1].v_s_open = false;
    blockFocus = false;

    s_edge = kEdgeLeft;
    showOnEdge();
    checks.Expect(showCommand == SW_SHOWNOACTIVATE && fixtureForeground == kEdgeForeground && !fixtureFocus,
                  "the tray-only side bar stays passive on edge reveal");
    PanelProc(s_hwnd, WM_ACTIVATE, WA_CLICKACTIVE, reinterpret_cast<LPARAM>(kEdgeForeground));
    checks.Expect(!s_hoverOpen && fixtureFocus == s_hwnd, "clicking an edge bar keeps it open and takes focus");

    s_edge = kEdgeBottom;
    fixtureFullscreen = kEdgeForeground;
    showOnEdge();
    checks.Expect(showCommand == SW_SHOWNOACTIVATE && fixtureForeground == kEdgeForeground && !fixtureFocus,
                  "edge reveal cannot take focus from a fullscreen app");
    checks.Expect(PanelProc(s_hwnd, WM_MOUSEACTIVATE, 0, MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN)) == MA_NOACTIVATE,
                  "a click on the secondary panel is delivered without deactivating the fullscreen window");
    s_refocused = true;  // 前台在已安排重试之后切到全屏应用
    PanelProc(s_hwnd, WM_TIMER, kTimerRefocus, 0);
    checks.Expect(!s_open && fixtureForeground == kEdgeForeground, "a delayed focus retry yields to the fullscreen window");
    fixtureFullscreen = nullptr;
}

void CheckPopupDismiss(Checks& checks) {
    using namespace app;
    popupClickFixture = true;
    g_settings = ThreeBarDefaults();
    InitPanelStates();
    const auto shown = GetTickCount64();
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        s_hwnd = s_panelHwnd[panel] = reinterpret_cast<HWND>(0x4550 + static_cast<INT_PTR>(panel));
        s_open = true;
        s_anim = Anim::Showing;
        s_shownTick = shown;
    }
    UpdatePopupClickWatch();
    checks.Expect(watchingPopupClicks, "visible interactive bars enable the mouse observer");
    const DWORD clickTime = static_cast<DWORD>(shown);
    const POINT screen{-500, 100};
    auto allOpen = [&] { return s_open && s_panels[1].v_s_open && s_panels[2].v_s_open; };
    fixtureForeground = popupClickTarget = kEdgeForeground;
    Popup_OnMouseDown(screen, clickTime - 50);
    checks.Expect(allOpen(), "a queued click from before opening cannot close newly opened bars");

    PanelProc(s_hwnd, WM_ACTIVATE, WA_INACTIVE, reinterpret_cast<LPARAM>(s_panelHwnd[2]));
    checks.Expect(allOpen(), "foreground transfer within the open group preserves all three panels");
    popupClickTarget = s_panelHwnd[2];
    Popup_OnMouseDown(screen, clickTime);
    checks.Expect(allOpen(), "clicks on a companion bar do not dismiss the group");
    popupClickTarget = kEdgeForeground;
    thumbnailOwner = s_panelHwnd[1];
    thumbnailBounds = {-520, 90, -480, 110};
    Popup_OnMouseDown(screen, clickTime);
    checks.Expect(allOpen(), "window thumbnail clicks remain usable outside the panel");
    thumbnailOwner = nullptr;
    s_panels[1].v_s_menuOpen = true;
    Popup_OnMouseDown(screen, clickTime);
    checks.Expect(allOpen(), "the menu keeps its click handling while it is open");
    s_panels[1].v_s_menuOpen = false;
    s_trayMode = true;
    PanelProc(s_hwnd, WM_ACTIVATE, WA_INACTIVE, reinterpret_cast<LPARAM>(kEdgeForeground));
    checks.Expect(allOpen() && s_trayMode, "the tray menu may take foreground while the group remains open");
    PanelProc(s_hwnd, WM_ACTIVATE, WA_CLICKACTIVE, reinterpret_cast<LPARAM>(kEdgeForeground));
    checks.Expect(allOpen() && !s_trayMode && fixtureFocus == s_hwnd, "clicking back into the panel ends the tray menu handoff");

    Popup_OnMouseDown(screen, clickTime);
    checks.Expect(!s_open && !s_panels[1].v_s_open && !s_panels[2].v_s_open && !watchingPopupClicks,
                  "a click outside closes all bars even when the foreground stays in another app");

    s_open = true;
    s_anim = Anim::Showing;
    s_shownTick = GetTickCount64();
    Popup_OnMouseDown(screen, static_cast<DWORD>(s_shownTick) + 5);
    checks.Expect(!s_open, "a small positive tick skew in mouse hook timestamps still dismisses the panel");

    s_open = true;
    s_anim = Anim::Showing;
    s_look = LookFromSettings();
    s_bounds = {0, 0, 1200, 800};
    FitTiles();
    UpdatePlacement();
    const LPARAM padding = MAKELPARAM(static_cast<int>(s_L.panelX + 1), static_cast<int>(s_L.panelY + 1));
    PanelProc(s_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, padding);
    PanelProc(s_hwnd, WM_LBUTTONUP, 0, padding);
    checks.Expect(!s_open, "clicking unused panel padding dismisses it without an activation change");

    s_open = s_preview = true;
    UpdatePopupClickWatch();
    Popup_OnMouseDown(screen, clickTime);
    checks.Expect(s_open && !watchingPopupClicks, "the settings preview is independent of outside-click dismissal");
}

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

    s_width = 454;
    s_height = 758;
    s_L.panelX = 24;
    s_L.panelY = 24;
    s_L.panelW = 124;
    s_L.panelH = 710;
    const RECT shot = LiveWindow();
    const RECT expected{s_pos.x + 24, s_pos.y + 24, s_pos.x + 148, s_pos.y + 734};
    checks.Expect(EqualRect(&shot, &expected),
                  "live capture on a negative-origin monitor covers the glass and skips the side title canvas");

    Glass acrylic;
    acrylic.SetStyle(kGlassWin11);
    acrylic.SetLight(true);
    acrylic.SetTint(true, RGB(255, 255, 255));
    acrylic.SetScale(1.0f);
    GlassShot whiteBg;
    whiteBg.area = {0, 0, 80, 60};
    whiteBg.w = 80;
    whiteBg.h = 60;
    whiteBg.raw.assign(80 * 60, 0xFFFFFFFF);
    whiteBg.blur = whiteBg.raw;
    acrylic.Adopt(std::move(whiteBg), 1.0f);
    std::vector<DWORD> rendered(64 * 48, 0x12345678u);
    acrylic.Prepare(0, 48, RectF(0, 0, 0, 48), 8.0f);
    acrylic.Render(rendered.data(), {0, 0}, 0, 0);
    acrylic.SetScale(0);
    acrylic.Prepare(64, 48, RectF(8, 8, 48, 32), 8.0f);
    acrylic.Render(rendered.data(), {0, 0}, 0, 0);
    checks.Expect(std::all_of(rendered.begin(), rendered.end(), [](DWORD px) { return px == 0x12345678u; }),
                  "zero width or scale cannot produce a drawable texture");
    acrylic.SetScale(1);
    acrylic.Prepare(64, 48, RectF(8, 8, 48, 32), 8.0f);
    acrylic.Render(rendered.data(), {0, 0}, 0, 0);
    checks.Expect(rendered[24 * 64 + 32] >> 24 == 255, "a valid panel recovers after rejected dimensions");
    const bool validPremult = std::all_of(rendered.begin(), rendered.end(), [](DWORD px) {
        const DWORD a = px >> 24;
        return ((px >> 16) & 0xFF) <= a && ((px >> 8) & 0xFF) <= a && (px & 0xFF) <= a;
    });
    checks.Expect(validPremult, "Win11 acrylic grain preserves premultiplied RGB <= A invariant");
}

void CheckDiagnosticSummary(Checks& checks) {
    using namespace app;
    DiagnosticPopupState(false);
    DiagnosticNote(L"已经过期的事件");
    for (int i = 0; i < 64; ++i) DiagnosticNote(L"新事件");
    DiagnosticNote(L"碰边呼出");
    DiagnosticNote(L"点击迷你栏外侧，收起");
    s_metrics = {NowMs() - 2000, 24, 2000, 327680, 8, kEdgeLeft};
    const auto summary = DiagnosticSummary();
    checks.Expect(summary.find(L"TaskbarPopup v") != std::wstring::npos && summary.find(L"Windows 内部版本") != std::wstring::npos &&
                      summary.find(L"迷你栏收起时 CPU") != std::wstring::npos,
                  "the diagnostic summary includes version and CPU measurement context");
    checks.Expect(summary.find(L"碰边呼出") != std::wstring::npos && summary.find(L"点击迷你栏外侧，收起") != std::wstring::npos &&
                      summary.find(L"已经过期的事件") == std::wstring::npos,
                  "the summary retains the most recent interactions within a fixed limit");
    checks.Expect(summary.find(L"左栏最近一次打开，首帧 24.0 毫秒，后台截图 8 次") != std::wstring::npos &&
                      summary.find(L"4.0 次/秒，平均 40960 像素/次") != std::wstring::npos,
                  "opening and background capture measurements are reported with units");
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
