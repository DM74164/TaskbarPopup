// 在隔离的窗口、进程和屏幕模型上跑正式的图标工作线程和位置记忆逻辑。
#include "checks.h"
#include "../src/common.h"
#include <filesystem>

namespace {
const HWND fixtureWindow = reinterpret_cast<HWND>(0x7100);
const HWND splashWindow = reinterpret_cast<HWND>(0x7101);
const HMONITOR fixtureMonitor = reinterpret_cast<HMONITOR>(0x5200);
const HMONITOR otherMonitor = reinterpret_cast<HMONITOR>(0x5300);
HMONITOR currentMonitor = fixtureMonitor;
std::vector<HMONITOR> fixtureDisplays{fixtureMonitor};
std::atomic<bool> present{true};
std::atomic<unsigned> scans{0};
RECT fixtureWork{0, 0, 1600, 1000}, placement{100, 100, 900, 700};
bool connected = true, minimized = false;
bool splash = false, scanFailed = false;
int moves = 0;
HANDLE entered = nullptr, resume = nullptr;
HANDLE opacityOwner = nullptr;
LONG_PTR layerStyle = 0;
BYTE layerAlpha = 255;
bool rejectAlpha = false;

LONG_PTR SetLayerStyle(HWND, int, LONG_PTR style) {
    const auto previous = layerStyle;
    layerStyle = style;
    return previous;
}
BOOL SetLayerAlpha(HWND, COLORREF, BYTE alpha, DWORD) {
    if (rejectAlpha) return FALSE;
    layerAlpha = alpha;
    return TRUE;
}

BOOL ScanFixture(WNDENUMPROC callback, LPARAM lp) {
    ++scans;
    if (scanFailed) return FALSE;
    if (splash) callback(splashWindow, lp);
    if (present) callback(fixtureWindow, lp);
    return TRUE;
}
DWORD OwnerFixture(HWND, DWORD* pid) {
    *pid = 123;
    return 1;
}
BOOL WorkFixture(HMONITOR, MONITORINFO* out) {
    out->rcWork = fixtureWork;
    return connected;
}
BOOL PlaceFixture(HWND, HWND, int x, int y, int w, int h, UINT) {
    ++moves;
    placement = {x, y, x + w, y + h};
    return TRUE;
}
std::shared_ptr<Gdiplus::Bitmap> LoadFixtureIcon(const std::wstring& path, int px) {
    if (path == L"blocked") {
        SetEvent(entered);
        WaitForSingleObject(resume, 4000);
    }
    return std::make_shared<Gdiplus::Bitmap>(px, px, PixelFormat32bppPARGB);
}
template <class Predicate>
bool WaitUntil(Predicate predicate) {
    const auto start = GetTickCount64();
    while (!predicate()) {
        if (GetTickCount64() - start > 3500) return false;
        Sleep(1);
    }
    return true;
}
}  // namespace

#define EnumWindows ScanFixture
#define GetWindowThreadProcessId OwnerFixture
#define MonitorFromWindow(hwnd, flags) currentMonitor
#define MonitorScale(hwnd) ((void)(hwnd), 1.25f)
#define IsTaskbarWindow(hwnd) ((present.load() && (hwnd) == fixtureWindow) || (splash && (hwnd) == splashWindow))
#define AppWindowTarget(hwnd) (hwnd)
#define GetProcessPath(hwnd) std::wstring(L"C:\\Example.exe")
#define GetWindowAumid(hwnd) \
    std::wstring {}
#define GetWindowTitle(hwnd) std::wstring(L"微信 Work")
#define ReadWindowIcon(hwnd, path) LoadFixtureIcon(L"window", 40)
#define ShellItemIcon LoadFixtureIcon
#define GetClassNameStr(hwnd) \
    std::wstring {}
#include "../src/catalog.cpp"
#define GetMonitorInfoW WorkFixture
#define GetWindowRect(hwnd, out) ((*(out) = placement), TRUE)
#define GetForegroundWindow() fixtureWindow
#define IsIconic(hwnd) ((void)(hwnd), minimized)
#define IsZoomed(hwnd) false
#define IsFullscreenApp(hwnd) false
#define GetWindowLongPtrW(hwnd, style) \
    ((style) == GWL_STYLE ? ((hwnd) == splashWindow ? 0 : static_cast<LONG_PTR>(WS_THICKFRAME)) : layerStyle)
