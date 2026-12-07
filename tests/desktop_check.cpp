#include "checks.h"
#include "../src/common.h"

namespace {

const HWND kCover = reinterpret_cast<HWND>(0x8801);
const HWND kIcons = reinterpret_cast<HWND>(0x8802);
const HMONITOR kScreen = reinterpret_cast<HMONITOR>(0x8803);
constexpr RECT kDesktop{0, 0, 2560, 1600};
constexpr RECT kWork{0, 0, 2560, 1540};
RECT workArea = kWork;
float scale = 1.25f;
bool listAvailable = true;
bool paintResponds = true;
int wallpaperFrames = 0;

enum class Operation { HideCover, ShowIcons, RedrawIcons, CaptureWallpaper, CaptureIcons, CaptureFailed, Frame, ClearRecoveryFlag };
std::vector<Operation> operations;

BOOL WINAPI DesktopShow(HWND hwnd, int show) {
    if (hwnd == kCover && show == SW_HIDE) operations.push_back(Operation::HideCover);
    if (hwnd == kIcons && show == SW_SHOWNA) operations.push_back(Operation::ShowIcons);
    return TRUE;
}

BOOL WINAPI DesktopRedraw(HWND hwnd, const RECT*, HRGN, UINT) {
    if (hwnd == kIcons) operations.push_back(Operation::RedrawIcons);
    return TRUE;
}

BOOL WINAPI DesktopCapture(HWND hwnd, HDC dc, UINT) {
    if (hwnd != kIcons || !paintResponds) {
        operations.push_back(Operation::CaptureFailed);
        return FALSE;
    }
    const bool icons = wallpaperFrames == 0;
    if (!icons) --wallpaperFrames;
    operations.push_back(icons ? Operation::CaptureIcons : Operation::CaptureWallpaper);
    const COLORREF color = icons ? RGB(200, 200, 200) : RGB(20, 20, 20);
    for (int x = 0; x < 24; ++x) SetPixelV(dc, x, 0, color);
    return TRUE;
}

BOOL WINAPI DesktopResponding(HWND) { return FALSE; }

void DesktopFrame() { operations.push_back(Operation::Frame); }

BOOL WINAPI DesktopWindowExists(HWND hwnd) { return (hwnd == kIcons && listAvailable) || hwnd == kCover; }

BOOL WINAPI DesktopWindowRect(HWND hwnd, LPRECT rect) {
    if (hwnd != kIcons || !listAvailable) return FALSE;
    *rect = kDesktop;
    return TRUE;
}

HMONITOR WINAPI DesktopMonitor(HWND hwnd, DWORD) { return DesktopWindowExists(hwnd) ? kScreen : nullptr; }

BOOL WINAPI DesktopMonitorInfo(HMONITOR monitor, LPMONITORINFO info) {
    if (monitor != kScreen) return FALSE;
    info->rcMonitor = kDesktop;
    info->rcWork = workArea;
    return TRUE;
}

float DesktopScale(HMONITOR) { return scale; }
int WINAPI DesktopMetrics(int index) { return index == SM_CMONITORS ? 1 : ::GetSystemMetrics(index); }

void RecordDesktopHidden(bool hidden) {
    if (!hidden) operations.push_back(Operation::ClearRecoveryFlag);
}

}  // namespace

#define ShowWindow DesktopShow
#define RedrawWindow DesktopRedraw
#define PrintWindow DesktopCapture
#define IsHungAppWindow DesktopResponding
#define WaitForVBlank DesktopFrame
#define IsWindow DesktopWindowExists
#define IsWindowVisible DesktopWindowExists
#define GetSystemMetrics DesktopMetrics
#define GetWindowRect DesktopWindowRect
#define MonitorFromWindow DesktopMonitor
#define GetMonitorInfoW DesktopMonitorInfo
#define MonitorScale DesktopScale
#define SetDesktopIconsHiddenFlag RecordDesktopHidden
#include "../src/desktop_icons.cpp"
#undef SetDesktopIconsHiddenFlag
#undef MonitorScale
#undef GetMonitorInfoW
#undef MonitorFromWindow
#undef GetWindowRect
#undef GetSystemMetrics
#undef IsWindowVisible
#undef IsWindow
#undef WaitForVBlank
#undef IsHungAppWindow
#undef PrintWindow
#undef RedrawWindow
#undef ShowWindow

