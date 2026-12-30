#include "checks.h"
#include "../src/common.h"

#include <filesystem>
#include <map>

namespace {

const HWND kFirst = reinterpret_cast<HWND>(0x1011);
const HWND kSecond = reinterpret_cast<HWND>(0x1012);
const HWND kMenu = reinterpret_cast<HWND>(0x1013);
const GUID kGuid{0x15f627e8, 0x1e43, 0x47db, {0x9b, 0x87, 0xdb, 0x60, 0x9b, 0xe4, 0xa3, 0x41}};
const HMONITOR kPrimary = reinterpret_cast<HMONITOR>(0x1021);
const HMONITOR kSecondary = reinterpret_cast<HMONITOR>(0x1022);
constexpr RECT kSecondaryWork{-2560, -200, 0, 1350};
constexpr RECT kChevron{160, 480, 200, 520};
constexpr RECT kFirstRect{210, 380, 250, 420};
constexpr RECT kSecondRect{255, 380, 295, 420};
std::map<HWND, RECT> iconRects;
DWORD firstPid = 111;
RECT menuFrame;
int menuMoves;
POINT trayCursor{};
int cursorReturns = 0;
bool moveDuringClick = false;
std::vector<std::vector<INPUT>> inputBatches;
std::vector<UINT> sendCounts;
HWND notifiedWindow = nullptr;
UINT notifiedMessage = 0;
LPARAM notifiedDetail = 0;

int WINAPI TrayMetric(int metric) {
    switch (metric) {
        case SM_XVIRTUALSCREEN: return -2560;
        case SM_YVIRTUALSCREEN: return -200;
        case SM_CXVIRTUALSCREEN: return 4480;
        case SM_CYVIRTUALSCREEN: return 1550;
        default: return 0;
    }
}

UINT WINAPI RecordTrayInput(UINT count, LPINPUT inputs, int size) {
    if (size != sizeof(INPUT)) return 0;
    const size_t batch = inputBatches.size();
    inputBatches.emplace_back(inputs, inputs + count);
    const UINT accepted = batch < sendCounts.size() ? std::min(count, sendCounts[batch]) : count;
    for (UINT i = 0; i < accepted; ++i) {
        if (!(inputs[i].mi.dwFlags & MOUSEEVENTF_MOVE)) continue;
        trayCursor = {-2560 + inputs[i].mi.dx * 4480 / 65536, -200 + inputs[i].mi.dy * 1550 / 65536};
    }
    return accepted;
}

BOOL WINAPI ReadTrayCursor(LPPOINT point) {
    *point = trayCursor;
    return TRUE;
}

BOOL WINAPI SetTrayCursor(int x, int y) {
    trayCursor = {x, y};
    ++cursorReturns;
    return TRUE;
}

BOOL WINAPI RecordTrayMessage(HWND hwnd, UINT message, WPARAM, LPARAM detail) {
    notifiedWindow = hwnd;
    notifiedMessage = message;
    notifiedDetail = detail;
    return TRUE;
}

HRESULT WINAPI IconRect(const NOTIFYICONIDENTIFIER* id, RECT* rect) {
    if (id->cbSize != sizeof(*id)) return E_INVALIDARG;
    if (IsEqualGUID(kGuid, id->guidItem)) {
        *rect = kSecondRect;
        return S_FALSE;  // 实机上 S_FALSE 也可能附带有效的坐标。
    }
    auto found = iconRects.find(id->hWnd);
    if (id->uID != 3 || found == iconRects.end()) return E_FAIL;
    *rect = found->second;
    return S_OK;
}

DWORD WINAPI WindowPid(HWND hwnd, LPDWORD pid) {
    DWORD owner = hwnd == kFirst ? firstPid : hwnd == kSecond ? 222 : 0;
    if (pid) *pid = owner;
    return owner != 0;
}

HMONITOR WINAPI MonitorAt(POINT pt, DWORD) { return pt.x < 0 ? kSecondary : kPrimary; }

BOOL WINAPI MonitorInfo(HMONITOR monitor, LPMONITORINFO info) {
    if (monitor != kPrimary && monitor != kSecondary) return FALSE;
    info->rcMonitor = info->rcWork = monitor == kSecondary ? kSecondaryWork : RECT{0, 0, 1920, 1040};
    return TRUE;
}

BOOL WINAPI MenuVisible(HWND hwnd) { return hwnd == kMenu; }

BOOL WINAPI MenuRect(HWND hwnd, LPRECT rect) {
    if (!MenuVisible(hwnd)) return FALSE;
    *rect = menuFrame;
    return TRUE;
}

BOOL WINAPI MoveMenu(HWND hwnd, HWND, int x, int y, int, int, UINT) {
    if (!MenuVisible(hwnd)) return FALSE;
    ++menuMoves;
    // 100% 屏幕上的菜单进入 150% 屏幕后重新测量大小。
    menuFrame = {x, y, x + 360, y + 270};
    return TRUE;
}

void WINAPI SkipWait(DWORD ms) {
    if (ms == 150 && moveDuringClick) trayCursor = {-900, 810};
}

}  // namespace

