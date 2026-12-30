#include "common.h"

#include <map>
#include <sstream>
#include <utility>

namespace app {
// 0–5 半屏/四角，6–8 三列，9–12 四列，13–14 互补的自定义两列。
RECT ZoneRect(RECT work, int zone) {
    const LONG width = work.right - work.left, height = work.bottom - work.top;
    if (width <= 0 || height <= 0 || zone < 0 || zone >= 15) return {};
    const auto cut = [](LONG start, LONG span, int i, int n) {
        return start + static_cast<LONG>(static_cast<LONGLONG>(span) * i / n);
    };
    if (zone >= 13) {
        LONG mid = cut(work.left, width, g_settings.extra.split, 100);
        if (zone == 13)
            work.right = mid;
        else
            work.left = mid;
    } else {
        const int n = zone >= 9 ? 4 : zone >= 6 ? 3 : 2;
        const int col = zone >= 9 ? zone - 9 : zone >= 6 ? zone - 6 : zone % 2;
        work.right = cut(work.left, width, col + 1, n);
        work.left = cut(work.left, width, col, n);
        if (zone >= 4 && zone < 6)
            work.top += height / 2;
        else if (zone == 2 || zone == 3)
            work.bottom = work.top + height / 2;
    }
    return work;
}

namespace {
HWND s_hint = nullptr, s_picker = nullptr;
int s_choice = -1;
std::map<HWND, DWORD> s_opacity;
constexpr wchar_t kOpacityProp[] = L"TaskbarPopup.ManagedAlpha";

RECT Cell(RECT bounds, int i) {
    LONG w = (bounds.right - bounds.left) / 5, h = (bounds.bottom - bounds.top) / 3;
    LONG x = bounds.left + w * (i % 5), y = bounds.top + h * (i / 5);
    return {x, y, x + w, y + h};
}

// 预览和放手时共用同一套命中规则。选择器的几何坐标始终相对目标屏工作区。
int ZoneAtPoint(RECT work, POINT pt, int band, bool picker, RECT& palette) {
    palette = {};
    if (IsRectEmpty(&work) || band <= 0) return -1;
    const int width = work.right - work.left, height = work.bottom - work.top;
    if (picker) {
        const int cell = std::min({band * 5, width / 5, (height - band) / 3});
        if (cell > 0) {
            const LONG x = work.left + (width - cell * 5) / 2;
            palette = {x, work.top + band, x + cell * 5, work.top + band + cell * 3};
            if (PtInRect(&palette, pt)) return (pt.y - palette.top) / cell * 5 + (pt.x - x) / cell;
        }
    }
    const bool left = pt.x < work.left + band, right = pt.x >= work.right - band;
    const bool top = pt.y < work.top + band, bottom = pt.y >= work.bottom - band;
    if (left || right) return (top ? 2 : bottom ? 4 : 0) + (right ? 1 : 0);
    if (top || bottom) {
        // 与 ZoneRect 的向下取整保持一致，奇数宽的工作区在分界点不会选错一列。
        for (int zone = 6; zone < 9; ++zone)
            if (pt.x < ZoneRect(work, zone).right) return zone;
    }
    return -1;
}

LRESULT CALLBACK PreviewProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        RECT bounds{};
        GetClientRect(hwnd, &bounds);
        HBRUSH blue = CreateSolidBrush(RGB(49, 149, 236)), bg = CreateSolidBrush(RGB(31, 36, 46));
        FillRect(dc, &bounds, hwnd == s_picker ? bg : blue);
        if (hwnd == s_picker) {
            for (int i = 0; i < 15; ++i) {
                RECT cell = Cell(bounds, i);
                if (i == s_choice) FillRect(dc, &cell, blue);
                InflateRect(&cell, -(cell.right - cell.left) / 7, -(cell.bottom - cell.top) / 6);
                FrameRect(dc, &cell, GetSysColorBrush(COLOR_WINDOW));
                RECT part = ZoneRect(cell, i);
                FillRect(dc, &part, i == s_choice ? GetSysColorBrush(COLOR_WINDOW) : blue);
            }
        }
        DeleteObject(blue);
        DeleteObject(bg);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void PreviewBox(HWND& hwnd, RECT r, BYTE opacity) {
    if (!hwnd) {
        WNDCLASSW wc{};
        wc.hInstance = g_instance;
        wc.lpfnWndProc = PreviewProc;
        wc.lpszClassName = L"TaskbarPopup.SnapPreview";
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
        hwnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT, wc.lpszClassName,
                               L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, g_instance, nullptr);
        if (!hwnd) return;
        SetLayeredWindowAttributes(hwnd, 0, opacity, LWA_ALPHA);
    }
    SetWindowPos(hwnd, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(hwnd, nullptr, FALSE);
}

using Id = unsigned long long;
Id PlacementKey(const std::wstring& value) {
    if (value.empty()) return 0;
    Id h = 14695981039346656037ULL;
    for (wchar_t c : ToLower(value)) h = (h ^ c) * 1099511628211ULL;
    return h;
}

struct Position {
    Id monitor = 0;
    RECT unit{};
    Id used = 0;
};
struct Live {
    DWORD pid;
    Id app;
};
struct Relocation {
    DWORD pid;
    Id monitor;
    RECT unit;
};
std::map<Id, Position> s_positions;
std::map<HWND, Live> s_known;
std::map<HWND, Relocation> s_relocated;  // 只在内存中保留，跨越拔插屏幕引起的重扫
bool s_initialized = false, s_dirty = false;
ULONGLONG s_nextSave = 0;

void LoadPositions() {
    SettingsFileGuard lock;
    wchar_t buffer[8192]{};
    GetPrivateProfileStringW(L"State", L"WindowPositions", L"", buffer, ARRAYSIZE(buffer), SettingsFile().c_str());
    std::wistringstream input(buffer);
    Id app;
    Position pos;
    RECT& r = pos.unit;
    while (s_positions.size() < 64 && input >> app >> pos.monitor >> r.left >> r.top >> r.right >> r.bottom >> pos.used)
        if (app && pos.monitor && r.left >= 0 && r.top >= 0 && r.right <= 10000 && r.bottom <= 10000 && !IsRectEmpty(&r))
            s_positions[app] = pos;
}

void SavePositions() {
    if (!s_dirty) return;
    std::wostringstream out;
    for (const auto& item : s_positions) {
        const auto& p = item.second;
        const auto& r = p.unit;
        out << item.first << L' ' << p.monitor << L' ' << r.left << L' ' << r.top << L' ' << r.right << L' ' << r.bottom
            << L' ' << p.used << L' ';
    }
    SettingsFileGuard lock;
    EnsureUnicodeIni();
    s_dirty = !WritePrivateProfileStringW(L"State", L"WindowPositions", out.str().c_str(), SettingsFile().c_str());
    s_nextSave = GetTickCount64() + 30000;
}

bool Usable(HWND hwnd) {
    return !IsZoomed(hwnd) && !IsIconic(hwnd) && !IsFullscreenApp(hwnd) &&
           (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_THICKFRAME);
}

void RestorePosition(HWND hwnd, const Position& pos) {
    if (GetAsyncKeyState(VK_LBUTTON) < 0) return;
    for (auto monitor : MonitorsInOrder()) {
        MONITORINFO info{sizeof(info)};
        if (PlacementKey(MonitorKey(monitor)) != pos.monitor || !GetMonitorInfoW(monitor, &info) ||
            IsRectEmpty(&info.rcWork))
            continue;
        RECT r = info.rcWork;
        const auto& u = pos.unit;
        const LONG w = r.right - r.left, h = r.bottom - r.top;
        const int x = MulDiv(w, u.left, 10000), y = MulDiv(h, u.top, 10000);
        const int width = MulDiv(w, u.right, 10000) - x, height = MulDiv(h, u.bottom, 10000) - y;
        if (width >= 96 && height >= 64)
            SetWindowPos(hwnd, nullptr, r.left + x, r.top + y, width, height,
                         SWP_ASYNCWINDOWPOS | SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER);
        return;
    }
}

void Remember(HWND hwnd, const Live& window) {
    if (!Usable(hwnd) || GetAsyncKeyState(VK_LBUTTON) < 0) return;
    RECT rect{};
    auto monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL);
    MONITORINFO info{sizeof(info)};
    if (!monitor || !GetMonitorInfoW(monitor, &info) || IsRectEmpty(&info.rcWork) || !GetWindowRect(hwnd, &rect)) return;
    RECT r = info.rcWork;
    const LONG w = r.right - r.left, h = r.bottom - r.top;
    RECT u{std::clamp(MulDiv(rect.left - r.left, 10000, w), 0, 10000),
           std::clamp(MulDiv(rect.top - r.top, 10000, h), 0, 10000),
           std::clamp(MulDiv(rect.right - r.left, 10000, w), 0, 10000),
           std::clamp(MulDiv(rect.bottom - r.top, 10000, h), 0, 10000)};
    const auto id = PlacementKey(MonitorKey(monitor));
    if (!id || IsRectEmpty(&u)) return;
    const auto app = window.app;
    const auto it = s_positions.find(app);
    if (it != s_positions.end() && it->second.monitor != id) {
        // 系统在拔屏时搬走窗口。即使原屏已接回，也要等这个窗口真正移动后再覆盖记录。
        const auto moved = s_relocated.find(hwnd);
        if (moved != s_relocated.end() && moved->second.pid == window.pid && moved->second.monitor == id) {
            if (EqualRect(&moved->second.unit, &u)) return;
        } else {
            const auto displays = MonitorsInOrder();
            if (std::none_of(displays.begin(), displays.end(), [&](HMONITOR screen) {
                    return PlacementKey(MonitorKey(screen)) == it->second.monitor;
                })) {
                s_relocated[hwnd] = {window.pid, id, u};
                return;
            }
        }
    }
    s_relocated.erase(hwnd);
    if (it != s_positions.end() && it->second.monitor == id && EqualRect(&it->second.unit, &u)) return;
    if (it == s_positions.end() && s_positions.size() >= 64) {
        s_positions.erase(std::min_element(s_positions.begin(), s_positions.end(),
                                           [](const auto& a, const auto& b) { return a.second.used < b.second.used; }));
    }
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    s_positions[app] = {id, u, (static_cast<Id>(time.dwHighDateTime) << 32) | time.dwLowDateTime};
    s_dirty = true;
}
}  // namespace