void CheckDesktopRestore(Checks& checks) {
    using namespace app;
    wchar_t directory[MAX_PATH]{}, journal[MAX_PATH]{};
    const DWORD dirLength = GetTempPathW(ARRAYSIZE(directory), directory);
    if (dirLength && dirLength < ARRAYSIZE(directory) && GetTempFileNameW(directory, L"tbp", 0, journal)) {
        const std::wstring key = L"屏幕\\Display1，125%";
        const std::wstring name = L"C:\\桌面\\应用 快捷方式.lnk";
        const std::vector<IconPos> recorded = {{nullptr, {-220, 140}, name},
                                              {nullptr, {560, 230}, L"::{ShellIcon}"},
                                              {nullptr, {10, 20}, L"duplicate"}, {nullptr, {20, 30}, L"duplicate"}};
        checks.Expect(WriteRecovery(journal, key, recorded), "persist the pre-transition desktop layout");
        checks.Expect(!WriteRecovery(journal, key, {{nullptr, {20, 20}, {}}}),
                      "an empty capture does not replace a usable recovery record");
        std::wstring savedKey;
        IconPositions restored;
        checks.Expect(ReadRecovery(journal, savedKey, restored) && savedKey == key && restored.size() == 2,
                      "recover only distinct identities with the original display key");
        auto original = restored.find(name);
        checks.Expect(original != restored.end() && original->second.x == -220 && original->second.y == 140,
                      "Unicode shell names and negative monitor coordinates round-trip after restart");
        restored.erase(name);
        checks.Expect(!CommitRecovery(journal, key, restored), "a partial restore still has pending icons");
        restored.clear();
        checks.Expect(ReadRecovery(journal, savedKey, restored) && savedKey == key && restored.size() == 1 &&
                          restored.count(L"::{ShellIcon}") == 1,
                      "late-loading icons retain saved coordinates without replaying already restored icons");
        restored.clear();
        checks.Expect(CommitRecovery(journal, key, restored) && GetFileAttributesW(journal) == INVALID_FILE_ATTRIBUTES,
                      "the recovery record is removed after the last pending icon is restored");
        DeleteFileW(journal);
    } else {
        checks.Expect(false, "create an isolated desktop recovery record");
    }

    s_savedList = kIcons;
    s_savedListRect = s_savedScreen = kDesktop;
    s_savedWork = kWork;
    s_savedScale = 1.25f;
    checks.Expect(SavedLayoutMatches(), "saved icon coordinates apply after the original work area returns");
    workArea = kDesktop;
    checks.Expect(!SavedLayoutMatches(), "icon coordinates are skipped while Explorer is still using the fullscreen work area");
    workArea = kWork;
    scale = 1.5f;
    checks.Expect(!SavedLayoutMatches(), "keep Explorer's layout after a DPI change with the same display dimensions");
    scale = 1.25f;
    listAvailable = false;
    checks.Expect(!SavedLayoutMatches(), "do not restore against a list window lost during Explorer restart");
    listAvailable = true;

    s_icons = {{nullptr, {16, 20}}, {nullptr, {16, 120}}};
    checks.Expect(!AtSaved({{LONG_MIN, LONG_MIN}, {LONG_MIN, LONG_MIN}}),
                  "unreadable icon positions cannot validate a new screenshot");
    checks.Expect(AtSaved({{16, 20}, {LONG_MIN, LONG_MIN}}), "a deleted icon does not block capture of the remaining icons");
    checks.Expect(!AtSaved({{16, 20}, {LONG_MIN, LONG_MIN}}, false),
                  "an incomplete layout cannot use an old screenshot to cover a live redraw");
    s_icons.clear();

    s_session = 5;
    s_snapshot = true;
    s_cover = kCover;
    s_coverShown = true;
    s_hiddenList = kIcons;
    RestoreDesktop(4);
    checks.Expect(operations.empty() && s_hiddenList == kIcons && s_coverShown && s_snapshot,
                  "a superseded restore leaves the current desktop transition intact");
    RestoreDesktop(5);
    checks.Expect(operations == std::vector<Operation>{Operation::HideCover, Operation::ShowIcons,
                                                       Operation::RedrawIcons, Operation::ClearRecoveryFlag},
                  "remove an unverified screenshot before making real icons visible");
    operations.clear();
    CoverAndHide();
    checks.Expect(operations.empty() && !s_hiddenList && !s_hiddenNow.load(),
                  "without a usable screenshot a fullscreen transition leaves real icons visible");

    const std::vector<DWORD> photo(24, 0xFFC8C8C8);
    auto prepareCover = [&] {
        s_coverShown = true;
        s_hiddenList = kIcons;
        s_desktopRoot = kIcons;
        s_shotWindow = kDesktop;
        s_shotBits = photo.data();
        for (size_t i = 0; i < photo.size(); ++i) s_iconSamples.push_back(i);
    };
    prepareCover();
    wallpaperFrames = 1;
    ShowIcons(5);
    checks.Expect(operations == std::vector<Operation>{Operation::ShowIcons, Operation::RedrawIcons,
                                                       Operation::CaptureWallpaper, Operation::CaptureIcons,
                                                       Operation::Frame, Operation::Frame, Operation::HideCover,
                                                       Operation::ClearRecoveryFlag},
                  "the cover stays through a wallpaper-only frame and is removed after the icon pixels are visible");
    operations.clear();
    paintResponds = false;
    prepareCover();
    ShowIcons(5);
    checks.Expect(operations == std::vector<Operation>{Operation::ShowIcons, Operation::RedrawIcons,
                                                       Operation::CaptureFailed, Operation::HideCover, Operation::ClearRecoveryFlag},
                  "a failed desktop capture cannot leave the cover visible");

    s_savedEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    checks.Expect(s_savedEvent != nullptr, "create the desktop preparation event");
    if (s_savedEvent) {
        SignalSaved(4);
        checks.Expect(WaitForSingleObject(s_savedEvent, 0) == WAIT_TIMEOUT,
                      "a stale preparation cannot release the next fullscreen transition");
        SignalSaved(5);
        checks.Expect(WaitForSingleObject(s_savedEvent, 0) == WAIT_OBJECT_0, "the current transition can proceed");
        CloseHandle(s_savedEvent);
        s_savedEvent = nullptr;
    }
}