#define IsWindow(hwnd) ((hwnd) == fixtureWindow)
#define IsOwnProcess(hwnd) false
#define GetPropW(hwnd, key) opacityOwner
#define SetPropW(hwnd, key, value) ((opacityOwner = (value)), TRUE)
#define RemovePropW(hwnd, key) (opacityOwner = nullptr)
#define SetWindowLongPtrW SetLayerStyle
#define SetLayeredWindowAttributes SetLayerAlpha
#define RedrawWindow(hwnd, rect, region, flags) ((void)0)
#define GetAsyncKeyState(key) 0
#define SetWindowPos PlaceFixture
#define MonitorsInOrder() fixtureDisplays
#define MonitorKey(monitor) std::wstring((monitor) == fixtureMonitor ? L"display-a" : L"display-b")
#include "../src/window_tools.cpp"
#undef EnumWindows
#undef GetWindowThreadProcessId
#undef MonitorFromWindow
#undef MonitorScale
#undef IsTaskbarWindow
#undef AppWindowTarget
#undef GetProcessPath
#undef GetWindowAumid
#undef GetWindowTitle
#undef ReadWindowIcon
#undef ShellItemIcon
#undef GetClassNameStr
#undef GetMonitorInfoW
#undef GetWindowRect
#undef GetForegroundWindow
#undef IsIconic
#undef IsZoomed
#undef IsFullscreenApp
#undef GetWindowLongPtrW
#undef IsWindow
#undef IsOwnProcess
#undef GetPropW
#undef SetPropW
#undef RemovePropW
#undef SetWindowLongPtrW
#undef SetLayeredWindowAttributes
#undef RedrawWindow
#undef GetAsyncKeyState
#undef SetWindowPos
#undef MonitorsInOrder
#undef MonitorKey