#define Shell_NotifyIconGetRect IconRect
#define GetWindowThreadProcessId WindowPid
#define MonitorFromPoint MonitorAt
#define GetMonitorInfoW MonitorInfo
#define IsWindowVisible MenuVisible
#define GetWindowRect MenuRect
#define SetWindowPos MoveMenu
#define Sleep SkipWait
#define GetSystemMetrics TrayMetric
#define SendInput RecordTrayInput
#define GetCursorPos ReadTrayCursor
#define SetCursorPos SetTrayCursor
#define PostMessageW RecordTrayMessage
#include "../src/tray.cpp"
#undef PostMessageW
#undef SetCursorPos
#undef GetCursorPos
#undef SendInput
#undef GetSystemMetrics
#undef Sleep
#undef SetWindowPos
#undef GetWindowRect
#undef IsWindowVisible
#undef GetMonitorInfoW
#undef MonitorFromPoint
#undef GetWindowThreadProcessId
#undef Shell_NotifyIconGetRect

using namespace app;

void CheckTrayCursor(Checks& checks) {
    const POINT from{-1200, 645}, target{224, 400};
    trayCursor = from;
    const bool clicked = SendClick(target, true, &from);
    checks.Expect(clicked && inputBatches.size() == 1 && trayCursor.x == from.x && trayCursor.y == from.y,
                  "right click and cursor restore are sent in one batch across monitors");
    if (inputBatches.size() == 1 && inputBatches[0].size() == 4) {
        const auto& batch = inputBatches[0];
        checks.Expect(batch[1].mi.dwFlags == MOUSEEVENTF_RIGHTDOWN && batch[2].mi.dwFlags == MOUSEEVENTF_RIGHTUP &&
                          std::all_of(batch.begin(), batch.end(), [](const INPUT& event) {
                              return event.mi.dwExtraInfo == kHookInputMarker;
                          }),
                      "the right down, right up and movement bypass the application's hotkey hook");
    }

    inputBatches.clear();
    sendCounts = {3, 0};
    checks.Expect(SendClick(target, true, &from) && trayCursor.x == target.x && trayCursor.y == target.y,
                  "the fixture reproduces a delivered click with a lost final cursor event");
    TrayCursorReturn cursor{from, target, GetTickCount64() + 1000};
    cursor.Check();
    checks.Expect(cursorReturns == 1 && trayCursor.x == from.x && trayCursor.y == from.y,
                  "a missed cursor return is corrected while the cursor is still at the system tray icon");
    trayCursor = target;
    cursor.Check();
    checks.Expect(cursorReturns == 2, "a delayed cursor move during menu creation is also corrected");
    trayCursor = {-900, 810};
    cursor.Check();
    trayCursor = target;
    cursor.Check();
    checks.Expect(cursorReturns == 2, "the guard stops once the user moves elsewhere");

    inputBatches.clear();
    sendCounts.clear();
    trayCursor = from;
    Button button;
    button.rect = {target.x - 5, target.y - 5, target.x + 5, target.y + 5};
    checks.Expect(ClickAt(button, Job{}) && NearCursorPoint(trayCursor, from),
                  "left click restores a cursor that is still at the tray icon");
    moveDuringClick = true;
    checks.Expect(ClickAt(button, Job{}) && NearCursorPoint(trayCursor, {-900, 810}),
                  "left click respects user movement while the tray app is opening");
    moveDuringClick = false;

    s_clickSerial = 5;
    s_hideOwed = true;
    s_veiled.push_back({nullptr, false, 0, 255, 0});
    checks.Expect(!Tray_IsCurrentCleanup(4) && Tray_IsCurrentCleanup(5), "only the latest click may hide the taskbar again");
    UnveilAll(4);
    checks.Expect(AnyVeiled() && s_hideOwed, "an older click leaves the new click's veil and pending hide intact");
    UnveilAll(5);
    checks.Expect(!AnyVeiled() && !s_hideOwed, "the latest click restores the veil and clears the pending hide");

    Job ownMenu;
    g_mainWnd = kFirst;
    ownMenu.right = true;
    ownMenu.app.iconId.hWnd = g_mainWnd;
    ownMenu.app.iconId.uID = 1;
    const auto batches = inputBatches.size();
    checks.Expect(RunJob(ownMenu) && notifiedWindow == kFirst && notifiedMessage == WM_APP_TRAY &&
                      LOWORD(notifiedDetail) == WM_RBUTTONUP && inputBatches.size() == batches,
                  "TaskbarPopup's own menu is opened without any synthetic mouse input");
    g_mainWnd = nullptr;

    s_iconCache[L"sample"] = CachedIcon{};
    s_exeIconCache[L"sample"] = nullptr;
    s_apps.emplace_back();
    s_veiled.push_back({nullptr, false, 0, 255, 0});
    Tray_Stop();
    Tray_Refresh();
    checks.Expect(!s_loading && !s_loadThread && s_apps.empty() && s_iconCache.empty() && s_exeIconCache.empty() && !AnyVeiled(),
                  "shutdown releases veils and idle scan caches and blocks late refreshes");
}

