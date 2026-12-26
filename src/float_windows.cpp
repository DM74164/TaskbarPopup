// 小窗口留在全屏窗口上面：最大化（或全屏）的窗口上浮着几个小窗口时，点一下大窗口，
// 系统会把它提到最上面、小窗口全被盖住。在小窗口里双击一下，它就算“留在上面”的小窗口：
// 之后大窗口拿到前台（或者在它里面按了鼠标），就把大窗口挪回这些小窗口下面（不抢焦点），
// 大窗口照常能打字操作，小窗口一直看得见。没双击过的小窗口照系统原样被盖住；
// 双击过的小窗口最小化、最大化或关掉以后就不再管它。
//
// 光在事后挪会闪一下（大窗口先盖住小窗口，再被挪下去）。所以还装了个鼠标钩子：在大窗口上按下鼠标、
// 系统还没激活它之前，先把浮在上面的小窗口临时设成置顶，激活时大窗口怎么提也越不过它们，过一会儿再取消置顶。
// 钩子和这里的一切都跑在单独的线程上，主线程忙着画玻璃时鼠标也不会卡。
//
// 也可以设一个快捷键：按一下固定前台的小窗口（鼠标键的快捷键固定鼠标下的窗口，和双击一样），已经固定的再按一下取消，
// 窗口上方提示一下。
//
// 设置里打开“固定的小窗口在所有窗口上面”时，固定的小窗口直接设成置顶，盖在所有普通窗口上面；
// 取消固定、最小化、最大化、关掉这个设置或退出时取消置顶。
#include "common.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>