void HideSnapPreview() {
    if (s_hint) ShowWindow(s_hint, SW_HIDE);
    if (s_picker) ShowWindow(s_picker, SW_HIDE);
    s_choice = -1;
}

int SnapPreview(POINT pt, bool picker, HMONITOR& target) {
    target = MonitorFromPoint(pt, MONITOR_DEFAULTTONULL);
    MONITORINFO mi{sizeof(mi)};
    if (!target || !GetMonitorInfoW(target, &mi) || IsRectEmpty(&mi.rcWork)) {
        HideSnapPreview();
        return -1;
    }
    const auto r = mi.rcWork;
    const int band = std::max(8, static_cast<int>(12 * MonitorScale(target)));
    RECT palette{};
    const int zone = ZoneAtPoint(r, pt, band, picker, palette);
    s_choice = zone;
    if (zone >= 0)
        PreviewBox(s_hint, ZoneRect(r, zone), 75);
    else if (s_hint)
        ShowWindow(s_hint, SW_HIDE);
    if (picker && !IsRectEmpty(&palette))
        PreviewBox(s_picker, palette, 243);
    else if (s_picker)
        ShowWindow(s_picker, SW_HIDE);
    return zone;
}

bool ChangeWindowOpacity(HWND hwnd, BYTE alpha) {
    if (!g_mainWnd || !IsWindow(hwnd) || IsOwnProcess(hwnd)) return false;
    if (alpha != 255) {
        for (auto at = s_opacity.begin(); at != s_opacity.end();) {
            if (GetPropW(at->first, kOpacityProp) != g_mainWnd)
                at = s_opacity.erase(at);
            else
                ++at;
        }
    }
    DWORD pid = 0;
    if (!GetWindowThreadProcessId(hwnd, &pid) || !pid) return false;
    auto it = s_opacity.find(hwnd);
    bool ours = it != s_opacity.end() && it->second == pid && GetPropW(hwnd, kOpacityProp) == g_mainWnd;
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (!ours && (style & WS_EX_LAYERED)) return false;
    if (alpha == 255) {
        if (!ours) return true;
        SetLastError(0);
        if (!SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style & ~static_cast<LONG_PTR>(WS_EX_LAYERED)) && GetLastError())
            return false;
        RemovePropW(hwnd, kOpacityProp);
        s_opacity.erase(hwnd);
        RedrawWindow(hwnd, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE | RDW_ALLCHILDREN);
        return true;
    }
    if (!ours) {
        if (!SetPropW(hwnd, kOpacityProp, g_mainWnd)) return false;
        SetLastError(0);
        if (!SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style | WS_EX_LAYERED) && GetLastError()) {
            RemovePropW(hwnd, kOpacityProp);
            return false;
        }
        s_opacity[hwnd] = pid;
    }
    if (SetLayeredWindowAttributes(hwnd, 0, std::max<BYTE>(80, alpha), LWA_ALPHA)) return true;
    if (!ours) ChangeWindowOpacity(hwnd, 255);
    return false;
}