void SetTrayFixture(std::vector<TrayApp> apps) {
    std::lock_guard<std::mutex> guard(s_lock);
    PublishTray(std::move(apps));
}

void CheckTrayHide(Checks& checks) {
    namespace fs = std::filesystem;
    const fs::path data = fs::temp_directory_path() /
                          (L"TaskbarPopup-hide-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    if (!fs::create_directory(data) || !SetEnvironmentVariableW(L"APPDATA", data.c_str())) {
        checks.Expect(false, "create an isolated settings directory for drag-to-hide");
        return;
    }
    TrayApp first;
    first.exe = L"C:\\Apps\\QQ.exe";
    first.iconId = {sizeof(NOTIFYICONIDENTIFIER), kFirst, 3, {}};
    first.ownerPid = 111;
    first.ownerStart = 1000;
    first.trayRecord = L"10001";
    TrayApp second = first;
    second.iconId.hWnd = kSecond;
    second.ownerPid = 222;
    second.ownerStart = 2000;
    TrayApp other;
    other.exe = L"C:\\Apps\\v2rayN.exe";
    SetTrayFixture({first, second, other});
    SaveSettings();
    checks.Expect(Tray_HideIcon(first) && !Tray_HideIcon(first), "a hide action is recorded once per icon");
    auto shown = Tray_Hidden();
    checks.Expect(shown.size() == 2 && Tray_SameIcon(shown[0], second) && shown[1].exe == other.exe,
                  "only the dragged QQ instance is hidden");
    checks.Expect(s_apps.size() == 3, "dragging does not alter the system tray snapshot");
    checks.Expect(Tray_HideIcon(second) && Tray_Hidden().size() == 1, "two icons can be hidden in sequence");
    g_settings = Settings{};
    LoadSettings();
    shown = Tray_Hidden();
    checks.Expect(shown.size() == 1 && shown[0].exe == other.exe && g_settings.hiddenTrayIcons.size() == 2,
                  "restarting TaskbarPopup reloads both hides from the profile");
    auto last = Tray_UndoHide();
    shown = Tray_Hidden();
    checks.Expect(last && Tray_SameIcon(*last, second) && shown.size() == 2 && Tray_SameIcon(shown[0], second),
                  "undo restores the latest instance");
    auto original = Tray_UndoHide();
    checks.Expect(original && Tray_SameIcon(*original, first) && Tray_Hidden().size() == 3 && !Tray_UndoHide(),
                  "second undo restores the first instance and exhausts the history");
    g_settings = Settings{};
    LoadSettings();
    checks.Expect(g_settings.hiddenTrayIcons.empty(), "undo is saved to disk");

    checks.Expect(Tray_HideIcon(first), "save an individual hide for two icons sharing a Win11 record");
    TrayApp reused = first;
    ++reused.ownerStart;
    SetTrayFixture({reused, second});
    checks.Expect(Tray_Hidden().size() == 2, "a reused handle cannot inherit an ambiguous hide");
    auto offlineUndo = Tray_UndoHide();
    checks.Expect(offlineUndo && offlineUndo->exe.empty() && g_settings.hiddenTrayIcons.empty(),
                  "an offline icon can still be removed from the persistent hide history");

    SetTrayFixture({first});
    checks.Expect(Tray_HideIcon(first), "save a unique Win11 tray record");
    reused.iconId.hWnd = reinterpret_cast<HWND>(0x1032);
    SetTrayFixture({reused});
    checks.Expect(Tray_Hidden().empty(), "a unique Win11 record stays hidden after the originating app restarts");
    SetTrayFixture({reused, second});
    checks.Expect(Tray_Hidden().size() == 2, "a newly ambiguous record is never applied to a different live icon");
    Tray_UndoHide();

    TrayApp byGuid = other;
    byGuid.exe = L"C:\\应用;Tools\\tool.exe";
    byGuid.iconId = {sizeof(NOTIFYICONIDENTIFIER), nullptr, 0, kGuid};
    SetTrayFixture({byGuid});
    checks.Expect(Tray_HideIcon(byGuid), "save a GUID icon with Unicode and a semicolon in its path");
    g_settings = Settings{};
    LoadSettings();
    checks.Expect(Tray_Hidden().empty() && s_apps.size() == 1, "reload GUID hide without affecting native discovery");
    Tray_UndoHide();
    SetTrayFixture({});
    CheckTrayDrag(checks);
    fs::remove(SettingsFile());
    fs::remove(SettingsDir());
    fs::remove(data);
}