namespace app {
namespace {

// 主线程启停
HANDLE s_thread = nullptr;
DWORD s_threadId = 0;
bool s_exiting = false;  // 主线程使用，退出超时时不能再开第二个线程共用同一组钩子状态
constexpr UINT kMsgTogglePin = WM_APP + 1;   // 发给小窗口线程：wParam 是要固定 / 取消固定的窗口
constexpr UINT kMsgSetTopmost = WM_APP + 2;  // 发给小窗口线程：wParam 是固定的小窗口要不要在所有窗口上面
bool s_topmostSetting = false;               // 最近一次告诉小窗口线程的（线程启动前设好，它启动时照这个来）
std::atomic<int> s_theme{kThemeSystem};      // 同步主线程主题，避免 Toast 在工作线程直接读 g_settings.theme

// 以下只在小窗口线程里访问
HWINEVENTHOOK s_hook = nullptr;
HHOOK s_mouseHook = nullptr;
std::vector<HWND> s_floats;  // 双击过的小窗口，最近双击的排前面
bool s_topmost = false;      // 固定的小窗口在所有窗口上面
std::vector<HWND> s_raised;  // 因此被本程序设成置顶的小窗口
UINT_PTR s_raisedTimer = 0;

bool MonitorRect(HWND hwnd, RECT& out) {
    MONITORINFO mi = {sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return false;
    out = mi.rcMonitor;
    return true;
}

// 普通的应用窗口：看得见、没被藏起来、不是附属窗口和工具窗口、不是桌面和任务栏、不是本程序的
bool IsAppWindow(HWND hwnd) {
    if (!hwnd || !IsWindowVisible(hwnd) || IsIconic(hwnd) || IsCloaked(hwnd) || IsOwnProcess(hwnd)) return false;
    if (GetWindow(hwnd, GW_OWNER) || GetAncestor(hwnd, GA_ROOT) != hwnd) return false;
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return false;
    std::wstring cls = GetClassNameStr(hwnd);
    return cls != L"Progman" && cls != L"WorkerW" && cls != L"Shell_TrayWnd" && cls != L"Shell_SecondaryTrayWnd";
}

// 铺满整块屏幕的大窗口：最大化的，或者盖住整块屏幕的（全屏）
bool IsBigWindow(HWND hwnd) {
    if (!IsAppWindow(hwnd)) return false;
    if (IsZoomed(hwnd)) return true;
    RECT r, screen;
    return GetWindowRect(hwnd, &r) && MonitorRect(hwnd, screen) && r.left <= screen.left && r.top <= screen.top &&
           r.right >= screen.right && r.bottom >= screen.bottom;
}

// 浮在 big 上面的小窗口：普通窗口、没置顶（置顶的本来就在上面）、和 big 在同一块屏上有重叠
bool IsFloatOver(HWND hwnd, HWND big) {
    if (hwnd == big || !IsAppWindow(hwnd) || IsBigWindow(hwnd)) return false;
    if (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) return false;
    RECT a, b, overlap;
    return GetWindowRect(hwnd, &a) && GetWindowRect(big, &b) && IntersectRect(&overlap, &a, &b);
}

bool IsRaised(HWND hwnd) { return std::find(s_raised.begin(), s_raised.end(), hwnd) != s_raised.end(); }

// 取消本程序设的置顶，放回普通窗口的最上面（还看得见）。异步，对方没响应也不会卡住
void Lower(HWND hwnd) {
    if (!IsRaised(hwnd)) return;
    s_raised.erase(std::remove(s_raised.begin(), s_raised.end(), hwnd), s_raised.end());
    if (IsWindow(hwnd))
        SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
}

void Forget(HWND hwnd) {
    s_floats.erase(std::remove(s_floats.begin(), s_floats.end(), hwnd), s_floats.end());
    Lower(hwnd);
}

// 置顶的固定小窗口最大化（或铺满屏幕）、最小化了就不再管它，关掉了就忘掉。
// 最小化有事件，最大化不一定有（已经在前台时），所以有置顶的小窗口时隔一会儿看一眼
constexpr UINT kRaisedCheckMs = 500;
void CALLBACK OnRaisedCheck(HWND, UINT, UINT_PTR id, DWORD) {
    if (id != s_raisedTimer) return;
    for (HWND h : std::vector<HWND>(s_raised)) {
        if (!IsWindow(h) || IsIconic(h) || IsZoomed(h) || IsBigWindow(h)) Forget(h);
    }
    if (s_raised.empty() && s_raisedTimer) {
        KillTimer(nullptr, s_raisedTimer);
        s_raisedTimer = 0;
    }
}

// 设成置顶，盖在所有普通窗口上面
void Raise(HWND hwnd) {
    if (IsRaised(hwnd) || !IsAppWindow(hwnd) || IsBigWindow(hwnd)) return;
    if (!SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS))
        return;
    s_raised.push_back(hwnd);
    if (!s_raisedTimer) s_raisedTimer = SetTimer(nullptr, 0, kRaisedCheckMs, OnRaisedCheck);
}

// 盖在小窗口上面的大窗口要挪下去。系统发出“前台换了”的通知时，大窗口自己的线程往往还没处理完激活，
// 马上挪会被激活时的“提到最上面”盖掉，所以过一会儿再看，分几次复查（有的程序激活后自己还会再提一次）
constexpr UINT kCheckDelays[] = {30, 120, 300, 700};
HWND s_big = nullptr;   // 要复查的大窗口
int s_stage = 0;        // 第几次复查
UINT_PTR s_timer = 0;

// big 下面（Z 序里）被它盖住的小窗口，从上到下
std::vector<HWND> CoveredFloats(HWND big) {
    s_floats.erase(std::remove_if(s_floats.begin(), s_floats.end(), [](HWND h) { return !IsWindow(h); }),
                   s_floats.end());
    // 在前台时最大化的不一定有事件：这时候发现了也不再算小窗口
    for (HWND h : std::vector<HWND>(s_floats))
        if (IsBigWindow(h)) Forget(h);
    std::vector<HWND> covered;
    if (s_floats.empty()) return covered;
    for (HWND h = GetWindow(big, GW_HWNDNEXT); h; h = GetWindow(h, GW_HWNDNEXT))
        if (std::find(s_floats.begin(), s_floats.end(), h) != s_floats.end() && IsFloatOver(h, big)) covered.push_back(h);
    return covered;
}

// big 和 lowest 之间（Z 序里）夹着别的看得见、和 big 重叠的窗口（没双击过的小窗口、别的大窗口）
bool OthersBetween(HWND big, HWND lowest, const std::vector<HWND>& covered) {
    RECT b, r, overlap;
    if (!GetWindowRect(big, &b)) return false;
    for (HWND h = GetWindow(big, GW_HWNDNEXT); h && h != lowest; h = GetWindow(h, GW_HWNDNEXT))
        if (std::find(covered.begin(), covered.end(), h) == covered.end() && IsAppWindow(h) && GetWindowRect(h, &r) &&
            IntersectRect(&overlap, &r, &b))
            return true;
    return false;
}

void Schedule();

void CALLBACK OnCheck(HWND, UINT, UINT_PTR id, DWORD) {
    if (id != s_timer) return;
    KillTimer(nullptr, s_timer);
    s_timer = 0;
    if (s_floats.empty()) return;
    HWND big = s_big;
    if (!big || GetForegroundWindow() != big || !IsBigWindow(big)) return;
    // 置顶的大窗口不动：插到普通窗口后面会让它丢掉置顶
    if (GetWindowLongPtrW(big, GWL_EXSTYLE) & WS_EX_TOPMOST) return;
    std::vector<HWND> covered = CoveredFloats(big);
    if (s_floats.empty()) return;
    if (covered.empty() && s_stage == 0)
        Log(L"小窗口留在上面：%ls 在前台，双击过的 %d 个小窗口都没被盖住", GetClassNameStr(big).c_str(),
            static_cast<int>(s_floats.size()));
    if (!covered.empty()) {
        const UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS;
        // 大窗口插到最靠下的那个小窗口后面；异步，对方没响应也不会卡住本程序。
        // 中间夹着没双击过的窗口时不能这么挪（会把它们一起露出来）
        bool others = OthersBetween(big, covered.back(), covered);
        if (!others) SetWindowPos(big, covered.back(), 0, 0, 0, 0, flags);
        // 前两次挪了还被盖住、或者不能挪大窗口：把小窗口从下到上一个个提到最上面（不激活）
        if (s_stage >= 2 || others)
            for (auto it = covered.rbegin(); it != covered.rend(); ++it) SetWindowPos(*it, HWND_TOP, 0, 0, 0, 0, flags);
        Log(L"小窗口留在上面：%ls 盖住了 %d 个小窗口，挪下去（第 %d 次）", GetClassNameStr(big).c_str(),
            static_cast<int>(covered.size()), s_stage + 1);
    }
    ++s_stage;
    Schedule();
}

void Schedule() {
    if (s_timer) KillTimer(nullptr, s_timer);
    s_timer = 0;
    if (s_stage < static_cast<int>(ARRAYSIZE(kCheckDelays))) s_timer = SetTimer(nullptr, 0, kCheckDelays[s_stage], OnCheck);
}

// 大窗口到前台了，或者在已经是前台的大窗口里按了鼠标：从头开始复查
void Watch(HWND big) {
    if (s_floats.empty()) return;
    s_big = big;
    s_stage = 0;
    Schedule();
}

// 按下鼠标时临时置顶的小窗口（从下到上），多久以后取消置顶
constexpr UINT kLiftMs = 400;
std::vector<HWND> s_lifted;
UINT_PTR s_liftTimer = 0;

// 取消临时置顶。大窗口（或别的全屏窗口、或其中一个小窗口）在前台时放回普通窗口的最上面，正好还在大窗口上面；
// 这期间换到了别的普通窗口，就放到它下面。异步，对方没响应也不会卡住鼠标
void Restore() {
    if (s_liftTimer) KillTimer(nullptr, s_liftTimer);
    s_liftTimer = 0;
    if (s_lifted.empty()) return;
    HWND fg = GetForegroundWindow();
    HWND after = HWND_NOTOPMOST;
    if (fg && std::find(s_lifted.begin(), s_lifted.end(), fg) == s_lifted.end() && !IsBigWindow(fg) &&
        !(GetWindowLongPtrW(fg, GWL_EXSTYLE) & WS_EX_TOPMOST))
        after = fg;
    for (HWND h : s_lifted)  // 从下到上一个个放，彼此的上下顺序不变；这期间改成一直置顶的不动
        if (IsWindow(h) && !IsRaised(h) && (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST))
            SetWindowPos(h, after, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
    s_lifted.clear();
}

void CALLBACK OnLiftTimer(HWND, UINT, UINT_PTR id, DWORD) {
    if (id == s_liftTimer) Restore();
}

// 鼠标在大窗口上按下（还没交给它）：浮在它上面的小窗口临时置顶
void BeforeClick(HWND big) {
    static bool busy = false;  // 等对方响应时可能又收到钩子调用
    if (busy || s_floats.empty() || !IsBigWindow(big)) return;
    std::vector<HWND> above;  // 从下到上
    for (HWND h = GetWindow(big, GW_HWNDPREV); h; h = GetWindow(h, GW_HWNDPREV))
        if (std::find(s_floats.begin(), s_floats.end(), h) != s_floats.end() && IsFloatOver(h, big))
            above.push_back(h);
    if (above.empty()) return;
    busy = true;
    for (HWND h : above) {
        // 同步设置，保证在这次点击交给大窗口之前生效。对方卡住（几十毫秒没响应）就不提它：
        // 异步提的话可能等取消置顶过去了才生效，它就一直置顶了；之后照常靠 OnCheck 挪
        if (!SendMessageTimeoutW(h, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 50, nullptr)) continue;
        if (SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER))
            s_lifted.push_back(h);
    }
    busy = false;
    if (s_liftTimer) KillTimer(nullptr, s_liftTimer);
    s_liftTimer = s_lifted.empty() ? 0 : SetTimer(nullptr, 0, kLiftMs, OnLiftTimer);
}

// 双击了一个小窗口（或者按了快捷键，how 说是哪种）：记下它，以后留在全屏窗口上面
void Pin(HWND hwnd, const wchar_t* how) {
    if (!IsAppWindow(hwnd) || IsBigWindow(hwnd) || (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST)) return;
    bool known = std::find(s_floats.begin(), s_floats.end(), hwnd) != s_floats.end();
    s_floats.erase(std::remove(s_floats.begin(), s_floats.end(), hwnd), s_floats.end());
    s_floats.insert(s_floats.begin(), hwnd);
    while (s_floats.size() > 32) Forget(s_floats.back());
    if (s_topmost) Raise(hwnd);
    if (!known) Log(L"小窗口留在上面：%ls了 %ls，记下它（共 %d 个）", how, GetClassNameStr(hwnd).c_str(),
                    static_cast<int>(s_floats.size()));
}

// 和系统判断双击的规则一样：同一个窗口上、双击时间内、位置挪得不多
bool IsDoubleClick(HWND root, const MSLLHOOKSTRUCT& m) {
    static HWND lastRoot = nullptr;
    static DWORD lastTime = 0;
    static POINT lastPt = {};
    bool twice = root == lastRoot && m.time - lastTime <= GetDoubleClickTime() &&
                 std::abs(m.pt.x - lastPt.x) <= GetSystemMetrics(SM_CXDOUBLECLK) / 2 &&
                 std::abs(m.pt.y - lastPt.y) <= GetSystemMetrics(SM_CYDOUBLECLK) / 2;
    lastRoot = twice ? nullptr : root;  // 三击不算两次双击
    lastTime = m.time;
    lastPt = m.pt;
    return twice;
}

// 双击后过一会儿再固定：双击的是标题栏的话窗口会最大化（或者还原），那就不算
HWND s_pinLater = nullptr;
UINT_PTR s_pinTimer = 0;
void CALLBACK OnPinLater(HWND, UINT, UINT_PTR id, DWORD) {
    if (id != s_pinTimer) return;
    KillTimer(nullptr, s_pinTimer);
    s_pinTimer = 0;
    HWND h = s_pinLater;
    s_pinLater = nullptr;
    if (IsWindow(h) && !IsIconic(h)) Pin(h, L"双击");
}

LRESULT CALLBACK MouseProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && (wParam == WM_LBUTTONDOWN || !s_floats.empty()) &&
        (wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN || wParam == WM_MBUTTONDOWN || wParam == WM_XBUTTONDOWN)) {
        const auto& m = *reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);
        if (HWND root = GetAncestor(WindowFromPoint(m.pt), GA_ROOT)) {
            if (wParam == WM_LBUTTONDOWN && IsDoubleClick(root, m) && !IsBigWindow(root)) {
                s_pinLater = root;
                if (s_pinTimer) KillTimer(nullptr, s_pinTimer);
                s_pinTimer = SetTimer(nullptr, 0, 300, OnPinLater);
            }
            BeforeClick(root);
        }
    }
    return CallNextHookEx(s_mouseHook, code, wParam, lParam);
}

