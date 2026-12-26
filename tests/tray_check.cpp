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
    s_apps = std::move(apps);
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