void CheckTrayManagement(Checks& checks) {
    namespace fs = std::filesystem;
    const auto data = fs::temp_directory_path() / (L"TaskbarPopup-manager-" + std::to_wstring(GetCurrentProcessId()) +
                                                   L"-" + std::to_wstring(GetTickCount64()));
    if (!fs::create_directory(data) || !SetEnvironmentVariableW(L"APPDATA", data.c_str())) {
        checks.Expect(false, "isolate the tray manager fixture");
        return;
    }
    TrayApp first;
    first.exe = L"C:\\应用;Tools\\QQ.exe";
    first.iconId = {sizeof(NOTIFYICONIDENTIFIER), kFirst, 3, {}};
    first.ownerPid = 101;
    first.ownerStart = 301;
    first.trayRecord = L"123";
    TrayApp second = first;
    second.iconId.hWnd = kSecond;
    second.ownerPid = 102;
    second.ownerStart = 302;
    TrayApp third;
    third.exe = L"C:\\Test\\Music.exe";
    third.iconId = {sizeof(NOTIFYICONIDENTIFIER), nullptr, 0, kGuid};
    TrayApp promoted = third;
    promoted.promoted = true;
    SetTrayFixture({first});
    SaveSettings();
    const auto solo = Tray_Entries().at(0);
    checks.Expect(Tray_SetPinned(solo, true) && Tray_SaveRule(solo, {L"", L"account A", L"work", false, false}) &&
                      Tray_HideIcon(first), "configure account A while its registration is unique");
    SetTrayFixture({first, second});
    checks.Expect(Tray_Hidden().size() == 1 && Tray_SameIcon(Tray_Hidden().front(), second),
                  "account A retains its own settings when account B opens");
    SetTrayFixture({second});
    const auto remaining = Tray_Entries().at(0);
    checks.Expect(!remaining.offline && !remaining.hidden && !remaining.pinned && remaining.rule < 0,
                  "account B cannot inherit A's hide, pin or rule when A closes");
    Tray_Reset();
    SetTrayFixture({second});
    checks.Expect(Tray_Hidden().size() == 1 && !Tray_Entries().front().pinned && Tray_Entries().front().rule < 0,
                  "Explorer restart cannot make a surviving shared icon inherit account A's settings");
    SetTrayFixture({first, second});
    checks.Expect(Tray_SetPinned(solo, true) && g_settings.trayOrder.size() == 1 &&
                      g_settings.trayOrder.front().rfind(L"+<", 0) == 0,
                  "a stale single-account snapshot cannot create a new shared pin");
    SetTrayFixture({});
    g_settings = Settings{};
    SetTrayFixture({first, second, third, promoted});
    SaveSettings();
    const auto entries = Tray_Entries();
    checks.Expect(entries.size() == 3 && entries[0].key != entries[1].key, "manage separate instances of the same app");
    if (entries.size() != 3) return;
    checks.Expect(Tray_Reorder(second, first) && Tray_SameIcon(Tray_Hidden().front(), second),
                  "reorder two instances without affecting promoted icons");
    checks.Expect(Tray_SetPinned(entries[2], true) && Tray_SameIcon(Tray_Hidden().front(), third),
                  "pinned items lead the custom order");
    checks.Expect(!Tray_Reorder(third, first), "dragging does not change pin status");
    g_settings.trayPinnedOnly = true;
    g_settings.trayColumns = 3;
    g_settings.previewDelayMs = 650;
    g_settings.groupWindows = false;
    g_settings.rankByUsage = false;
    SaveSettings();
    g_settings = Settings{};
    LoadSettings();
    const auto pinned = Tray_Hidden();
    checks.Expect(pinned.size() == 1 && Tray_SameIcon(pinned[0], third) && g_settings.trayColumns == 3 &&
                  g_settings.previewDelayMs == 650 && !g_settings.groupWindows && !g_settings.rankByUsage,
                  "pin filter and window preferences survive a restart");
    g_settings.trayPinnedOnly = false;
    auto shown = Tray_Hidden();
    checks.Expect(shown.size() == 3 && Tray_SameIcon(shown[1], second), "custom order survives a restart");
    checks.Expect(Tray_HideIcon(first) && Tray_HideIcon(second), "hide both instances");
    for (const auto& e : Tray_Entries())
        if (Tray_SameIcon(e.app, first)) checks.Expect(Tray_Restore(e), "restore an older hide out of order");
    shown = Tray_Hidden();
    checks.Expect(shown.size() == 2 && Tray_SameIcon(shown[1], first), "only the selected instance returns");
    SetTrayFixture({});
    const auto offline = Tray_Entries();
    checks.Expect(offline.size() == 2, "offline hidden and pinned entries stay manageable");
    for (const auto& e : offline)
        checks.Expect(e.offline && (e.pinned ? Tray_SetPinned(e, false) : Tray_Restore(e)), "clear offline state");
    SetTrayFixture({first, second, third});
    checks.Expect(Tray_Hidden().size() == 3 && g_settings.hiddenTrayIcons.empty(), "all three return after restoring");
    SetTrayFixture({second});
    checks.Expect(!Tray_HideIcon(first) && !Tray_SetPinned(entries[0], true) && Tray_Hidden().size() == 1,
                  "a stale snapshot cannot target the remaining account after the other process exits");
    TrayApp fourth = third;
    fourth.exe = L"C:\\Test\\Other.exe";
    ++fourth.iconId.guidItem.Data1;
    g_settings = Settings{};
    SaveSettings();
    SetTrayFixture({first, second, third, fourth});
    const auto both = Tray_Entries();
    checks.Expect(Tray_SetPinned(both.at(0), true), "pin account A only");
    const auto accountKey = L"+" + both.at(0).key;
    SetTrayFixture({second, third, fourth});
    g_settings.trayPinnedOnly = true;
    checks.Expect(Tray_Hidden().empty(), "control: B alone is not pinned");
    g_settings.trayPinnedOnly = false;
    SetTrayFixture({first, third, fourth});
    checks.Expect(Tray_Reorder(fourth, third), "reorder two unrelated apps");
    g_settings = Settings{};
    LoadSettings();
    checks.Expect(!g_settings.trayOrder.empty() && g_settings.trayOrder.front() == accountKey,
                  "reordering preserves the saved instance key on disk");
    SetTrayFixture({second, third, fourth});
    g_settings.trayPinnedOnly = true;
    checks.Expect(Tray_Hidden().empty(), "an unrelated reorder cannot transfer account A's pin to B");
    SetTrayFixture({first, third, fourth});
    checks.Expect(Tray_SetPinned(both.at(2), true) && Tray_Reorder(third, first),
                  "reorder the instance pin within the pinned group");
    SetTrayFixture({second, third, fourth});
    shown = Tray_Hidden();
    checks.Expect(shown.size() == 1 && Tray_SameIcon(shown.front(), third),
                  "moving the pin itself also preserves its per-account scope");
    g_settings = Settings{};
    SaveSettings();
    SetTrayFixture({third, fourth, first, second});
    const auto all = Tray_Entries();
    checks.Expect(Tray_SetPinned(all.at(0), true) && Tray_SetPinned(all.at(1), true), "pin two GUID apps");
    checks.Expect(Tray_SameIcon(Tray_Hidden().front(), third), "order starts with Music");
    SetTrayFixture({fourth, first, second});
    checks.Expect(Tray_Reorder(second, first), "reorder two unpinned icons while Music is offline");
    SetTrayFixture({third, fourth, first, second});
    checks.Expect(Tray_SameIcon(Tray_Hidden().front(), third), "order still starts with Music after it returns");
    TrayApp fifth = fourth;
    ++fifth.iconId.guidItem.Data1;
    SetTrayFixture({third, fourth, fifth, first, second});
    const auto withFifth = Tray_Entries();
    checks.Expect(Tray_SameIcon(withFifth.back().app, fifth) && Tray_SetPinned(withFifth.back(), true),
                  "pin a third GUID icon");
    SetTrayFixture({third, fifth, first, second});
    checks.Expect(Tray_Reorder(fifth, third), "reorder pins around an offline middle icon");
    g_settings = Settings{};
    LoadSettings();
    SetTrayFixture({third, fourth, fifth, first, second});
    shown = Tray_Hidden();
    checks.Expect(shown.size() == 5 && Tray_SameIcon(shown[0], fifth) && Tray_SameIcon(shown[1], fourth) &&
                  Tray_SameIcon(shown[2], third) && Tray_SameIcon(shown[3], second) && Tray_SameIcon(shown[4], first),
                  "the offline slot and the unpinned order both survive a reorder and restart");
    g_settings = Settings{};
    g_settings.extra.foldDays = 1;
    SaveSettings();
    SetTrayFixture({first, second, third, fourth});
    const auto original = Tray_Entries();
    checks.Expect(Tray_SaveRule(original.at(0), {L"", L"QQ 工作", L"聊天", true, true}) &&
                  Tray_Reorder(second, first), "move the second account to the group without copying its label");
    g_settings = Settings{};
    LoadSettings();
    const auto grouped = Tray_Hidden();
    checks.Expect(grouped.size() == 4 && grouped[2].label == L"QQ 工作" && grouped[3].label.empty() &&
                  grouped[2].group == L"聊天" && grouped[3].group == L"聊天", "group and account names round trip");
    SetTrayFixture({second, third, fourth});
    const auto single = Tray_Hidden();
    checks.Expect(single.size() == 3 && single.back().label.empty() && single.back().group == L"聊天",
                  "shared registration cannot transfer the first account's name");
    SetTrayFixture({first, second, third, fourth});
    checks.Expect(Tray_SetPinned(original.at(2), true), "pinning also prevents automatic folding");
    for (const auto& entry : original) s_lastUse[TrayKey(entry.key)] = TrayTime() - 90000;
    shown = Tray_Hidden();
    checks.Expect(shown.size() == 2 && Tray_SameIcon(shown[0], third) && Tray_SameIcon(shown[1], first),
                  "only pinned and never-fold icons survive inactivity");
    Tray_Used(second);
    Tray_Flush();
    s_lastUse.clear();
    s_seenLoaded = false;
    shown = Tray_Hidden();
    checks.Expect(shown.size() == 3 && Tray_SameIcon(shown.back(), second), "unfold survives a reload");
    checks.Expect(Tray_HideIcon(fourth), "hide the inactive icon from settings");
    const auto hiddenEntries = Tray_Entries();
    const auto hidden = std::find_if(hiddenEntries.begin(), hiddenEntries.end(), [](const auto& row) { return row.hidden; });
    checks.Expect(hidden != hiddenEntries.end() && Tray_Restore(*hidden) && Tray_Hidden().size() == 4,
                  "explicitly restoring an inactive icon also unfolds it");
    s_lastUse[TrayKey(original.at(3).key)] = TrayTime() - 90000;
    checks.Expect(Tray_HideIcon(fourth) && Tray_UndoHide() && Tray_Hidden().size() == 4,
                  "undo hide does not leave the restored icon folded");
    Tray_Changed();
    const auto baseline = s_states;
    s_lastAlert = GetTickCount64();
    first.name = L"QQ < 1";
    SetTrayFixture({first, second, third, fourth});
    Tray_Changed();
    checks.Expect(baseline.size() == 1 && baseline != s_states, "only opted-in icons are monitored");
    const auto epoch = s_epoch;
    Tray_Reset();
    checks.Expect(s_apps.empty() && s_states.empty() && s_epoch != epoch && !s_lastScan,
                  "Explorer restart invalidates icons and discards old notification baselines");
    SetTrayFixture({});
    fs::remove(SettingsFile());
    fs::remove(SettingsDir());
    fs::remove(data);
}