void CALLBACK OnEvent(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG, DWORD, DWORD) {
    if (!hwnd) return;
    if (event == EVENT_SYSTEM_CAPTURESTART || event == EVENT_SYSTEM_CAPTUREEND) {
        if (s_floats.empty()) return;
        // 鼠标按下、松开：点的是前台的大窗口（它里面的子窗口也算）
        HWND root = GetAncestor(hwnd, GA_ROOT);
        if (root && root == GetForegroundWindow() && IsBigWindow(root)) Watch(root);
        return;
    }
    if (idObject != OBJID_WINDOW) return;
    if (event == EVENT_SYSTEM_MINIMIZESTART) {
        Forget(hwnd);
        return;
    }
    if (event != EVENT_SYSTEM_FOREGROUND) return;  // 钩的是一段范围，中间别的事件不管
    if (s_floats.empty() && s_lifted.empty()) return;
    if (IsBigWindow(hwnd)) {
        Forget(hwnd);  // 小窗口最大化了，就不再算小窗口
        Watch(hwnd);
        return;
    }
    Restore();  // 换到了别的窗口，临时置顶的小窗口不用再护着
    s_big = nullptr;
}

// ---- 按快捷键固定 / 取消时的提示：窗口上方一个小胶囊，过一会儿淡出，点不到 ----
constexpr wchar_t kToastClass[] = L"TaskbarPopupPinToast";
constexpr UINT kToastHoldMs = 1100 * TP_ANIM_SCALE;
constexpr UINT kToastFadeMs = 220 * TP_ANIM_SCALE;
HWND s_toast = nullptr;
UINT_PTR s_toastTimer = 0;
double s_toastAt = 0;

