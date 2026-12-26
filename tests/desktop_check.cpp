#include "checks.h"
#include "../src/common.h"

#include <cwchar>

namespace {

const HWND kCover = reinterpret_cast<HWND>(0x8801);
const HWND kIcons = reinterpret_cast<HWND>(0x8802);
const HMONITOR kScreen = reinterpret_cast<HMONITOR>(0x8803);
const HWND kTray = reinterpret_cast<HWND>(0x8804);
constexpr RECT kDesktop{0, 0, 2560, 1600};
constexpr RECT kWork{0, 0, 2560, 1540};
RECT workArea = kWork;
float scale = 1.25f;
bool listAvailable = true;
bool paintResponds = true;
int wallpaperFrames = 0;
std::wstring settingsDirectory;
int desktopQueries = 0;
bool trayReady = false;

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

HWND WINAPI DesktopFindWindow(LPCWSTR name, LPCWSTR) {
    return trayReady && name && std::wcscmp(name, L"Shell_TrayWnd") == 0 ? kTray : nullptr;
}

DWORD WINAPI DesktopWindowProcess(HWND window, LPDWORD process) {
    if (window != kTray || !trayReady) return 0;
    if (process) *process = GetCurrentProcessId();
    return GetCurrentThreadId();
}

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
#define FindWindowW DesktopFindWindow
#define GetWindowThreadProcessId DesktopWindowProcess
#define CoCreateInstance DesktopOpenShell
#define SettingsDir DesktopSettingsDir
#define SettingsFile DesktopSettingsFile
#define GetRestoreAutoHideFlag DesktopRestoreAutoHide
#include "../src/desktop_icons.cpp"
#undef GetRestoreAutoHideFlag
#undef SettingsFile
#undef SettingsDir
#undef CoCreateInstance
#undef GetWindowThreadProcessId
#undef FindWindowW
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
    const RECT area{-32, -16, 0, 0};
    std::vector<BYTE> mask(32 * 16, 0);
    MarkIconCell(mask, area, {LONG_MAX, -1}, {40, 40});
    checks.Expect(std::count(mask.begin(), mask.end(), BYTE{1}) == 0, "an old off-screen icon cannot mark another row");
    MarkIconCell(mask, area, {-1, -1}, {40, 40});
    checks.Expect(std::count(mask.begin(), mask.end(), BYTE{1}) == 81, "icon cells clip at the last row and column");
    struct BlockedGrid {
        std::vector<POINT> requests;

        HRESULT SelectAndPositionItems(UINT count, const PCUITEMID_CHILD*, const POINT* targets, DWORD) {
            requests.insert(requests.end(), targets, targets + count);
            return S_OK;
        }

        HRESULT GetItemPosition(PCUITEMID_CHILD, POINT* position) {
            *position = {};
            return S_OK;
        }
    } blockedGrid;
    ITEMID_CHILD first{}, second{};
    const std::vector<PCUITEMID_CHILD> blockedIcons{&first, &second};
    const std::vector<POINT> targets{{93, 125}, {186, 250}};
    const bool restoredBlockedGrid = PositionItems(&blockedGrid, blockedIcons, targets, false, [] { return true; });
    checks.Expect(!restoredBlockedGrid && !blockedGrid.requests.empty() &&
                      std::all_of(blockedGrid.requests.begin(), blockedGrid.requests.end(), [&](POINT request) {
                          return PositionMatches(request, targets[0]) || PositionMatches(request, targets[1]);
                      }),
                  "a blocked grid retries saved positions only");