void WindowMemory_Reset() {
    SavePositions();
    s_known.clear();
    if (!g_settings.extra.remember) s_relocated.clear();
    s_initialized = false;
}

void WindowMemory_Update(bool flush) {
    if (flush) {
        SavePositions();
        return;
    }
    if (!g_settings.extra.remember) return;
    if (!s_initialized && !s_dirty) LoadPositions();
    std::vector<HWND> windows;
    const BOOL scanned = EnumWindows(
        [](HWND hwnd, LPARAM data) -> BOOL {
            if (IsTaskbarWindow(hwnd)) reinterpret_cast<std::vector<HWND>*>(data)->push_back(hwnd);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&windows));
    if (!scanned) return;  // 保留上次完整的窗口集合，避免下次把已有窗口当成新窗口。
    std::map<HWND, Live> live;
    for (HWND hwnd : windows) {
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        auto it = s_known.find(hwnd);
        if (pid && it != s_known.end() && it->second.pid == pid) live.emplace(*it);
    }
    for (HWND hwnd : windows) {
        if (live.count(hwnd)) continue;
        DWORD pid = 0;
        if (!GetWindowThreadProcessId(hwnd, &pid) || !pid) continue;
        const Id app = PlacementKey(GetProcessPath(AppWindowTarget(hwnd)));
        if (!app) continue;
        const auto at = s_positions.find(app);
        // 只在新窗口出现时检查同一程序的其它窗口，启动画面不能占用恢复机会。
        if (s_initialized && at != s_positions.end() && Usable(hwnd) &&
            std::none_of(live.begin(), live.end(), [&](const auto& item) {
                return item.second.app == app && Usable(item.first);
            }))
            RestorePosition(hwnd, at->second);
        live[hwnd] = {pid, app};
    }
    for (auto it = s_relocated.begin(); it != s_relocated.end();) {
        const auto current = live.find(it->first);
        if (current == live.end() || current->second.pid != it->second.pid) it = s_relocated.erase(it);
        else ++it;
    }
    const HWND foreground = GetForegroundWindow();
    for (HWND hwnd : windows) {
        const auto it = live.find(hwnd);
        if (it == live.end()) continue;
        const auto previous = s_known.find(hwnd);
        if (s_initialized && (previous == s_known.end() || previous->second.pid != it->second.pid)) continue;
        if (hwnd == foreground || (s_positions.size() < 64 && !s_positions.count(it->second.app)))
            Remember(hwnd, it->second);
    }
    s_known.swap(live);
    s_initialized = true;
    if (GetTickCount64() >= s_nextSave) SavePositions();
}

void WindowTools_Stop() {
    SavePositions();
    auto windows = s_opacity;
    for (const auto& it : windows) ChangeWindowOpacity(it.first, 255);
    s_opacity.clear();
    if (s_hint) DestroyWindow(std::exchange(s_hint, nullptr));
    if (s_picker) DestroyWindow(std::exchange(s_picker, nullptr));
}
}  // namespace app