void CheckTrayIcons(Checks& checks) {
    TrayApp record;
    record.exe = L"C:\\Apps\\QQ.exe";
    record.name = L"QQ";
    const std::vector<TrayOwner> owners{{kFirst, 111}, {kSecond, 222}};
    iconRects = {{kFirst, kChevron}, {kSecond, kChevron}};
    auto icons = RegisteredIcons(record, owners, 3);
    checks.Expect(icons.size() == 2, "same executable and UID register two separate icons");
    if (icons.size() != 2) return;
    checks.Expect(!SameIconId(icons[0], icons[1]) && SameIconId(icons[0], icons[0]), "only equal registrations are duplicates");
    const std::vector<Button> taskbar{{L"Show hidden icons", L"SystemTray.Chevron", L"", kChevron, {}}};
    checks.Expect(!BestMatch(taskbar, icons[0], true), "closed overflow position cannot activate the chevron as an app");

    iconRects = {{kFirst, kFirstRect}, {kSecond, kSecondRect}};
    std::vector<Button> overflow{{L"QQ", L"NotifyIcon", L"", kSecondRect, {}},
                                 {L"QQ", L"NotifyIcon", L"", kFirstRect, {}}};
    checks.Expect(BestMatch(overflow, icons[0], true) == &overflow[1], "first icon selects the first owner even if reordered");
    checks.Expect(BestMatch(overflow, icons[1], true) == &overflow[0], "second icon selects the second owner");
    bool ambiguous = false;
    checks.Expect(!BestMatch(overflow, record, true, true, &ambiguous) && ambiguous, "identical names cannot guess a target");
    ++firstPid;
    checks.Expect(!BestMatch(overflow, icons[0], true), "reused owner handle cannot take the old icon's click");
    iconRects.erase(kFirst);
    icons = RegisteredIcons(record, owners, 3);
    checks.Expect(icons.size() == 1 && BestMatch(overflow, icons.front(), true) == &overflow[0],
                  "removing the first icon preserves the second");

    record.iconId = {sizeof(NOTIFYICONIDENTIFIER), nullptr, 0, kGuid};
    auto guid = RegisteredIcons(record, {}, std::nullopt);
    checks.Expect(guid.size() == 1 && BestMatch(overflow, guid.front(), true) == &overflow[0], "GUID lookup still works");
}

