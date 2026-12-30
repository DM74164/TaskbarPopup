#include "checks.h"
#include "../src/common.h"

#include <utility>
#include <psapi.h>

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
bool windowFixture = false;
HWND movedWindow = nullptr;
HMONITOR movedTo = nullptr;
std::vector<HWND> savedOrder;
RECT snapped{};
WINDOWPLACEMENT fixtureRestored{};
bool maximized = false, minimized = false, canResize = true;
BOOL WINAPI FixtureZoomed(HWND hwnd) { return windowFixture ? maximized : ::IsZoomed(hwnd); }
BOOL WINAPI FixtureIconic(HWND hwnd) { return windowFixture ? minimized : ::IsIconic(hwnd); }
LONG_PTR WINAPI FixtureStyle(HWND, int kind) { return kind == GWL_STYLE && canResize ? WS_THICKFRAME : 0; }
BOOL WINAPI FixturePlacement(HWND, WINDOWPLACEMENT* wp) {
    wp->flags = WPF_RESTORETOMAXIMIZED;
    return TRUE;
}
BOOL WINAPI RestorePlacement(HWND, const WINDOWPLACEMENT* wp) {
    fixtureRestored = *wp;
    return TRUE;
}
BOOL WINAPI FixtureSnap(HWND, HWND, int x, int y, int w, int h, UINT flags) {
    snapped = {x, y, x + w, y + h};
    return (flags & SWP_ASYNCWINDOWPOS) != 0;
}
BOOL WINAPI FixtureIsWindow(HWND hwnd) {
    return windowFixture ? hwnd != nullptr : ::IsWindow(hwnd);
}
HMONITOR WINAPI FixtureMonitorFromPoint(POINT pt, DWORD flags) {
    if (windowFixture) return pt.x < 0 ? kSecondary : kPrimary;
    return ::MonitorFromPoint(pt, flags);
}
bool FixtureMoveWindow(HWND window, HMONITOR monitor) {
    movedWindow = window;
    movedTo = monitor;
    return true;
}
void FixtureWindowOrder(const std::vector<HWND>& order) { savedOrder = order; }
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
    if (windowFixture && monitor == kSecondary) {
        info->rcMonitor = {-1600, -100, 0, 900};
        info->rcWork = {-1560, -100, 0, 900};
        return TRUE;
    }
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
bool rejectCapture = false;
int volumeWrites = 0;
HWND WINAPI FixtureSetCapture(HWND hwnd) {
    HWND old = capturedMouse;
    if (!rejectCapture) capturedMouse = hwnd;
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
std::vector<InstalledApp> fixtureMatches;
std::wstring launchedApp;
std::vector<InstalledApp> FixtureAppMatches(const std::wstring& filter, size_t limit) {
    return windowFixture ? fixtureMatches : Apps_Match(filter, limit);
}
std::shared_ptr<Gdiplus::Bitmap> FixtureShellIcon(const std::wstring& name, int size) {
    return windowFixture ? nullptr : ShellItemIcon(name, size);
}
void RecordLaunch(const std::wstring& target) {
    if (windowFixture) launchedApp = target;
    else LaunchApp(target);
}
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
#define MonitorFromPoint FixtureMonitorFromPoint
#define IsWindow FixtureIsWindow
#define MoveWindowToMonitor FixtureMoveWindow
#define Windows_SetOrder FixtureWindowOrder
#define IsIconic FixtureIconic
#define IsZoomed FixtureZoomed
#define GetWindowLongPtrW FixtureStyle
#define GetWindowPlacement FixturePlacement
#define SetWindowPlacement RestorePlacement
#define SetWindowPos FixtureSnap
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
#define Volume_Set(value) ((void)(value), (void)++volumeWrites)
#define Volume_SetMute(value) ((void)(value), (void)++volumeWrites)
#define Battery_Get ReadPanelBattery
#define Media_Get ReadPanelMedia
#define Media_Query QueryPanelMedia
#define ThemeIsLight FixtureTheme
#define GetLocaleInfoEx FixtureLocaleInfo
#define GetTimeFormatEx FixtureTimeFormat
#define GetDateFormatEx FixtureDateFormat
#define Apps_Match FixtureAppMatches
#define ShellItemIcon FixtureShellIcon
#define LaunchApp RecordLaunch
#include "../src/popup.cpp"
#undef LaunchApp
#undef ShellItemIcon
#undef Apps_Match
#undef Media_Query
#undef Media_Get
#undef Battery_Get
#undef Volume_Get
#undef Volume_Set
#undef Volume_SetMute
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
#undef MonitorFromPoint
#undef IsWindow
#undef MoveWindowToMonitor
#undef Windows_SetOrder
#undef IsIconic
#undef IsZoomed
#undef GetWindowLongPtrW
#undef GetWindowPlacement
#undef SetWindowPlacement
#undef SetWindowPos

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

    s_sliders[0].capsule = true;
    s_sliders[0].pill = false;
    s_sliders[0].icon = RectF(0, 0, 20, 20);
    s_sliders[0].box = RectF(0, 0, 100, 20);
    s_sliders[0].a0 = 20;
    s_sliders[0].a1 = 100;
    const auto down = [&] { PanelProc(s_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(60, 10)); };
    const auto upOverMute = [&] { PanelProc(s_hwnd, WM_LBUTTONUP, 0, MAKELPARAM(10, 10)); };
    rejectCapture = true;
    down();
    upOverMute();
    checks.Expect(s_drag == kNone && !volumeWrites, "failed slider capture cannot change or mute the volume");
    rejectCapture = false;
    down();
    checks.Expect(s_drag == kVolumeTrack && capturedMouse == s_hwnd, "volume drag starts with capture");
    capturedMouse = nullptr;
    PanelProc(s_hwnd, WM_CAPTURECHANGED, 0, 0);
    upOverMute();
    checks.Expect(s_drag == kNone && !s_muted && volumeWrites == 1, "lost slider capture consumes the stray release");
    down();
    PanelProc(s_hwnd, WM_CANCELMODE, 0, 0);
    upOverMute();
    checks.Expect(s_drag == kNone && !capturedMouse && !s_muted && volumeWrites == 2,
                  "cancelling a drag releases capture and cannot toggle a different control");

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
    const auto premultiplied = [](DWORD px) {
        const DWORD a = px >> 24;
        return ((px >> 16) & 0xFF) <= a && ((px >> 8) & 0xFF) <= a && (px & 0xFF) <= a;
    };
    checks.Expect(std::all_of(rendered.begin(), rendered.end(), premultiplied),
                  "Win11 acrylic grain preserves premultiplied RGB <= A invariant");
    std::vector<DWORD> before = rendered;
    acrylic.SetSettingsSurface(true);
    acrylic.Render(rendered.data(), {}, 0);
    checks.Expect(rendered == before, "the settings surface leaves acrylic pixels unchanged");

    // 三档中性背景，前两档都低于旧版浅色衬底的亮度阈值。
    constexpr int w = 220, h = 100;
    GlassShot steps{{0, 0, w, h}, w, h, {}, {}};
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const DWORD gray = x < 75 ? 20u : x < 145 ? 100u : 220u;
            steps.raw.push_back(0xff000000u | gray * 0x010101u);
        }
    }
    steps.blur = steps.raw;
    Glass liquid;
    liquid.Adopt(std::move(steps), 1);
    liquid.SetLight(true);
    liquid.SetSettingsSurface(true);
    rendered.resize(w * h);
    const RectF surface(8, 8, w - 16, h - 16);
    liquid.Prepare(w, h, surface, 21);
    liquid.Render(rendered.data(), {}, 0);
    auto green = [&](int x, int y) { return static_cast<int>((rendered[y * w + x] >> 8) & 255); };
    checks.Expect(green(40, 50) >= 150 && green(110, 50) > green(40, 50) + 8 && green(180, 50) > 220,
                  "light settings lift dark backdrops without flattening shadow detail or dimming bright backgrounds");
    checks.Expect(green(110, 8) > green(110, 18) + 20 && green(110, 91) > green(110, 88) + 20,
                  "the liquid surface catches light on both sides of the rounded rim");
    liquid.SetSettingsSurface(false);
    liquid.SetTransparency(100);
    liquid.Render(rendered.data(), {}, 0);
    checks.Expect(green(40, 70) < 30, "the mini bar still honors full transparency on dark backgrounds");
    liquid.SetTransparency(kDefaultGlassTransparency);
    liquid.SetSettingsSurface(true);
    liquid.SetTint(true, RGB(220, 230, 248));
    liquid.Render(rendered.data(), {}, 0);
    before = rendered;
    liquid.SetSettingsSurface(false);
    liquid.Render(rendered.data(), {}, 0);
    checks.Expect(before == rendered, "custom tint bypasses the light settings backdrop adjustment");
    for (float scale : {0.75f, 1.5f, 2.0f}) {
        liquid.SetScale(scale);
        liquid.Prepare(w, h, surface, 21 * scale);
        liquid.Render(rendered.data(), {}, 4, -3);
        checks.Expect(rendered.front() == 0 && rendered.back() == 0 &&
                          std::all_of(rendered.begin(), rendered.end(), premultiplied),
                      "sliding liquid glass clips to the canvas and keeps premultiplied corners across DPI scales");
    }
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
    checks.Expect(summary.find(L"MiB") != summary.npos && summary.find(L"GDI") != summary.npos &&
                  summary.find(L"托盘刷新") != summary.npos, "performance counters include memory, GDI and tray activity");
    checks.Expect(summary.find(L"TaskbarPopup v") != std::wstring::npos && summary.find(L"Windows 内部版本") != std::wstring::npos &&
                      summary.find(L"迷你栏收起时 CPU") != std::wstring::npos,
                  "the diagnostic summary includes version and CPU measurement context");
    checks.Expect(summary.find(L"碰边呼出") != std::wstring::npos && summary.find(L"点击迷你栏外侧，收起") != std::wstring::npos &&
                      summary.find(L"已经过期的事件") == std::wstring::npos,
                  "the summary retains the most recent interactions within a fixed limit");
    checks.Expect(summary.find(L"左栏最近一次打开，首帧 24.0 毫秒，后台截图 8 次") != std::wstring::npos &&
                      summary.find(L"4.0 次/秒，平均 40960 像素/次") != std::wstring::npos,
                  "opening and background capture measurements are reported with units");
    SetUiEnglish(true);
    s_lastSearchMs = 2.5;
    const auto english = PerformanceText();
    checks.Expect(english.find(L"First frame 24.0 ms") != english.npos &&
                  english.find(L"CPU while hidden") != english.npos && english.find(L"Private") != english.npos &&
                  english.find(L"Last search processing  2.5 ms") != english.npos, "English performance measurements");
    SetUiEnglish(false);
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

    statusFixture = true;
    s_panels[1].v_s_drag = kVolumeTrack;
    SetTrayFixture({first});
    Popup_TrayChanged();
    checks.Expect(s_tray.size() == 2 && s_panels[1].v_s_tray.size() == 2,
                  "a background scan cannot move a slider being dragged on a peer panel");
    s_panels[1].v_s_drag = kNone;
    PollPanelStatus();
    checks.Expect(s_tray.size() == 1 && s_panels[1].v_s_tray.size() == 1, "deferred scan updates both panels");
    s_menuOpen = true;
    SetTrayFixture({first, second});
    Popup_TrayChanged();
    checks.Expect(s_tray.size() == 1, "a tray refresh waits for the menu to close");
    s_menuOpen = false;
    PollPanelStatus();
    checks.Expect(s_tray.size() == 2 && s_panels[1].v_s_tray.size() == 2,
                  "a scan received in a menu is applied without waiting for the next scan");
    statusFixture = false;
    if (s_tray.size() != 2) RefreshTrayPanels();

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
    s_compact = false;
    g_settings.trayColumns = 3;
    openFixture(0, kEdgeBottom, {0, 0, 900, 600});
    const POINT third = trayPosition(2);
    checks.Expect(TrayPages() == 1 && TrayAt(third.x, third.y) == 2 && TrayOnPage(4),
                  "three stacked columns put five icons on one page with correct hit targets");
    mouse(WM_LBUTTONDOWN, trayPosition(0), 10000);
    mouse(WM_MOUSEMOVE, third, 10300);
    mouse(WM_LBUTTONUP, third, 10400);
    checks.Expect(s_tray.size() == 5 && Tray_SameIcon(s_tray[2], first) && !dragImageOpen,
                  "drop on another icon reorders instead of hiding or opening");
    g_settings.trayStyle = kTrayRow;
    openFixture(0, kEdgeBottom, {0, 0, 900, 600});
    checks.Expect(TrayRowVisible() == 3 && TrayScrolls(), "row count also applies to large icons");
    const auto clicksBefore = trayClicks.size();
    const auto departed = trayPosition(0);
    mouse(WM_LBUTTONDOWN, departed, 10600);
    SetTrayFixture({many.back()});
    Popup_TrayChanged();
    mouse(WM_LBUTTONUP, departed, 10700);
    checks.Expect(trayClicks.size() == clicksBefore && s_open && s_tray.size() == 1,
                  "a tray replacement during a press activates neither the old nor the new icon");
    mouse(WM_LBUTTONDOWN, trayPosition(0), 11000);
    capturedMouse = nullptr;
    mouse(WM_LBUTTONUP, trayPosition(0), 11050);
    checks.Expect(trayClicks.size() == clicksBefore && s_open && s_iconPress.index < 0,
                  "release without capture cannot activate a tray icon before WM_CAPTURECHANGED arrives");
    SetTrayFixture({});
}