LRESULT CALLBACK ToastProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void HideToast() {
    if (s_toastTimer) KillTimer(nullptr, s_toastTimer);
    s_toastTimer = 0;
    if (s_toast) ShowWindow(s_toast, SW_HIDE);
}

void CALLBACK OnToastTimer(HWND, UINT, UINT_PTR id, DWORD) {
    if (id != s_toastTimer) return;
    double t = NowMs() - s_toastAt - kToastHoldMs;
    if (t < 0) return;
    if (t >= kToastFadeMs || !s_toast || !AnimationsOn()) {
        HideToast();
        return;
    }
    BLENDFUNCTION blend = {AC_SRC_OVER, 0, static_cast<BYTE>(255 * (1 - t / kToastFadeMs)), AC_SRC_ALPHA};
    UpdateLayeredWindow(s_toast, nullptr, nullptr, nullptr, nullptr, nullptr, 0, &blend, ULW_ALPHA);
}

// 在 target 上方居中（target 不像个窗口时在鼠标所在屏幕的上方）显示一行字
void ShowToast(HWND target, const std::wstring& text) {
    using namespace Gdiplus;
    if (!s_toast) {
        static bool registered = false;
        if (!registered) {
            WNDCLASSEXW wc = {sizeof(wc)};
            wc.lpfnWndProc = ToastProc;
            wc.hInstance = g_instance;
            wc.lpszClassName = kToastClass;
            registered = RegisterClassExW(&wc) != 0;
        }
        s_toast = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                  kToastClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, g_instance, nullptr);
        if (!s_toast) return;
    }
    RECT anchor = {};
    bool onWindow = target && IsWindowVisible(target) && !IsIconic(target) && GetWindowRect(target, &anchor) &&
                    anchor.right - anchor.left >= 80 && anchor.bottom - anchor.top >= 40;
    POINT cursor;
    GetCursorPos(&cursor);
    HMONITOR monitor = onWindow ? MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST)
                                : MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {sizeof(mi)};
    if (!GetMonitorInfoW(monitor, &mi)) return;
    const RECT& work = mi.rcWork;
    if (!onWindow) anchor = work;

    float scale = MonitorScale(monitor);
    bool light = ThemeIsLight(s_theme.load(), true);
    FontFamily family(L"Microsoft YaHei UI");
    std::unique_ptr<FontFamily> fallback;
    const FontFamily* fam = &family;
    if (family.GetLastStatus() != Ok || !family.IsAvailable()) {
        fallback.reset(FontFamily::GenericSansSerif()->Clone());
        fam = fallback.get();
    }
    Font font(fam, 13.5f * scale, FontStyleRegular, UnitPixel);
    RectF measured;
    {
        Bitmap probe(1, 1, PixelFormat32bppPARGB);
        Graphics g(&probe);
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);
        StringFormat format(StringFormatFlagsNoWrap);
        g.MeasureString(text.c_str(), -1, &font, PointF(0, 0), &format, &measured);
    }
    float shadow = 10 * scale, h = 36 * scale;
    float w = std::min(measured.Width + 36 * scale, static_cast<float>(work.right - work.left) - 2 * shadow);
    if (w <= 0 || h <= 0) return;
    int width = static_cast<int>(std::ceil(w + 2 * shadow)), height = static_cast<int>(std::ceil(h + 2 * shadow));
    if (width <= 0 || height <= 0) return;

    BITMAPINFO bi = {};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        return;
    }
    {
        Bitmap canvas(width, height, width * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
        Graphics g(&canvas);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);
        g.Clear(Color(0, 0, 0, 0));
        RectF pill(shadow, shadow, w, h);
        for (int i = 3; i >= 1; --i) {  // 一圈淡淡的阴影
            RectF r = pill;
            r.Inflate(i * 2.5f * scale, i * 2.5f * scale);
            r.Offset(0, 2 * scale);
            GraphicsPath p;
            AddRoundRect(p, r, r.Height / 2);
            SolidBrush b(Color(static_cast<BYTE>(light ? 10 : 18), 0, 0, 0));
            g.FillPath(&b, &p);
        }
        GraphicsPath path;
        AddRoundRect(path, pill, h / 2);
        SolidBrush fill(light ? Color(245, 250, 250, 252) : Color(240, 38, 38, 42));
        g.FillPath(&fill, &path);
        Pen rim(light ? Color(40, 0, 0, 0) : Color(50, 255, 255, 255), std::max(1.0f, scale));
        g.DrawPath(&rim, &path);
        StringFormat format(StringFormatFlagsNoWrap);
        format.SetAlignment(StringAlignmentCenter);
        format.SetLineAlignment(StringAlignmentCenter);
        format.SetTrimming(StringTrimmingEllipsisCharacter);
        SolidBrush ink(light ? Color(240, 18, 18, 22) : Color(245, 255, 255, 255));
        g.DrawString(text.c_str(), -1, &font, pill, &format, &ink);
    }

    // 窗口顶边往下一点、水平居中；别出屏幕
    LONG x = (anchor.left + anchor.right) / 2 - width / 2;
    LONG y = anchor.top + static_cast<LONG>(12 * scale);
    x = std::max(work.left, std::min(x, work.right - width));
    y = std::max(work.top, std::min(y, work.bottom - height));
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) {
        DeleteObject(dib);
        return;
    }
    HGDIOBJ old = SelectObject(dc, dib);
    if (!old || old == HGDI_ERROR) {
        DeleteDC(dc);
        DeleteObject(dib);
        return;
    }
    POINT pos = {x, y}, src = {0, 0};
    SIZE size = {width, height};
    BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(s_toast, nullptr, &pos, &size, dc, &src, 0, &blend, ULW_ALPHA);
    SelectObject(dc, old);
    DeleteDC(dc);
    DeleteObject(dib);
    SetWindowPos(s_toast, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    s_toastAt = NowMs();
    if (s_toastTimer) KillTimer(nullptr, s_toastTimer);
    s_toastTimer = SetTimer(nullptr, 0, 15, OnToastTimer);
}