void CheckTrayLegacySettings(Checks& checks) {
    namespace fs = std::filesystem;
    const fs::path data = fs::temp_directory_path() /
                          (L"TaskbarPopup-legacy-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    if (!fs::create_directory(data) || !SetEnvironmentVariableW(L"APPDATA", data.c_str())) {
        checks.Expect(false, "create an isolated settings directory");
        return;
    }
    fs::create_directory(SettingsDir());
    const auto file = SettingsFile();
    checks.Expect(WritePrivateProfileStringW(L"General", L"TrayStyle", L"1", file.c_str()) &&
                      WritePrivateProfileStringW(L"General", L"TrayFilter", L"1", file.c_str()) &&
                      WritePrivateProfileStringW(L"General", L"TrayApps", L"qq.exe", file.c_str()),
                  "write a legacy profile with app filtering enabled");
    LoadSettings();
    checks.Expect(g_settings.trayStyle == kTrayRow, "legacy tray arrangement is preserved");

    TrayApp first;
    first.exe = L"C:\\Apps\\QQ.exe";
    TrayApp second = first;
    second.ordinal = 2;
    TrayApp other;
    other.exe = L"C:\\Apps\\v2rayN.exe";
    TrayApp promoted;
    promoted.exe = L"C:\\Apps\\Visible.exe";
    promoted.promoted = true;
    s_apps = {first, second, other, promoted};
    const auto shown = Tray_Hidden();
    checks.Expect(shown.size() == 3 && shown[1].ordinal == 2 && shown.back().exe == other.exe,
                  "the old allowlist leaves all system-hidden icons visible in the mini bar");
    SaveSettings();
    wchar_t value[32]{};
    checks.Expect(GetPrivateProfileIntW(L"General", L"TrayFilter", 0, file.c_str()) == 0 &&
                      GetPrivateProfileStringW(L"General", L"TrayApps", nullptr, value, ARRAYSIZE(value), file.c_str()) == 0,
                  "saving settings cleans up old tray app filter keys");

    fs::remove(SettingsFile());
    fs::remove(SettingsDir());
    fs::remove(data);
}

void CheckTrayMenuDpi(Checks& checks) {
    menuFrame = {400, 650, 640, 830};
    menuMoves = 0;
    const TrayMenuAnchor anchor{{2, 1320}, kEdgeRight, kSecondary};
    checks.Expect(PlaceTrayMenu(kMenu, anchor), "menu relocation settles after a DPI-driven resize");
    const RECT expected{-360, 1080, 0, 1350};
    checks.Expect(menuMoves >= 2 && EqualRect(&menuFrame, &expected),
                  "menu stays in the triggering monitor's work area even if the anchor crosses its edge");
}