void CheckWindowManagement(Checks& checks) {
    using namespace app;
    trayFixture = windowFixture = true;
    InitPanelStates();
    g_settings = Settings{};
    g_settings.rankByUsage = false;
    s_hwnd = reinterpret_cast<HWND>(0x5200);
    s_panelHwnd[0] = s_hwnd;
    s_open = true;
    s_anim = Anim::Showing;
    s_bounds = {0, 0, 1200, 800};
    s_edge = kEdgeBottom;
    s_align = kAlignCenter;
    s_look = LookFromSettings();
    Tile first, second, third;
    first.hwnd = kStart;
    first.appKey = L"editor";
    first.title = first.search = L"记事本";
    second.hwnd = kEdgeForeground;
    second.appKey = L"chat";
    second.title = second.search = L"微信";
    third = first;
    third.hwnd = reinterpret_cast<HWND>(0x5203);
    third.title = third.search = L"文档";
    third.active = true;
    s_allItems = {first, second, third};
    s_items = GroupTiles(s_allItems);
    checks.Expect(s_items.size() == 2 && s_items.front().windows.size() == 2 && s_items.front().hwnd == third.hwnd,
                  "the active window represents its stack");
    checks.Expect(SnapWindow(kEdgeForeground, 0) && snapped.left == -1560 && snapped.top == -100 &&
                  snapped.right == -780 && snapped.bottom == 900, "a normal window snaps in screen coordinates");
    maximized = true;
    checks.Expect(SnapWindow(kEdgeForeground, 5) && fixtureRestored.rcNormalPosition.left == -820 &&
                  fixtureRestored.rcNormalPosition.bottom == 900 && fixtureRestored.rcNormalPosition.right == -40 &&
                  fixtureRestored.showCmd == SW_SHOWNOACTIVATE && fixtureRestored.flags == WPF_ASYNCWINDOWPLACEMENT,
                  "a maximized window restores once with workspace offsets for a left-side taskbar");
    maximized = false;
    minimized = true;
    checks.Expect(SnapWindow(kEdgeForeground, 2) && fixtureRestored.rcNormalPosition.left == -1600 &&
                  fixtureRestored.rcNormalPosition.bottom == 400, "a minimized window restores to the upper left quarter");
    minimized = canResize = false;
    checks.Expect(!SnapWindow(kEdgeForeground, 1), "fixed-size windows do not receive snap requests");
    canResize = true;
    auto hits = GroupTiles(s_allItems, L"jsb");
    checks.Expect(hits.size() == 1 && hits[0].hwnd == kStart, "initials filter individual windows before grouping");
    FitTiles();
    UpdatePlacement();
    auto tileAt = [](int index) {
        const auto r = TileRect(index);
        return MAKELPARAM(static_cast<WORD>(r.X + r.Width / 2), static_cast<WORD>(r.Y + r.Height / 2));
    };
    s_multiBar = true;
    s_placed = kEdgeBottomLeft;
    {
        const auto snapshot = s_allItems;
        InPanel other(1);
        s_open = s_multiBar = true;
        s_placed = kEdgeBottomLeft;
        s_edge = kEdgeLeft;
        s_anim = Anim::Showing;
        s_bounds = {0, 0, 1200, 800};
        s_look = LookFromSettings();
        s_hwnd = reinterpret_cast<HWND>(0x5266);
        s_panelHwnd[1] = s_hwnd;
        s_allItems = snapshot;
        s_items = GroupTiles(s_allItems);
        s_sel = 1;
        s_keyNav = true;
        FitTiles();
        UpdatePlacement();
        checks.Expect(WindowsShown(), "second panel has windows");
    }
    const auto start = tileAt(1), end = tileAt(2);
    g_settings.previewDelayMs = 850;
    s_hover = 1;
    s_anim = Anim::None;
    SyncThumb();
    checks.Expect(lastTimerMs == 850, "hovering the stack uses the configured thumbnail delay");
    HideThumb();
    s_anim = Anim::Showing;
    PanelProc(s_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, start);
    PanelProc(s_hwnd, WM_MOUSEMOVE, MK_LBUTTON, end);
    PanelProc(s_hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    PanelProc(s_hwnd, WM_LBUTTONUP, 0, end);
    checks.Expect(!capturedMouse && !dragImageOpen && savedOrder.empty() && s_open, "Esc cancels a window drag");
    PanelProc(s_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, start);
    PanelProc(s_hwnd, WM_MOUSEMOVE, MK_LBUTTON, end);
    PanelProc(s_hwnd, WM_LBUTTONUP, 0, end);
    checks.Expect(savedOrder == std::vector<HWND>{second.hwnd, first.hwnd, third.hwnd} &&
                  GroupTiles(s_allItems).front().hwnd == second.hwnd && s_items.back().windows.size() == 2,
                  "dragging a stack moves its windows together, including after clearing the filter");
    g_settings.groupWindows = false;
    {
        InPanel other(1);
        checks.Expect(s_items.front().hwnd == second.hwnd && s_allItems.front().hwnd == second.hwnd &&
                      s_sel == 2 && s_items[1].ContainsWindow(first.hwnd),
                      "another open panel reflects the order and keeps its selected stack");
        Tile pin, local;
        pin.launch = L"pin";
        local.hwnd = reinterpret_cast<HWND>(0x5204);
        s_allItems = {pin, second, local, first, third};
        s_filter = L"jsb";
        ApplyFilter();
    }
    s_items = GroupTiles(s_allItems);
    checks.Expect(s_items.size() == 3 && ReorderWindowTiles(2, 1) && s_allItems[1].hwnd == third.hwnd,
                  "unmerged windows can be reordered independently");
    {
        InPanel other(1);
        checks.Expect(s_filter == L"jsb" && s_items.size() == 1 && s_items.front().hwnd == first.hwnd,
                      "a filtered panel keeps its query and selection during a reorder");
        s_filter.clear();
        ApplyFilter();
        checks.Expect(s_items.size() == 5 && s_items[0].launch == L"pin" && s_items[1].hwnd == second.hwnd &&
                      s_items[2].hwnd == reinterpret_cast<HWND>(0x5204) && s_items[3].hwnd == third.hwnd &&
                      s_items[4].hwnd == first.hwnd, "only shared windows exchange slots when the filter clears");
        s_open = s_multiBar = false;
        s_panelHwnd[1] = nullptr;
    }
    s_multiBar = false;
    s_placed = kEdgeBottom;
    s_filter = L"wx";
    checks.Expect(!ReorderWindowTiles(0, 1), "a sorted search cannot rewrite window order");
    s_filter.clear();
    const std::vector<HWND> ring = {first.hwnd, second.hwnd, third.hwnd};
    checks.Expect(CycleWindow(ring, first.hwnd, -1) == third.hwnd && CycleWindow(ring, third.hwnd, 1) == first.hwnd &&
                  CycleWindow(ring, nullptr, 1) == first.hwnd && !CycleWindow({first.hwnd}, first.hwnd, 1),
                  "wheel traversal wraps in both directions and skips single windows");
    const RECT work{-1919, -120, 0, 959};
    const RECT left = SnapRect(work, 0), right = SnapRect(work, 1);
    const RECT tl = SnapRect(work, 2), tr = SnapRect(work, 3), bl = SnapRect(work, 4), br = SnapRect(work, 5);
    checks.Expect(left.left == work.left && left.right == right.left && right.right == work.right &&
                  left.bottom == work.bottom && tl.right == tr.left && tl.bottom == bl.top && tr.bottom == br.top &&
                  bl.right == br.left && br.right == work.right && br.bottom == work.bottom && tl.top == work.top,
                  "halves and quarters cover a negative-origin odd-size work area exactly");
    FitTiles();
    UpdatePlacement();
    const auto origin = tileAt(3);
    const LPARAM other = MAKELPARAM(static_cast<WORD>(-200 - s_pos.x), 0);
    PanelProc(s_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, origin);
    PanelProc(s_hwnd, WM_MOUSEMOVE, MK_LBUTTON, other);
    PanelProc(s_hwnd, WM_LBUTTONUP, 0, other);
    checks.Expect(movedWindow == kStart && movedTo == kSecondary && !s_open, "cross-display drops move only the selected window");
    s_open = true;
    g_settings.groupWindows = true;
    s_items = GroupTiles(s_allItems);
    checks.Expect(SwitchByWheel(2, 1) && fixtureForeground == first.hwnd && !s_open, "wheel activates the next live stack member");
    g_settings.groupWindows = false;
    s_open = true;
    s_anim = Anim::Showing;
    s_filter.clear();
    s_lockedItemsW = 0;
    s_first = 0;
    first.title = first.search = L"planning - editor";
    second.title = second.search = L"notes - editor";
    third.title = third.search = L"misc - editor";
    s_allItems = s_items = {first, second, third};
    FitTiles();
    UpdatePlacement();
    s_filter = L"editor";
    ApplyFilter();
    statusFixture = true;
    s_menuOpen = true;
    fixtureMatches = {{L"Editor", L"editor-a", L"editor", 1000}, {L"Editor", L"editor-b", L"editor", 990},
                      {L"Other", L"EDITOR-B", L"editor", 980}};
    Popup_RefreshCatalog(true);
    checks.Expect(s_items.size() == 3, "menu keeps existing search targets stable");
    s_menuOpen = false;
    PollPanelStatus();
    checks.Expect(s_items.size() == 5, "deferred results preserve distinct same-name apps and merge duplicate targets");
    statusFixture = false;
    s_allItems.front().appKey = L"id:editor.exe";
    fixtureMatches = {{L"Editor", L"shell:AppsFolder\\Editor.exe", L"editor", 1000},
                      {L"planning - editor", L"ms-settings:sound", L"editor", 980}};
    ApplyFilter();
    checks.Expect(s_items.size() == 4 && s_items.front().launch == L"ms-settings:sound",
                  "a window suppresses its app ID, never an unrelated target with its title");
    fixtureMatches.clear();
    ApplyFilter();
    const auto ptDown = tileAt(1);
    checks.Expect(s_items.size() == 3 && s_items[0].hwnd == first.hwnd &&
                      HitTest(GET_X_LPARAM(ptDown), GET_Y_LPARAM(ptDown)) == 1,
                  "mouse down hits the first running match");
    PanelProc(s_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, ptDown);
    fixtureMatches = {{L"Editor", L"editor-a", L"editor", 1000}};
    PanelProc(s_hwnd, WM_APP_APPS, 0, 0);
    checks.Expect(s_items.front().hwnd == first.hwnd, "the result list stays in place during a mouse press");
    PanelProc(s_hwnd, WM_LBUTTONUP, 0, ptDown);
    checks.Expect(launchedApp.empty() && !capturedMouse && s_open && s_items.front().launch == L"editor-a",
                  "a new top result cannot take a click meant for a window");
    PanelProc(s_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, ptDown);
    fixtureMatches.front().launch = L"editor-b";
    PanelProc(s_hwnd, WM_APP_APPS, 0, 0);
    PanelProc(s_hwnd, WM_LBUTTONUP, 0, ptDown);
    checks.Expect(launchedApp.empty() && s_open, "two launch targets with the same name are not interchangeable");
    PanelProc(s_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, ptDown);
    PanelProc(s_hwnd, WM_APP_APPS, 0, 0);
    PanelProc(s_hwnd, WM_LBUTTONUP, 0, ptDown);
    checks.Expect(launchedApp == L"editor-b" && !s_open, "an unchanged search result still launches after refresh");
    fixtureMatches.clear();
    launchedApp.clear();
    windowFixture = trayFixture = false;
}

void CheckPanelStress(Checks& checks) {
    using namespace app;
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token{};
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) {
        checks.Expect(false, "start graphics for the panel soak");
        return;
    }
    trayFixture = windowFixture = true;
    g_settings = Settings{};
    g_settings.rankByUsage = false;
    g_settings.extra.magnify = true;
    g_settings.extra.dynamicAccent = true;
    InitPanelStates();
    wchar_t duration[12]{};
    GetEnvironmentVariableW(L"TP_STRESS_SECONDS", duration, ARRAYSIZE(duration));
    const auto seconds = std::min(86400UL, std::wcstoul(duration, nullptr, 10));
    const double started = NowMs();
    DWORD beforeGdi = 0, beforeUser = 0, beforeHandles = 0;
    PROCESS_MEMORY_COUNTERS_EX base{};
    int rounds = 0;
    {
        auto icon = std::make_shared<Bitmap>(32, 32, PixelFormat32bppPARGB);
        { Graphics paint(icon.get()); paint.Clear(Color(255, 33, 90, 196)); }
        Bitmap surface(900, 600, PixelFormat32bppPARGB);
        Graphics graphics(&surface);
        graphics.SetSmoothingMode(SmoothingModeAntiAlias);
        while (rounds < 1000 || NowMs() - started < seconds * 1000.0) {
            if (rounds == 100) {
                beforeGdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
                beforeUser = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
                GetProcessHandleCount(GetCurrentProcess(), &beforeHandles);
                GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&base), sizeof(base));
            }
            InPanel panel(rounds % 3);
            s_panelHwnd[s_cur] = s_hwnd = reinterpret_cast<HWND>(0x6200 + static_cast<INT_PTR>(s_cur));
            s_open = true;
            s_anim = Anim::Showing;
            s_edge = s_cur == 0 ? kEdgeBottom : s_cur == 1 ? kEdgeLeft : kEdgeRight;
            s_bounds = s_cur == 0 ? RECT{0,0,900,600} : RECT{-900,-100,0,500};
            s_scale = s_monitorScale = 1.0f + (rounds % 5) * .25f;
            s_look = LookFromSettings();
            s_glass.SetLight((rounds / 3) % 2 == 0);
            s_sliderOn[0] = s_hasVolume = true;
            s_sliderPill[0] = (rounds / 6) % 2 == 0;
            s_volume = .55f;
            s_filter.clear();
            s_allItems.clear();
            g_settings.groupWindows = (rounds % 2) != 0;
            s_first = 0;
            s_lockedItemsW = 0;
            for (int i = 0; i < 24; ++i) {
                Tile item;
                item.hwnd = reinterpret_cast<HWND>(0x7100 + static_cast<INT_PTR>(i));
                item.title = item.search = L"editor " + std::to_wstring(i);
                item.appKey = std::to_wstring(i % 6);
                item.active = !i;
                item.icon = icon;
                s_allItems.push_back(std::move(item));
            }
            s_items = GroupTiles(s_allItems);
            UpdateIconAccent();
            FitTiles();
            FitScreen();
            UpdatePlacement();
            s_hover = 1;
            UpdateLens(NowMs());
            graphics.Clear(Color(0,0,0,0));
            const auto r = TileRect(1);
            s_pillIndex = 1;
            s_pillAt = PointF(r.X, r.Y);
            DrawPill(graphics);
            s_pillIndex = -1;
            DrawTile(graphics, 1);
            DrawSlider(graphics, 0);
            checks.Expect(graphics.GetLastStatus() == Ok, "hover highlight and volume slider draw on every panel edge");
            s_filter = L"edtr";
            ApplyFilter();
            if (!s_look.customAccent || s_items.empty() || s_visible < 1) {
                checks.Expect(false, "mixed-DPI reopen, icon color and search");
                break;
            }
            const auto target = TileRect(1);
            LPARAM pt = MAKELPARAM(static_cast<WORD>(target.X + target.Width / 2), static_cast<WORD>(target.Y + target.Height / 2));
            PanelProc(s_hwnd, WM_LBUTTONDOWN, MK_LBUTTON, pt);
            if (rounds % 7 == 0) {
                s_knownBrightness.emplace_back(reinterpret_cast<HMONITOR>(42), 80);
                Popup_DisplayChanged();
                checks.Expect(s_knownBrightness.empty() && !s_open && !capturedMouse,
                              "unplugging a monitor clears panel capture and stale brightness");
            } else PanelProc(s_hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
            PanelProc(s_hwnd, WM_LBUTTONUP, 0, pt);
            HideNow();
            if (capturedMouse || s_open || s_iconPress.index >= 0 || dragImageOpen) {
                checks.Expect(false, "closing releases drag and capture state");
                break;
            }
            ++rounds;
            if (seconds && rounds % 10 == 0) Sleep(5);
        }
        for (int slot : kPanelSlots) {
            InPanel current(slot);
            s_allItems.clear();
            s_items.clear();
            s_hwnd = s_panelHwnd[slot] = nullptr;
        }
        PROCESS_MEMORY_COUNTERS_EX mem{};
        GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem), sizeof(mem));
        DWORD handles = 0;
        GetProcessHandleCount(GetCurrentProcess(), &handles);
        DWORD gdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        DWORD user = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
        std::printf("panel cycles %d, %.1f s, GDI %lu -> %lu, USER %lu -> %lu, handles %lu -> %lu, private KiB %zu -> %zu\n",
                    rounds,(NowMs()-started)/1000,beforeGdi,gdi,beforeUser,user,beforeHandles,handles,
                    base.PrivateUsage/1024,mem.PrivateUsage/1024);
        checks.Expect(rounds >= 1000 && gdi <= beforeGdi+3 && user <= beforeUser+3 && handles <= beforeHandles+8,
                      "repeated isolated panel lifetimes have bounded resource counts");
        checks.Expect(mem.PrivateUsage < base.PrivateUsage + 16*1024*1024, "no sustained large private memory growth");
    }
    windowFixture = trayFixture = false;
    Gdiplus::GdiplusShutdown(token);
}