// 按了固定小窗口的快捷键
void TogglePin(HWND hwnd) {
    if (hwnd && std::find(s_floats.begin(), s_floats.end(), hwnd) != s_floats.end()) {
        Forget(hwnd);
        Log(L"小窗口留在上面：按快捷键取消固定 %ls（还有 %d 个）", GetClassNameStr(hwnd).c_str(),
            static_cast<int>(s_floats.size()));
        ShowToast(hwnd, Tr(L"已取消固定"));
        return;
    }
    const wchar_t* refuse = nullptr;
    if (!IsAppWindow(hwnd)) refuse = L"这个窗口固定不了";
    else if (IsBigWindow(hwnd)) refuse = L"最大化、全屏的窗口不用固定";
    else if (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) refuse = L"这个窗口本来就在最上面";
    if (refuse) {
        Log(L"小窗口留在上面：按了快捷键，前台 %ls 不能固定（%ls）", hwnd ? GetClassNameStr(hwnd).c_str() : L"（没有）",
            refuse);
        ShowToast(hwnd, Tr(refuse));
        return;
    }
    Pin(hwnd, L"按快捷键固定");
    ShowToast(hwnd, Tr(s_topmost ? L"已固定，留在所有窗口上面" : L"已固定，点全屏窗口时它留在上面"));
}

