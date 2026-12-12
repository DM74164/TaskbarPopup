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
std::wstring settingsDirectory;
int desktopQueries = 0;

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
SHORT WINAPI DesktopKeyState(int) { return 0; }

HRESULT WINAPI DesktopOpenShell(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID*) {
    ++desktopQueries;
    return E_NOINTERFACE;
}

std::wstring DesktopSettingsDir() { return settingsDirectory; }
std::wstring DesktopSettingsFile() { return settingsDirectory + L"\\settings.ini"; }
bool DesktopRestoreAutoHide() { return false; }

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
#define GetAsyncKeyState DesktopKeyState
#define CoCreateInstance DesktopOpenShell
#define SettingsDir DesktopSettingsDir
#define SettingsFile DesktopSettingsFile
#define GetRestoreAutoHideFlag DesktopRestoreAutoHide
#include "../src/desktop_icons.cpp"
#undef GetRestoreAutoHideFlag
#undef SettingsFile
#undef SettingsDir
#undef CoCreateInstance
#undef GetAsyncKeyState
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
    wchar_t directory[MAX_PATH]{}, fixture[MAX_PATH]{};
    const DWORD dirLength = GetTempPathW(ARRAYSIZE(directory), directory);
    s_session = 5;
    DesktopIcons_ConfigureRestartRecovery(true);
    if (dirLength && dirLength < ARRAYSIZE(directory) && GetTempFileNameW(directory, L"tbp", 0, fixture) &&
        DeleteFileW(fixture) && CreateDirectoryW(fixture, nullptr)) {
        settingsDirectory = fixture;
        const std::wstring journal = RecoveryPath();
        const std::wstring key = L"屏幕\\Display1，125%";
        const std::wstring name = L"C:\\桌面\\应用 快捷方式.lnk";
        const std::vector<IconPos> recorded = {{nullptr, {-220, 140}, name},
                                              {nullptr, {560, 230}, L"::{ShellIcon}"},
                                              {nullptr, {10, 20}, L"duplicate"}, {nullptr, {20, 30}, L"duplicate"}};
        checks.Expect(WriteRecovery(journal, key, recorded), "persist the pre-transition desktop layout");
        checks.Expect(!WriteRecovery(journal, key, {{nullptr, {20, 20}, {}}}),
                      "an empty capture does not replace a usable recovery record");
        RecoveryRecord restored;
        checks.Expect(ReadRecovery(journal, restored) && restored.key == key && restored.positions.size() == 2 &&
                          restored.explorer == 0,
                      "recover only distinct identities with the original display key");
        auto original = restored.positions.find(name);
        checks.Expect(original != restored.positions.end() && original->second.x == -220 && original->second.y == 140,
                      "Unicode shell names and negative monitor coordinates round-trip after restart");
        constexpr ULONGLONG previousExplorer = 134258840000000000;
        constexpr ULONGLONG newExplorer = previousExplorer + 10000000;
        checks.Expect(ConfirmRecovery(journal, restored, previousExplorer), "keep a usable checkpoint after successful restore");
        restored = {};
        checks.Expect(ReadRecovery(journal, restored) && restored.key == key && restored.positions.size() == 2 &&
                          restored.positions.count(name) == 1 && restored.positions.count(L"::{ShellIcon}") == 1,
                      "keep all icon positions for another Explorer restart, including a late-loading icon");
        checks.Expect(CheckpointIsCurrent(restored, previousExplorer) && !CheckpointIsCurrent(restored, newExplorer) &&
                          !CheckpointIsCurrent(restored, 0),
                      "only a new Explorer can replay a confirmed checkpoint");

        ExtendLayoutRecovery(s_session, 10000);
        checks.Expect(!s_startupRecovery.timer, "a taskbar notification alone does not start a checkpoint restore");
        RecoverAfterExplorerRestart(s_session, newExplorer, GetTickCount64());
        checks.Expect(!s_startupRecovery.timer, "a confirmed record on disk alone cannot restore desktop icons during use");
        desktopQueries = 0;
        Save(s_session);
        checks.Expect(desktopQueries == 1, "entering fullscreen opens the desktop only to capture the current layout");
        checks.Expect(ReadRecovery(journal, restored) && restored.explorer == previousExplorer,
                      "an unavailable desktop does not replace the saved checkpoint");
        s_snapshot = true;
        s_savedList = kIcons;
        RestoreDesktop(s_session);
        checks.Expect(!s_startupRecovery.timer, "leaving fullscreen after a failed capture does not replay an older layout");
        listAvailable = false;
        s_snapshot = true;
        RestoreDesktop(s_session);
        checks.Expect(!s_startupRecovery.timer, "losing the desktop list without a current capture does not start recovery");
        desktopQueries = 0;
        checks.Expect(RecoverLayout(s_session, false, true) && desktopQueries == 0,
                      "recovery limited to an interrupted transition skips a confirmed checkpoint");
        checks.Expect(!RecoverLayout(s_session, true, false) && desktopQueries == 1,
                      "startup may still try the confirmed layout once Explorer is ready");

        const std::wstring shellIcon = L"::{ShellIcon}";
        const std::vector<IconPos> complete = {{nullptr, {-220, 140}, name}, {nullptr, {560, 230}, shellIcon}};
        RememberVerifiedLayout(key, recorded, previousExplorer);
        checks.Expect(s_verifiedLayout.record.positions.empty(), "ambiguous desktop captures cannot become restart backups");
        RememberVerifiedLayout(key, complete, previousExplorer);
        const ULONGLONG checked = s_verifiedLayout.checked;
        RecoverAfterExplorerRestart(s_session, previousExplorer, checked);
        checks.Expect(!s_startupRecovery.timer, "the same Explorer can recreate its taskbar without restoring icons");
        ForgetLayoutWhileOnDesktop(newExplorer);
        checks.Expect(s_verifiedLayout.record.explorer == previousExplorer,
                      "Explorer taking foreground as it restarts preserves the prior layout");
        RecoverAfterExplorerRestart(s_session, newExplorer, checked + 6 * 60000);
        checks.Expect(!s_startupRecovery.timer, "an old in-memory layout cannot override a new desktop");
        RecoverAfterExplorerRestart(s_session, newExplorer, checked + 150000);
        checks.Expect(s_startupRecovery.timer && s_startupRecovery.replacementExplorer == newExplorer &&
                          s_startupRecovery.restartLayout.record.explorer == previousExplorer &&
                          s_startupRecovery.restartLayout.record.positions.size() == 2,
                      "a fresh capture starts recovery for the specific replacement Explorer");
        const RecoveryRecord& backup = s_startupRecovery.restartLayout.record;
        checks.Expect(HasSameIcons(backup, {{name, 1}, {shellIcon, 1}}) &&
                          !HasSameIcons(backup, {{name, 2}, {shellIcon, 1}}) &&
                          !HasSameIcons(backup, {{name, 1}, {L"new shortcut", 1}}),
                      "runtime recovery requires an exact, unambiguous match for the complete list");
        desktopQueries = 0;
        PollStartupRecovery(s_startupRecovery.started + kExplorerSettleMs - 1);
        checks.Expect(desktopQueries == 0, "the replacement Explorer has time to load its desktop");
        PollStartupRecovery(s_startupRecovery.started + kExplorerSettleMs);
        checks.Expect(desktopQueries == 1 && s_startupRecovery.timer,
                      "runtime recovery retries if the desktop is unavailable after the settling period");
        const DWORD readyAt = s_startupRecovery.started;
        const ULONGLONG secondExplorer = newExplorer + 10000000;
        const ULONGLONG secondReadyAt = GetTickCount64() + kExplorerSettleMs;
        HandleTaskbarReady(s_session - 1, true, secondExplorer, secondReadyAt);
        HandleTaskbarReady(s_session, true, newExplorer, secondReadyAt);
        checks.Expect(s_startupRecovery.replacementExplorer == newExplorer && s_startupRecovery.started == readyAt,
                      "stale notifications and taskbar recreation do not reset restart recovery");
        HandleTaskbarReady(s_session, true, secondExplorer, secondReadyAt);
        checks.Expect(s_startupRecovery.replacementExplorer == secondExplorer &&
                          s_startupRecovery.started == static_cast<DWORD>(secondReadyAt) && backup.explorer == previousExplorer,
                      "a second Explorer restart keeps the original layout and restarts the settling period");
        const int queriesBeforeDisable = desktopQueries;
        DesktopIcons_ConfigureRestartRecovery(false);
        PollStartupRecovery(s_startupRecovery.started + kExplorerSettleMs);
        checks.Expect(!s_startupRecovery.timer && desktopQueries == queriesBeforeDisable,
                      "disabling automatic fullscreen recovery cancels an in-flight desktop restore");
        DesktopIcons_ConfigureRestartRecovery(true);
        RememberVerifiedLayout(key, complete, previousExplorer);
        ForgetLayoutWhileOnDesktop(previousExplorer);
        RecoverAfterExplorerRestart(s_session, newExplorer, GetTickCount64());
        checks.Expect(!s_startupRecovery.timer, "desktop use invalidates the last capture until positions are verified again");

        checks.Expect(WriteRecovery(journal, key, recorded) && ReadRecovery(journal, restored) &&
                          !CheckpointIsCurrent(restored, previousExplorer),
                      "a pending fullscreen layout can still recover after an app restart in the same Explorer");
        desktopQueries = 0;
        checks.Expect(!RecoverLayout(s_session, false, false) && desktopQueries == 1,
                      "an interrupted transition is eligible for recovery");
        s_snapshot = true;
        s_savedList = kIcons;
        s_recoveryWritten = true;
        RestoreDesktop(s_session);
        checks.Expect(s_startupRecovery.timer && !s_startupRecovery.includeCheckpoint,
                      "losing the desktop list can recover the current fullscreen capture");
        StopStartupRecovery();
        listAvailable = true;
        DeleteFileW(journal.c_str());
        RemoveDirectoryW(fixture);
    } else {
        checks.Expect(false, "create an isolated desktop recovery record");
    }

    const DWORD started = 10000;
    StartupRecovery startup{1, 5, started, started - kStartupRetryMs};
    checks.Expect(startup.Due(started + 200) && !startup.Final(started + 200), "restore early without closing recovery");
    startup.checked = started + 3000;
    checks.Expect(startup.Due(started + 4000) && !startup.Final(started + 4000),
                  "recover again after the delayed Explorer desktop reload");
    s_startupRecovery = startup;
    ExtendLayoutRecovery(s_session + 1, started + 5100);
    checks.Expect(s_startupRecovery.started == started, "a taskbar-ready notification from another session is ignored");
    ExtendLayoutRecovery(s_session, started + 5100);
    startup = s_startupRecovery;
    s_startupRecovery = {};
    startup.checked = started + 7800;
    checks.Expect(startup.Due(started + 8800) && !startup.Final(started + 8800),
                  "the post-taskbar recovery window covers a reload more than eight seconds after app startup");
    startup.started = started;
    startup.checked = started + kStartupRecoveryMs - 200;
    checks.Expect(startup.Due(started + kStartupRecoveryMs) && startup.Final(started + kStartupRecoveryMs),
                  "run a final verification even after a recent retry");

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