    auto layout = [](int workBottom, int rowSpacing, int dpi = 120, int columnSpacing = 93,
                     const wchar_t* monitor = L"internal display") {
        return DesktopLayout{kDesktop, {columnSpacing, rowSpacing}, {{monitor, dpi, kDesktop, {0, 0, 2560, workBottom}}}};
    };
    const DesktopLayout reserved = layout(1540, 125);
    const DesktopLayout expanded = layout(1600, 122);
    checks.Expect(WorkAreaExpanded(reserved, expanded), "Explorer restart can recover in an expanded work area");
    checks.Expect(!WorkAreaExpanded(expanded, reserved), "keep the current icon layout when the work area shrinks");
    checks.Expect(!WorkAreaExpanded(reserved, layout(1540, 122)),
                  "skip a grid change without a work area expansion");
    checks.Expect(!WorkAreaExpanded(reserved, layout(1600, 122, 120, 96)),
                  "a vertical work area expansion preserves horizontal spacing");
    checks.Expect(!WorkAreaExpanded(reserved, layout(1600, 122, 144)) &&
                      !WorkAreaExpanded(reserved, layout(1600, 122, 120, 93, L"external display")),
                  "a replacement screen or scale prevents restore even when the work area expands");
    WorkAreaExpansion taller;
    checks.Expect(ReadLayoutKey(L" 0 0 1600 3840 93 125 1 \"monitor\" 120 0 0 1600 3840 0 0 1600 3780", taller.saved) &&
                      ReadLayoutKey(L" 0 0 1600 3840 93 122 1 \"monitor\" 120 0 0 1600 3840 0 0 1600 3840", taller.current) &&
                      WorkAreaExpanded(taller.saved, taller.current),
                  "parse the work-area expansion from stored layout metadata");
    IconPositions movedGrid;
    const IconPositions oldRow{{L"row 25", {16, 3127}}};
    const std::vector<IconPos> nextRow{{nullptr, {16, 3174}, L"row 25"}};
    checks.Expect(MapGridPositions(taller, oldRow, nextRow, movedGrid) && movedGrid.count(L"row 25") &&
                      PositionMatches(movedGrid.at(L"row 25"), {16, 3052}),
                  "recompute the original grid row even when an adjacent row is closer in pixels");
    const std::vector<IconPos> mixedGrid{{nullptr, {16, 3174}, L"row 25"}, {nullptr, {16, 3053}, L"loading"}};
    checks.Expect(!MapGridPositions(taller, oldRow, mixedGrid, movedGrid),
                  "wait for a consistent grid when Explorer is still arranging icons");