// 设置里开关了“固定的小窗口在所有窗口上面”：已经固定的小窗口跟着置顶 / 取消置顶
void SetTopmost(bool on) {
    if (on == s_topmost) return;
    s_topmost = on;
    if (!on) {
        for (HWND h : std::vector<HWND>(s_raised)) Lower(h);
        return;
    }
    for (auto it = s_floats.rbegin(); it != s_floats.rend(); ++it) {  // 从旧到新，最近固定的在最上面
        HWND h = *it;
        auto lifted = std::find(s_lifted.begin(), s_lifted.end(), h);  // 按鼠标时临时置顶的，改成一直置顶
        if (lifted != s_lifted.end()) s_lifted.erase(lifted);
        else if (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST) continue;  // 自己置顶的不归本程序管
        Raise(h);
    }
}

DWORD WINAPI FloatThread(LPVOID ready) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    s_topmost = s_topmostSetting;
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);  // 先建好消息队列
    s_hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_MINIMIZESTART, nullptr, OnEvent, 0, 0,
                             WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    s_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, GetModuleHandleW(nullptr), 0);
    if (!s_mouseHook) Log(L"小窗口留在上面：鼠标钩子装不上（错误 %lu），点全屏窗口时会闪一下", GetLastError());
    SetEvent(static_cast<HANDLE>(ready));

    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!msg.hwnd && msg.message == kMsgTogglePin) TogglePin(reinterpret_cast<HWND>(msg.wParam));
        else if (!msg.hwnd && msg.message == kMsgSetTopmost) SetTopmost(msg.wParam != 0);
        else DispatchMessageW(&msg);
    }

    HideToast();
    if (s_toast) DestroyWindow(s_toast);
    s_toast = nullptr;
    Restore();
    SetTopmost(false);  // 退出或关掉“小窗口留在上面”时，本程序置顶的小窗口都放回去
    if (s_raisedTimer) KillTimer(nullptr, s_raisedTimer);
    s_raisedTimer = 0;
    if (s_timer) KillTimer(nullptr, s_timer);
    s_timer = 0;
    if (s_pinTimer) KillTimer(nullptr, s_pinTimer);
    s_pinTimer = 0;
    s_pinLater = nullptr;
    if (s_mouseHook) UnhookWindowsHookEx(s_mouseHook);
    s_mouseHook = nullptr;
    if (s_hook) UnhookWinEvent(s_hook);
    s_hook = nullptr;
    s_floats.clear();
    s_big = nullptr;
    return 0;
}

}  // namespace