void CheckRecovery(Checks& checks) {
    using namespace app;
    namespace fs = std::filesystem;
    const auto data = fs::temp_directory_path() / (L"TaskbarPopup-recovery-" + std::to_wstring(GetCurrentProcessId()) +
                                                   L"-" + std::to_wstring(GetTickCount64()));
    if (!fs::create_directory(data) || !SetEnvironmentVariableW(L"APPDATA", data.c_str())) {
        checks.Expect(false, "isolate recovery tests");
        return;
    }
    g_settings.extra.remember = true;
    const RECT odd{-1921, -120, 0, 959};
    RECT palette{};
    for (int band : {12, 15, 18, 24}) {
        checks.Expect(ZoneAtPoint(odd, {-900, 450}, band, true, palette) == -1 && !IsRectEmpty(&palette),
                      "no snap between picker and edges");
        for (int zone = 0; zone < 15; ++zone) {
            const auto cell = Cell(palette, zone);
            const POINT center{(cell.left + cell.right) / 2, (cell.top + cell.bottom) / 2};
            checks.Expect(ZoneAtPoint(odd, center, band, true, palette) == zone,
                          "press and release target the same Shift picker layout at each DPI");
        }
        const LONG cut = ZoneRect(odd, 6).right;
        checks.Expect(ZoneAtPoint(odd, {cut - 1, -120}, band, false, palette) == 6 &&
                          ZoneAtPoint(odd, {cut, -120}, band, false, palette) == 7 &&
                          ZoneAtPoint(odd, {-1, 958}, band, false, palette) == 5 &&
                          ZoneAtPoint(odd, {-1920, 440}, band, false, palette) == 0,
                      "edge preview honors exact odd-width cuts, corners and side halves");
    }
    SaveSettings();
    WindowMemory_Update();
    WindowMemory_Update(true);
    checks.Expect(moves == 0 && s_positions.size() == 1, "first scan learns positions without moving existing windows");
    const auto copy = data / L"export.ini";
    wchar_t value[256]{};
    checks.Expect(ExportSettings(copy.wstring()) &&
                      !GetPrivateProfileStringW(L"State", L"WindowPositions", L"", value, ARRAYSIZE(value), copy.c_str()),
                  "monitor and window history is excluded from exported settings");
    fs::remove(copy);
    WindowMemory_Reset();
    s_positions.clear();
    present = false;
    WindowMemory_Update();
    present = true;
    fixtureWork = {-2000, -250, 0, 1000};
    WindowMemory_Update();
    const RECT expected{-1875, -125, -875, 625};
    checks.Expect(moves == 1 && EqualRect(&placement, &expected), "reopen on a moved monitor at 125 percent scaling");
    for (int i = 0; i < 2; ++i) {
        present = false;
        WindowMemory_Update();
        present = true;
        connected = i != 0;
        minimized = i == 1;
        WindowMemory_Update();
    }
    minimized = false;
    WindowMemory_Reset();
    WindowMemory_Update();
    checks.Expect(moves == 1, "no reposition on unplug, minimized launch or resume");
    scanFailed = true;
    WindowMemory_Update();
    scanFailed = false;
    WindowMemory_Update();
    checks.Expect(moves == 1, "a failed scan cannot make an existing window look newly opened");
    currentMonitor = otherMonitor;
    fixtureDisplays = {otherMonitor};
    placement = {-1600, 0, -800, 600};
    WindowMemory_Reset();
    WindowMemory_Update();
    WindowMemory_Update(true);
    checks.Expect(s_positions.begin()->second.monitor == PlacementKey(L"display-a"),
                  "automatic relocation to the only remaining display preserves the disconnected display");
    fixtureDisplays = {fixtureMonitor, otherMonitor};
    WindowMemory_Reset();
    WindowMemory_Update();
    WindowMemory_Update();
    checks.Expect(s_positions.begin()->second.monitor == PlacementKey(L"display-a") && moves == 1,
                  "reconnecting the original display does not save the unchanged temporary position or move a live window");
    WindowMemory_Reset();
    s_positions.clear();
    currentMonitor = fixtureMonitor;
    present = false;
    splash = true;
    WindowMemory_Update();
    present = true;
    const auto before = moves;
    WindowMemory_Update();
    checks.Expect(moves == before + 1 && EqualRect(&placement, &expected),
                  "a non-resizable splash cannot consume the first normal window's saved location");
    splash = false;
    currentMonitor = otherMonitor;
    WindowMemory_Update();
    checks.Expect(s_positions.begin()->second.monitor == PlacementKey(L"display-b"),
                  "a move between connected screens still updates the saved display");
    currentMonitor = fixtureMonitor;
    fixtureDisplays = {fixtureMonitor};
    WindowMemory_Reset();
    WindowMemory_Update();
    OffsetRect(&placement, 50, 0);
    WindowMemory_Update();
    checks.Expect(s_positions.begin()->second.monitor == PlacementKey(L"display-a"),
                  "moving the window after relocation can teach a permanent replacement display");
    WindowTools_Stop();
    fs::remove(SettingsFile());
    fs::remove(SettingsDir());
    fs::remove(data);

    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token{};
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) {
        checks.Expect(false, "start GDI+ for the async worker");
        return;
    }
    g_mainWnd = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    entered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    resume = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    checks.Expect(g_mainWnd && entered && resume, "create isolated worker synchronization objects");
    if (g_mainWnd && entered && resume) {
        layerStyle = WS_EX_LAYERED | WS_EX_TOPMOST;
        checks.Expect(!ChangeWindowOpacity(fixtureWindow, 128) && layerAlpha == 255 && !opacityOwner,
                      "an existing application-managed layered window is left intact");
        layerStyle = WS_EX_TOPMOST;
        rejectAlpha = true;
        checks.Expect(!ChangeWindowOpacity(fixtureWindow, 128) && layerStyle == WS_EX_TOPMOST && !opacityOwner,
                      "failed opacity change rolls back only the added style");
        rejectAlpha = false;
        checks.Expect(ChangeWindowOpacity(fixtureWindow, 128) && ChangeWindowOpacity(fixtureWindow, 217) &&
                          layerAlpha == 217 && opacityOwner == g_mainWnd,
                      "repeated opacity changes retain ownership");
        WindowTools_Stop();
        checks.Expect(layerStyle == WS_EX_TOPMOST && !opacityOwner && s_opacity.empty(),
                      "shutdown undoes our opacity without removing topmost");
        scans = 0;
        Catalog_Prime();
        checks.Expect(WaitUntil([] { return Catalog_Lookup(fixtureWindow, {}, 40) != nullptr; }),
                      "asynchronous DPI-aware priming");
        WindowEntry warm;
        warm.title = L"微信 Work";
        checks.Expect(Catalog_Metadata(fixtureWindow, 123, 40, warm) && warm.titleIndex &&
                          warm.titleIndex->full == L"weixinwork" && Catalog_Lookup(fixtureWindow, {}, 64) == warm.icon,
                      "the worker indexes titles and a second bar shares the decoded image");
        WindowEntry renamed;
        renamed.title = L"changed title";
        checks.Expect(Catalog_Metadata(fixtureWindow, 123, 40, renamed) && !renamed.titleIndex,
                      "a renamed window cannot use the previous title's pinyin");
        checks.Expect(
            Catalog_Windows(fixtureWindow).size() == 1 && Catalog_Windows(fixtureWindow).size() == 1 && scans == 1,
            "warm bars share one snapshot");
        present = false;
        Catalog_WindowsChanged();
        checks.Expect(Catalog_Windows(nullptr).empty() && scans == 2, "destroyed windows invalidate the old snapshot");
        const auto jobs = g_catalogLoads.load();
        Catalog_Icon(L"blocked", 32);
        checks.Expect(WaitForSingleObject(entered, 3000) == WAIT_OBJECT_0, "pause an in-flight shell request");
        for (int i = 0; i < 20; ++i) Catalog_Icon(L"blocked", 32);
        SetEvent(resume);
        checks.Expect(
            WaitUntil([] { return Catalog_Lookup(nullptr, L"blocked", 32) != nullptr; }) && g_catalogLoads == jobs + 1,
            "identical requests are coalesced");
        ResetEvent(entered);
        ResetEvent(resume);
        Catalog_Icon(L"blocked", 48);
        checks.Expect(WaitForSingleObject(entered, 3000) == WAIT_OBJECT_0, "pause the old generation");
        Catalog_Reset();
        Catalog_Icon(L"fresh", 48);
        SetEvent(resume);
        checks.Expect(WaitUntil([] { return Catalog_Lookup(nullptr, L"fresh", 48) != nullptr; }) &&
                          !Catalog_Lookup(nullptr, L"blocked", 48) && !Catalog_Lookup(nullptr, L"blocked", 32),
                      "late results cannot repopulate a reset cache");
    }
    Catalog_Stop();
    if (entered) CloseHandle(entered);
    if (resume) CloseHandle(resume);
    if (g_mainWnd) DestroyWindow(g_mainWnd);
    g_mainWnd = nullptr;
    Gdiplus::GdiplusShutdown(token);
}