    WorkAreaExpansion twoMonitors = taller;
    const RECT leftBounds{-1600, 0, 0, 3840};
    twoMonitors.saved.list.left = twoMonitors.current.list.left = leftBounds.left;
    twoMonitors.saved.monitors.insert(twoMonitors.saved.monitors.begin(),
                                     {L"left", 120, leftBounds, {-1600, 0, 0, 3780}});
    twoMonitors.current.monitors.insert(twoMonitors.current.monitors.begin(),
                                       {L"left", 120, leftBounds, leftBounds});
    const IconPositions oldBoth{{L"left", {16, 3127}}, {L"right", {1616, 3128}}};
    const std::vector<IconPos> currentBoth{{nullptr, {16, 3174}, L"left"}, {nullptr, {1616, 3175}, L"right"}};
    checks.Expect(WorkAreaExpanded(twoMonitors.saved, twoMonitors.current) &&
                      MapGridPositions(twoMonitors, oldBoth, currentBoth, movedGrid) &&
                      PositionMatches(movedGrid.at(L"left"), {16, 3052}) &&
                      PositionMatches(movedGrid.at(L"right"), {1616, 3053}),
                  "map row numbers and grid origins separately on each monitor");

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
        checks.Expect(WriteRecoveryRecord(journal, restored, previousExplorer), "keep a usable checkpoint after successful restore");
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
        const DesktopIconView iconView{FVM_ICON, 48, true};
        RememberVerifiedLayout(key, complete, previousExplorer, iconView);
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
                          s_startupRecovery.restartLayout.record.positions.size() == 2 &&
                          s_startupRecovery.restartLayout.view == iconView,
                      "a fresh capture starts recovery for the specific replacement Explorer");
        const RecoveryRecord& backup = s_startupRecovery.restartLayout.record;
        checks.Expect(HasSameIcons(backup, {{name, 1}, {shellIcon, 1}}) &&
                          !HasSameIcons(backup, {{name, 2}, {shellIcon, 1}}) &&
                          !HasSameIcons(backup, {{name, 1}, {L"new shortcut", 1}}) &&
                          !HasSameIcons(backup, {{name, 1}}) && HasOnlyRecordedIcons(backup, {{name, 1}}),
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

        RememberVerifiedLayout(key, complete, previousExplorer);
        RecoverAfterExplorerRestart(s_session, newExplorer, GetTickCount64());
        ForgetLayoutWhileOnDesktop(newExplorer);
        checks.Expect(!s_startupRecovery.timer && s_recoveryTouchedExplorer == newExplorer,
                      "desktop input cancels active recovery before another fullscreen session");
        s_recoveryTouchedExplorer = 0;

        checks.Expect(WriteRecovery(journal, key, complete) && StartLayoutRecovery(s_session, false),
                      "start a pending restore with an unavailable desktop");
        PollStartupRecovery(s_startupRecovery.started + kStartupRecoveryMs);
        checks.Expect(!s_startupRecovery.timer && ReadRecovery(journal, restored) && restored.Pending(),
                      "an expired restore can still leave a pending layout on disk");
        ForgetLayoutWhileOnDesktop(newExplorer);
        desktopQueries = 0;
        checks.Expect(s_recoveryTouchedExplorer == newExplorer && !ReadRecovery(journal, restored) &&
                          RecoverLayout(s_session, false, true) && desktopQueries == 0,
                      "a desktop drag after expiry invalidates the pending disk layout");
        s_recoveryTouchedExplorer = 0;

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

        // Fullscreen starting before Explorer restart recovery completes must preserve the pre-crash layout.
        DeleteFileW(journal.c_str());
        RememberVerifiedLayout(key, complete, previousExplorer, iconView);
        RecoverAfterExplorerRestart(s_session, newExplorer, GetTickCount64());
        checks.Expect(s_startupRecovery.timer && s_verifiedLayout.record.positions.empty(),
                      "restart recovery takes ownership of the verified layout while waiting");
        const DWORD firstCheck = s_startupRecovery.started + kExplorerSettleMs;
        PollStartupRecovery(firstCheck);
        checks.Expect(s_startupRecovery.timer && s_startupRecovery.checked == firstCheck,
                      "the first check keeps the original layout until the settling period ends");
        ++s_session;
        PollStartupRecovery(firstCheck + 200);
        checks.Expect(!s_startupRecovery.timer && s_verifiedLayout.record.explorer == previousExplorer &&
                          s_verifiedLayout.record.positions.size() == 2,
                      "an interrupting fullscreen session keeps the original layout after an early check");
        s_snapshot = true;
        Save(s_session);
        restored = {};
        checks.Expect(s_deferredRestore == DeferredRestore::PendingLayout && s_recoveryWritten &&
                          ReadRecovery(journal, restored) &&
                          restored.Pending() && restored.explorer == previousExplorer && restored.positions.size() == 2 &&
                          restored.restartView && *restored.restartView == iconView,
                      "deferred restart recovery retains the source Explorer, view and all positions on disk");
        desktopQueries = 0;
        checks.Expect(!RecoverLayout(s_session, false, false) && desktopQueries == 0,
                      "disk restart recovery waits for the replacement taskbar before opening the desktop");
        trayReady = true;
        const ULONGLONG liveExplorer = ExplorerStarted(kTray);
        checks.Expect(liveExplorer && liveExplorer != restored.explorer &&
                          !RecoverLayout(s_session, false, false) && desktopQueries == 1,
                      "disk restart recovery resumes against the live Explorer");
        checks.Expect(restored.restartView && WriteRecoveryRecord(journal, restored, liveExplorer, &*restored.restartView),
                      "write a restart record belonging to the still-running Explorer");
        desktopQueries = 0;
        checks.Expect(!RecoverLayout(s_session, false, false) && desktopQueries == 0,
                      "disk restart recovery never replays a record into its source Explorer");
        checks.Expect(restored.restartView && WriteRecoveryRecord(journal, restored, previousExplorer, &*restored.restartView),
                      "restore the deferred restart fixture");
        DesktopIcons_ConfigureRestartRecovery(false);
        checks.Expect(RecoverLayout(s_session, false, false) && desktopQueries == 0,
                      "disabling restart recovery also blocks deferred restart records");
        DesktopIcons_ConfigureRestartRecovery(true);
        trayReady = false;
        RestoreDesktop(s_session);
        checks.Expect(s_startupRecovery.timer && !s_startupRecovery.includeCheckpoint &&
                          s_deferredRestore == DeferredRestore::None,
                      "leaving fullscreen resumes the deferred restart recovery");
        StopStartupRecovery();
        s_verifiedLayout = {};

        const std::wstring normalSettings = settingsDirectory;
        settingsDirectory += L"\\missing";
        RememberVerifiedLayout(key, complete, previousExplorer, iconView);
        checks.Expect(DeferRestartLayout(s_session) && s_deferredRestore == DeferredRestore::InMemoryRestart,
                      "a failed disk write preserves the verified in-memory restart layout");
        settingsDirectory = normalSettings;
        trayReady = true;
        RestoreDesktop(s_session);
        checks.Expect(s_startupRecovery.timer && s_startupRecovery.replacementExplorer == liveExplorer &&
                          s_startupRecovery.restartLayout.record.explorer == previousExplorer,
                      "resuming the in-memory layout keeps the replacement Explorer checks");
        trayReady = false;
        StopStartupRecovery();

        checks.Expect(WriteRecoveryRecord(journal, restored, previousExplorer) && StartLayoutRecovery(s_session, true),
                      "start the deferred-disk-checkpoint scenario");
        ++s_session;
        PollStartupRecovery(GetTickCount());
        s_snapshot = true;
        Save(s_session);
        checks.Expect(s_deferredRestore == DeferredRestore::Checkpoint &&
                          ReadRecovery(journal, restored) && restored.explorer == previousExplorer,
                      "an unavailable desktop preserves a startup checkpoint and its original Explorer identity");
        RestoreDesktop(s_session);
        checks.Expect(s_startupRecovery.timer && s_startupRecovery.includeCheckpoint,
                      "leaving fullscreen resumes the interrupted startup checkpoint check");
        StopStartupRecovery();
        DeleteFileW(journal.c_str());

        const std::vector<IconPos> fresh{{nullptr, {215, 10}, name}, {nullptr, {560, 230}, shellIcon}};
        checks.Expect(WriteRecovery(journal, key, fresh), "write positions captured before a slow screenshot");
        RememberVerifiedLayout(key, complete, previousExplorer, iconView);
        s_icons = fresh;
        s_savedList = kIcons;
        s_recoveryKey = key;
        s_recoveryWritten = true;
        s_snapshot = true;
        s_discardFrom = s_session;
        FinishLayoutCapture(s_session, true, false);
        checks.Expect(s_snapshot && s_recoveryWritten && s_deferredRestore == DeferredRestore::None &&
                          !s_icons.empty() && PositionMatches(s_icons.front().pt, fresh.front().pt) &&
                          ReadRecovery(journal, restored) && restored.positions.count(name) &&
                          PositionMatches(restored.positions.at(name), fresh.front().pt),
                      "a screenshot timeout retains the layout already captured for this session");
        s_discardFrom = 0;
        Clear();
        DeleteFileW(journal.c_str());

        // Mid-restore Explorer loss must report listLost rather than mistaking it for a display-config change.
        s_icons = {{nullptr, {16, 20}, name}};
        s_savedList = kIcons;
        listAvailable = false;
        bool pressedDuringRestore = false;
        bool listLost = false;
        checks.Expect(!RestoreWhenSettled(s_session, pressedDuringRestore, listLost) && listLost,
                      "RestoreWhenSettled detects a destroyed desktop list window during Explorer restart");
        s_icons.clear();

        // A failed Save without any pending backup clears s_snapshot so later sessions don't rehide an empty snapshot.
        s_snapshot = true;
        Save(s_session);
        checks.Expect(!s_snapshot && s_deferredRestore == DeferredRestore::None,
                      "a failed Save without backup resets the empty snapshot flag");

        s_session = 5;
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