void FloatWindows_Configure(bool enabled, bool topmost) {
    s_theme.store(g_settings.theme);
    if (s_exiting) {
        if (WaitForSingleObject(s_thread, 0) != WAIT_OBJECT_0) return;
        CloseHandle(s_thread);
        s_thread = nullptr;
        s_exiting = false;
    }
    if (enabled && s_thread) {
        if (topmost != s_topmostSetting) PostThreadMessageW(s_threadId, kMsgSetTopmost, topmost, 0);
        s_topmostSetting = topmost;
        return;
    }
    if (enabled == (s_thread != nullptr)) return;
    if (enabled) {
        s_topmostSetting = topmost;
        HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ready) return;
        s_thread = CreateThread(nullptr, 0, FloatThread, ready, 0, &s_threadId);
        if (s_thread) WaitForSingleObject(ready, INFINITE);
        CloseHandle(ready);
    } else {
        PostThreadMessageW(s_threadId, WM_QUIT, 0, 0);
        if (!WaitForGraphicsThread(s_thread, 2000)) {
            s_exiting = true;
            return;
        }
        CloseHandle(s_thread);
        s_thread = nullptr;
    }
}

void FloatWindows_TogglePin(HWND target) {
    if (!target) target = GetForegroundWindow();
    if (s_thread && !s_exiting) PostThreadMessageW(s_threadId, kMsgTogglePin, reinterpret_cast<WPARAM>(target), 0);
}

}  // namespace app
