// TaskbarPopup：Win11 任务栏增强
//   1. 窗口最大化或全屏时隐藏任务栏，窗口铺满整个屏幕
//   2. 长按 Win 键，从屏幕底部中央弹出迷你任务栏（含固定在任务栏的应用）
#include "common.h"

#include <cmath>
#include <cstdlib>
#include <cwchar>
#include <exception>
#include <mutex>

namespace app {

HINSTANCE g_instance = nullptr;
HWND g_mainWnd = nullptr;
Settings g_settings;
std::atomic<bool> g_debugLog{false};

namespace {

constexpr wchar_t kMainClass[] = L"TaskbarPopupMain";
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"TaskbarPopup";
constexpr DWORD kExitDeadlineMs = 15000;  // 退出最多花这么久，超过就直接结束进程（正常收尾各步都有自己的超时，加起来也到不了）
bool s_keepGdiplus = false;

enum MenuId {
    ID_SHOW = 100, ID_SETTINGS, ID_CHECKUPDATE, ID_AUTOHIDE, ID_ALWAYSHIDE, ID_LONGPRESS, ID_AUTOSTART, ID_DEBUGLOG, ID_OPENLOG,
    ID_RUNASADMIN, ID_COPYDIAGNOSTICS, ID_EXIT, ID_FEATURES, ID_PERFORMANCE
};

std::mutex s_trayLock;      // 保护 s_nid 与 s_balloonUrl（后台线程失败时可能调用 ShowTrayBalloon）
bool s_balloonBusy = false;  // 并发通知走调用者的备用提示，避免两个气泡和点击网址错配
NOTIFYICONDATAW s_nid = {};
HICON s_trayIcon = nullptr;
UINT s_msgTaskbarCreated = 0;
unsigned s_recoveryRetry = 0;
std::wstring s_balloonUrl;  // 最近一次弹出的气泡被点时要打开的网址，空 = 点了不做什么
const wchar_t* const kHotkeyKeys[kHotkeyCount] = {L"PopupHotkey", L"PinHotkey",    L"MoveHotkey",
                                                  L"NextScreenHotkey", L"BottomHotkey", L"SideHotkey",
                                                  L"LeftHotkey", L"RightHotkey", L"SettingsHotkey"};

// 运行时画托盘图标：底部一条任务栏 + 向上的箭头
HICON CreateAppIcon() {
    using namespace Gdiplus;
    Bitmap bmp(32, 32, PixelFormat32bppARGB);
    {
        Graphics g(&bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.Clear(Color(0, 0, 0, 0));
        SolidBrush brush(Color(255, 96, 205, 255));
        GraphicsPath bar;
        AddRoundRect(bar, RectF(4, 22, 24, 6), 3);
        g.FillPath(&brush, &bar);
        PointF arrow[3] = {PointF(16, 2), PointF(26, 12), PointF(6, 12)};
        g.FillPolygon(&brush, arrow, 3);
        g.FillRectangle(&brush, 13, 11, 6, 8);
    }
    HICON icon = nullptr;
    bmp.GetHICON(&icon);
    return icon;
}

bool AddTrayIcon() {
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_mainWnd;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = s_trayIcon;
    lstrcpynW(nid.szTip, Tr(L"TaskbarPopup：全屏隐藏任务栏 / 长按 Win 弹出"), ARRAYSIZE(nid.szTip));
    {
        std::lock_guard<std::mutex> guard(s_trayLock);
        s_nid = nid;
    }
    return Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
}

void ShowPopupDeferred() {
    // 等托盘点击 / 菜单的焦点切换结束后再弹，否则弹窗刚拿到焦点就被抢走
    SetTimer(g_mainWnd, kTimerShowPopup, 150, nullptr);
}

// 切换“以管理员身份运行”：以新的权限重新启动本程序，旧实例退出（退出时照常还原任务栏）
void ToggleRunAsAdmin() {
    bool autoStart = IsAutoStartEnabled();  // 按切换前的方式查
    bool on = !g_settings.runAsAdmin;
    g_settings.runAsAdmin = on;
    SaveSettings();
    if (on == IsElevated()) {
        SetAutoStart(autoStart);  // 开机自启换成对应的方式
        return;
    }
    bool started = on ? RelaunchElevated() : RelaunchUnelevated();
    if (!started) {
        // 在 UAC 里点了“否”之类：保持原样
        g_settings.runAsAdmin = !on;
        SaveSettings();
        return;
    }
    if (!on) SetAutoStart(autoStart);  // 现在还是管理员，趁机删掉计划任务、换回普通的开机自启
    DestroyWindow(g_mainWnd);
}

void HandleCommand(UINT id) {
    switch (id) {
        case ID_SHOW:
            ShowPopupDeferred();
            break;
        case ID_FEATURES: ShowEnhancements(SettingsDialog_Hwnd() ? SettingsDialog_Hwnd() : g_mainWnd); break;
        case ID_PERFORMANCE: ShowPerformance(g_mainWnd); break;
        case ID_SETTINGS:
            SettingsDialog_Show();
            break;
        case ID_CHECKUPDATE:
            Update_CheckNow(true);
            break;
        case ID_AUTOHIDE:
            g_settings.autoHideOnFullscreen = !g_settings.autoHideOnFullscreen;
            SaveSettings();
            ApplySettings();
            SettingsDialog_SettingsChanged();
            break;
        case ID_ALWAYSHIDE:
            g_settings.alwaysHideTaskbar = !g_settings.alwaysHideTaskbar;
            SaveSettings();
            ApplySettings();
            SettingsDialog_SettingsChanged();
            break;
        case ID_LONGPRESS:
            g_settings.longPressPopup = !g_settings.longPressPopup;
            SaveSettings();
            ApplySettings();
            SettingsDialog_SettingsChanged();
            break;
        case ID_AUTOSTART:
            SetAutoStart(!IsAutoStartEnabled());
            SettingsDialog_SettingsChanged();
            break;
        case ID_RUNASADMIN:
            ToggleRunAsAdmin();
            break;
        case ID_DEBUGLOG:
            g_debugLog = !g_debugLog;
            SaveSettings();
            if (g_debugLog) {
                Log(L"---- 打开诊断日志 ----");
                Fullscreen_LogState();
            }
            break;
        case ID_OPENLOG: {
            // 打开日志所在的文件夹并选中它
            OpenFileLocation(LogFile());
            break;
        }
        case ID_COPYDIAGNOSTICS: {
            const bool copied = CopyDiagnosticSummary(g_mainWnd);
            const wchar_t* title = Tr(L"诊断摘要");
            const wchar_t* text = copied ? Tr(L"已复制，可以直接粘贴到反馈中。") : Tr(L"无法访问剪贴板，请重试。");
            if (!ShowTrayBalloon(title, text)) MessageBoxW(g_mainWnd, text, title, MB_OK | (copied ? MB_ICONINFORMATION : MB_ICONWARNING));
            break;
        }
        case ID_EXIT:
            DestroyWindow(g_mainWnd);
            break;
    }
}

void ShowTrayMenu() {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    auto check = [](bool on) { return on ? MF_CHECKED : MF_UNCHECKED; };
    std::wstring longPressText = TrF(L"长按 Win 键弹出迷你任务栏（%d 毫秒）", g_settings.longPressMs);

    AppendMenuW(menu, MF_STRING, ID_SHOW, Tr(L"显示迷你任务栏"));
    AppendMenuW(menu, MF_STRING, ID_SETTINGS, Tr(L"设置..."));
    AppendMenuW(menu, MF_STRING, ID_FEATURES, Tr(L"增强选项"));
    AppendMenuW(menu, MF_STRING, ID_CHECKUPDATE, Tr(L"检查更新"));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | check(g_settings.autoHideOnFullscreen), ID_AUTOHIDE, Tr(L"窗口最大化或全屏时隐藏任务栏"));
    AppendMenuW(menu, MF_STRING | check(g_settings.alwaysHideTaskbar), ID_ALWAYSHIDE, Tr(L"一直隐藏任务栏"));
    AppendMenuW(menu, MF_STRING | check(g_settings.longPressPopup), ID_LONGPRESS, longPressText.c_str());
    AppendMenuW(menu, MF_STRING | check(IsAutoStartEnabled()), ID_AUTOSTART, Tr(L"开机自动启动"));
    AppendMenuW(menu, MF_STRING | check(g_settings.runAsAdmin), ID_RUNASADMIN, Tr(L"以管理员身份运行（游戏里也能长按 Win）"));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_COPYDIAGNOSTICS, Tr(L"复制诊断摘要"));
    AppendMenuW(menu, MF_STRING, ID_PERFORMANCE, Tr(L"性能诊断"));
    AppendMenuW(menu, MF_STRING | check(g_debugLog), ID_DEBUGLOG, Tr(L"记录诊断日志"));
    if (g_debugLog || GetFileAttributesW(LogFile().c_str()) != INVALID_FILE_ATTRIBUTES)
        AppendMenuW(menu, MF_STRING, ID_OPENLOG, Tr(L"打开诊断日志所在文件夹"));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_EXIT, Tr(L"退出"));
    SetMenuDefaultItem(menu, ID_SHOW, FALSE);

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_mainWnd);  // 否则点菜单外面时菜单不会消失
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, g_mainWnd, nullptr);
    PostMessageW(g_mainWnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (cmd) HandleCommand(cmd);
}

void Shutdown() {
    Log(L"退出");
    if (HWND dlg = SettingsDialog_Hwnd()) DestroyWindow(dlg);  // 先关：关的时候会存下没存的设置、重新应用
    Hook_Uninstall();
    FlushAppUsage();
    Tray_Flush();
    WindowTools_Stop();
    Brightness_Stop();
    Radios_Stop();
    Media_Stop();
    Attention_Shutdown();
    DesktopIcons_SaveLayoutOnExit();
    Fullscreen_SetEnabled(false);
    Log(L"退出：还原任务栏");
    Taskbar_RestoreAll();
    NOTIFYICONDATAW nid = {};
    {
        std::lock_guard<std::mutex> guard(s_trayLock);
        nid = s_nid;
        s_nid = {};
        s_balloonUrl.clear();
    }
    if (nid.cbSize) Shell_NotifyIconW(NIM_DELETE, &nid);
}

void ScheduleRecovery(HWND hwnd) {
    s_recoveryRetry = 0;
    KillTimer(hwnd, kTimerWindowList);
    KillTimer(hwnd, kTimerImages);
    Catalog_Reset();
    Pinned_ClearCache();
    Apps_Invalidate();
    WindowMemory_Reset();
    Tray_Reset();
    SetTimer(hwnd, kTimerRecover, 1200, nullptr);
}

LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_APP_LONGPRESS:
            Log(L"长按 Win");
            DiagnosticNote(L"长按 Win");
            Popup_Toggle();
            return 0;

        case WM_HOTKEY:
            Hotkeys_OnHotkey(wParam);
            return 0;

        case WM_APP_HOTKEY:
            Hotkeys_Run(static_cast<int>(wParam), reinterpret_cast<HWND>(lParam));
            return 0;

        case WM_APP_POPUP_CLICK:
            Popup_OnMouseDown({static_cast<LONG>(wParam), static_cast<LONG>(lParam)}, static_cast<DWORD>(GetMessageTime()));
            return 0;

        case WM_APP_AUTOHIDE_OFF:
            Fullscreen_OnAutoHideOff(static_cast<UINT>(wParam), lParam != 0);
            return 0;

        case WM_APP_AUTOHIDE_ON:
            Fullscreen_OnAutoHideOn(static_cast<UINT>(wParam), lParam != 0);
            return 0;

        case WM_APP_UPDATE:
            Update_OnResult();
            return 0;

        case WM_APP_WINTAP:
            Popup_StartMenu(static_cast<DWORD>(wParam));
            return 0;

        case WM_APP_TRAY_LAUNCH: {
            std::unique_ptr<std::wstring> exe(reinterpret_cast<std::wstring*>(lParam));
            if (exe && !exe->empty()) LaunchAsUser(*exe);
            return 0;
        }

        case WM_APP_TRAY_PEEK:
            if (wParam == 1 || wParam == 2)
                return Fullscreen_PeekTaskbar(reinterpret_cast<HWND>(lParam), static_cast<int>(wParam)) ? 1 : 0;
            return Tray_IsCurrentCleanup(wParam) && Fullscreen_PeekTaskbar(reinterpret_cast<HWND>(lParam), 0) ? 1 : 0;

        case WM_APP_IMAGES:
            if (!SetTimer(hwnd, kTimerImages, 24, nullptr)) {
                Catalog_Commit();
                Popup_RefreshCatalog(false);
            }
            return 0;
        case WM_APP_APPS:
            Apps_Refresh(hwnd);  // 读取中途遇到休眠、切换语言或改动搜索范围时补读最新一代。
            Popup_RefreshCatalog(true);
            return 0;
        case WM_APP_TRAY_READY:
            Tray_Changed();
            return 0;
        case WM_POWERBROADCAST:
            if (wParam == PBT_APMSUSPEND) {
                FlushAppUsage();
                Tray_Flush();
                WindowMemory_Update(true);
                Popup_DisplayChanged();
                return TRUE;
            }
            if (wParam != PBT_APMRESUMEAUTOMATIC && wParam != PBT_APMRESUMESUSPEND) break;
            [[fallthrough]];
        case WM_DISPLAYCHANGE:
            DesktopIcons_DisplayChanged();
            Fullscreen_DisplayChanged();
            Brightness_DisplayChanged();
            Popup_DisplayChanged();
            Attention_DisplayChanged();
            SettingsDialog_DisplayChanged();
            ScheduleRecovery(hwnd);
            return msg == WM_POWERBROADCAST ? TRUE : 0;

        case WM_TIMER:
            if (wParam == kTimerSaveUsage) FlushAppUsage();
            else if (wParam == kTimerRemember) WindowMemory_Update();
            else if (wParam == kTimerWindowList) {
                KillTimer(hwnd, kTimerWindowList);
                Catalog_Prime();
            } else if (wParam == kTimerImages) {
                KillTimer(hwnd, kTimerImages);
                Catalog_Commit();
                Popup_RefreshCatalog(false);
            } else if (wParam == kTimerRecover) {
                KillTimer(hwnd, kTimerRecover);
                NOTIFYICONDATAW icon{};
                {
                    std::lock_guard<std::mutex> guard(s_trayLock);
                    icon = s_nid;
                }
                icon.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
                // Explorer 发出 TaskbarCreated 时通知区可能还没初始化完。只重试有限次数。
                if (!Shell_NotifyIconW(NIM_MODIFY, &icon) && !AddTrayIcon() && s_recoveryRetry < 4) {
                    SetTimer(hwnd, kTimerRecover, 2000u << s_recoveryRetry, nullptr);
                    ++s_recoveryRetry;
                } else s_recoveryRetry = 0;
                Tray_Request(false);
                Catalog_Prime();
                Apps_Refresh(hwnd);
                Fullscreen_Check();
            } else if (wParam == kTimerFullscreen) {
                Fullscreen_Check();
                DesktopIcons_LogWindows();
            } else if (wParam == kTimerShowPopup) {
                KillTimer(hwnd, kTimerShowPopup);
                DiagnosticNote(L"从程序托盘呼出");
                Popup_Show();
            }
            return 0;

        case WM_APP_TRAY:
            switch (LOWORD(lParam)) {
                case WM_LBUTTONUP: ShowPopupDeferred(); break;
                case WM_RBUTTONUP: ShowTrayMenu(); break;
                case NIN_BALLOONUSERCLICK: {
                    std::wstring url;
                    {
                        std::lock_guard<std::mutex> guard(s_trayLock);
                        url.swap(s_balloonUrl);
                    }
                    if (!url.empty()) LaunchAsUser(url);  // 本程序是管理员时浏览器也以普通权限打开
                    break;
                }
            }
            return 0;

        case WM_ENDSESSION:
            if (!wParam) return 0;
            FlushAppUsage();
            Tray_Flush();
            WindowMemory_Update(true);
            DesktopIcons_SaveLayoutOnExit();
            if (lParam & ENDSESSION_CLOSEAPP) {
                DestroyWindow(hwnd);  // 安装程序之类通过重启管理器要求退出：正常退出
                return 0;
            }
            // 关机 / 注销前把任务栏和拉伸过的窗口还原。先停掉最大化检测，免得还原以后又被重新打开自动隐藏
            Fullscreen_SetEnabled(false);
            Taskbar_RestoreAll();
            return 0;

        case WM_DESTROY:
            // 收尾时某一步卡住（资源管理器或别的程序没响应、后台线程卡在系统调用里）也要保证进程结束，
            // 不然托盘图标没了、任务管理器里还留着
            if (HANDLE watchdog = CreateThread(
                    nullptr, 0,
                    [](void*) -> DWORD {
                        Sleep(kExitDeadlineMs);
                        TerminateProcess(GetCurrentProcess(), 0);
                        return 0;
                    },
                    nullptr, 0, nullptr))
                CloseHandle(watchdog);
            Shutdown();
            PostQuitMessage(0);
            return 0;
    }
    if (Attention_OnMessage(msg, wParam, lParam)) return 0;
    if (msg == s_msgTaskbarCreated && s_msgTaskbarCreated) {
        AddTrayIcon();  // 资源管理器重启后托盘图标需要重新添加
        Popup_DisplayChanged();
        Fullscreen_OnTaskbarCreated();
        ScheduleRecovery(hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LONG WINAPI OnCrash(EXCEPTION_POINTERS*) {
    Tray_RepairVeil(true);       // 点托盘图标时调透明的任务栏放回来
    Taskbar_EmergencyRestore();  // 崩溃也别把任务栏留在隐藏状态
    DesktopIcons_EmergencyShow();
    return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

bool WaitForGraphicsThread(HANDLE thread, DWORD ms) {
    if (WaitForSingleObject(thread, ms) == WAIT_OBJECT_0) return true;
    // 有线程可能仍在绘制或释放位图，退出时由系统统一回收。
    s_keepGdiplus = true;
    return false;
}

bool ShowTrayBalloon(const wchar_t* title, const wchar_t* text, const wchar_t* clickUrl) {
    NOTIFYICONDATAW nid = {};
    {
        std::lock_guard<std::mutex> guard(s_trayLock);
        if (!s_nid.cbSize || s_balloonBusy) return false;
        s_balloonBusy = true;
        nid = s_nid;
    }
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;
    lstrcpynW(nid.szInfoTitle, title, ARRAYSIZE(nid.szInfoTitle));
    lstrcpynW(nid.szInfo, text, ARRAYSIZE(nid.szInfo));
    const BOOL shown = Shell_NotifyIconW(NIM_MODIFY, &nid);
    // 新气泡顶替旧的：点击只对应最近弹出的那个（别的提示被点时不打开网页）
    std::lock_guard<std::mutex> guard(s_trayLock);
    s_balloonBusy = false;
    if (!shown || !s_nid.cbSize) return false;
    s_balloonUrl = clickUrl ? clickUrl : L"";
    return true;
}

std::wstring SettingsDir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"APPDATA", buf, ARRAYSIZE(buf));
    if (n > 0 && n < ARRAYSIZE(buf)) return std::wstring(buf, n) + L"\\TaskbarPopup";
    PWSTR known = nullptr;
    std::wstring base;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &known)) && known) {
        base = known;
        CoTaskMemFree(known);
    }
    return base + L"\\TaskbarPopup";
}

std::wstring SettingsFile() { return SettingsDir() + L"\\settings.ini"; }

namespace {

std::recursive_mutex s_settingsFileLock;  // 串行化跨线程对 settings.ini 的读写、转码与导入替换

// WritePrivateProfileString 新建的文件是 ANSI 编码，系统代码页以外的字符（比如英文版 Windows 上中文名字的程序）
// 会存成“?”。先建好一个带 UTF-16 BOM 的文件，之后的读写就都按 Unicode；旧版本留下的 ANSI 文件转换一次
bool EnsureUnicodeIni(const std::wstring& file) {
    // 已经是 Unicode 的（几乎每次）只读开头两个字节，别独占打开：别的线程可能正在写它
    HANDLE peek = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (peek != INVALID_HANDLE_VALUE) {
        unsigned char bom[2] = {};
        DWORD got = 0;
        bool unicode = ReadFile(peek, bom, 2, &got, nullptr) && got == 2 && bom[0] == 0xFF && bom[1] == 0xFE;
        CloseHandle(peek);
        if (unicode) return true;
    }
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size = {};
    std::string bytes;
    bool ok = GetFileSizeEx(h, &size) && size.QuadPart < (1 << 20);
    if (ok && size.QuadPart > 0) {
        bytes.resize(static_cast<size_t>(size.QuadPart));
        DWORD read = 0;
        ok = ReadFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) && read == bytes.size();
    }
    bool unicode = bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFF &&
                   static_cast<unsigned char>(bytes[1]) == 0xFE;
    if (ok && !unicode) {
        UINT codePage = CP_ACP;
        size_t skip = 0;
        if (bytes.compare(0, 3, "\xEF\xBB\xBF") == 0) {  // 用户自己存成了 UTF-8
            codePage = CP_UTF8;
            skip = 3;
        }
        std::wstring text(1, L'\xFEFF');
        int length = static_cast<int>(bytes.size() - skip);
        int n = length > 0 ? MultiByteToWideChar(codePage, 0, bytes.data() + skip, length, nullptr, 0) : 0;
        if (n > 0) {
            text.resize(1 + static_cast<size_t>(n));
            MultiByteToWideChar(codePage, 0, bytes.data() + skip, length, &text[1], n);
        }
        DWORD written = 0;
        const DWORD count = static_cast<DWORD>(text.size() * sizeof(wchar_t));
        ok = SetFilePointer(h, 0, nullptr, FILE_BEGIN) == 0 &&
             WriteFile(h, text.data(), count, &written, nullptr) && written == count && SetEndOfFile(h);
    }
    CloseHandle(h);
    return ok;
}

}  // namespace

SettingsFileGuard::SettingsFileGuard() { s_settingsFileLock.lock(); }
SettingsFileGuard::~SettingsFileGuard() { s_settingsFileLock.unlock(); }

void EnsureUnicodeIni() {
    SettingsFileGuard guard;
    CreateDirectoryW(SettingsDir().c_str(), nullptr);
    EnsureUnicodeIni(SettingsFile());
}

namespace {

const wchar_t* const kModuleKeys[kModuleCount] = {L"start",   L"windows", L"tray",   L"media",     L"ime",
                                                  L"battery", L"clock",   L"volume", L"brightness"};

// 逗号隔开的一串，一段段交给 each
template <class F>
void ForEachPart(const std::wstring& text, F each) {
    for (size_t start = 0; start < text.size();) {
        size_t end = text.find(L',', start);
        if (end == std::wstring::npos) end = text.size();
        each(ToLower(text.substr(start, end - start)));
        start = end + 1;
    }
}

int ModuleByKey(const std::wstring& name) {
    for (int m = 0; m < kModuleCount; ++m)
        if (name == kModuleKeys[m]) return m;
    return -1;
}

// 模块的顺序：名字用逗号隔开。认不出的跳过，没写到的按默认顺序补在后面。
// 旧版本音量、亮度是一个模块 levels，放在它的位置上；旧版本开始按钮总在最前面，没写到时放在窗口格子前面
void ParseModuleOrder(const std::wstring& text, int order[kModuleCount]) {
    bool used[kModuleCount] = {};
    int n = 0;
    auto add = [&](int m) {
        if (m < 0 || used[m]) return;
        used[m] = true;
        order[n++] = m;
    };
    ForEachPart(text, [&](const std::wstring& name) {
        if (name == L"levels") {
            add(kModVolume);
            add(kModBright);
        } else {
            add(ModuleByKey(name));
        }
    });
    bool start = used[kModStart];
    for (int m = 0; m < kModuleCount; ++m) add(m);
    if (!start) {  // 挪到窗口格子前面
        int *end = order + kModuleCount, *windows = std::find(order, end, kModWindows), *at = std::find(order, end, kModStart);
        if (windows < at) std::rotate(windows, at, at + 1);
    }
}

// 各模块的大小：名字:百分比，逗号隔开，只写不是 100% 的。没写到的是 100%；开始按钮没写到时和窗口格子一样大
// （旧版本它跟着窗口格子）
void ParseModuleScale(const std::wstring& text, int scale[kModuleCount]) {
    std::fill(scale, scale + kModuleCount, 100);
    bool start = false;
    ForEachPart(text, [&](const std::wstring& part) {
        size_t colon = part.find(L':');
        if (colon == std::wstring::npos) return;
        int m = ModuleByKey(part.substr(0, colon));
        if (m >= 0) scale[m] = std::clamp(_wtoi(part.c_str() + colon + 1), kMinModuleScale, kMaxModuleScale);
        start = start || m == kModStart;
    });
    if (!start) scale[kModStart] = scale[kModWindows];
}

std::wstring ModuleScaleText(const int scale[kModuleCount]) {
    std::wstring text;
    for (int m = 0; m < kModuleCount; ++m) {
        bool write = m == kModStart ? scale[m] != scale[kModWindows] : scale[m] != 100;
        if (write) text += (text.empty() ? L"" : L",") + std::wstring(kModuleKeys[m]) + L":" + std::to_wstring(scale[m]);
    }
    return text;
}

// 底部那份用原来的键，侧边那份在键前面加 Side；侧边没写过的跟着底部（sideFollows 为 false 的用默认值）。
// oldKey：新键没写过时照的旧键（旧版本音量、亮度共用一个开关 ShowLevels；胶囊样式以前叫竖排，只有底部有）
struct ModuleKey {
    const wchar_t* key;
    bool ModuleSet::*item;
    bool def = true;
    const wchar_t* oldKey = nullptr;
    bool sideFollows = true;
};
const ModuleKey kModuleSetKeys[] = {{L"TrayIcons", &ModuleSet::tray},
                                    {L"ShowVolume", &ModuleSet::volume, true, L"ShowLevels"},
                                    {L"ShowBrightness", &ModuleSet::brightness, true, L"ShowLevels"},
                                    {L"VolumeCapsule", &ModuleSet::volumeCapsule, false, L"VolumeVertical", false},
                                    {L"BrightCapsule", &ModuleSet::brightCapsule, false, L"BrightVertical", false},
                                    {L"ShowRadios", &ModuleSet::radios},
                                    {L"ShowMedia", &ModuleSet::media},
                                    {L"ShowIme", &ModuleSet::ime},
                                    {L"ShowBattery", &ModuleSet::battery},
                                    {L"ShowClock", &ModuleSet::clock}};
std::wstring SideKey(const wchar_t* key) { return std::wstring(L"Side") + key; }

std::wstring EdgeKey(int side, const wchar_t* key) {
    return std::wstring(side == kSideLeft ? L"Left" : L"Right") + key;
}

const wchar_t* const kSideLookKeys[] = {L"Layout", L"Align", L"Offset", L"Length", L"Radius"};
// 开始按钮、窗口格子显不显示：只有两条一起弹出时用，默认都显示（侧边的不跟着底部）。存成一份布局时写在 hide 里
struct AppModuleKey {
    const wchar_t* key;
    const wchar_t* name;  // hide 里的名字
    bool ModuleSet::*item;
};
const AppModuleKey kAppModuleKeys[] = {{L"ShowStart", L"start", &ModuleSet::start}, {L"ShowWindows", L"windows", &ModuleSet::windows}};

std::wstring ModuleOrderText(const int order[kModuleCount]) {
    std::wstring text;
    for (int i = 0; i < kModuleCount; ++i) text += (i ? L"," : L"") + std::wstring(kModuleKeys[order[i]]);
    return text;
}

// 颜色存成 #RRGGBB
std::wstring ColorText(COLORREF c) {
    wchar_t text[16];
    swprintf(text, 16, L"#%02X%02X%02X", GetRValue(c), GetGValue(c), GetBValue(c));
    return text;
}

COLORREF ParseColor(const std::wstring& text, COLORREF fallback) {
    std::wstring hex = text;
    if (!hex.empty() && hex[0] == L'#') hex.erase(0, 1);
    if (hex.size() != 6 || hex.find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos) return fallback;
    unsigned long v = wcstoul(hex.c_str(), nullptr, 16);
    return RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
}

int ClampOffset(int offset) { return std::clamp(offset, 0, kMaxPopupOffset); }

// 自由布局：“宽,高,图标大小|模块:x,y,宽,高|…”（按 100% 大小、那个图标大小时的像素），不是自由布局时是空的。
// 调节条那行叫 levels，Wi-Fi 蓝牙叫 radios；旧版本没写图标大小，按现在的算
const wchar_t* FreeItemKey(int item) {
    if (item == kFreeLevels) return L"levels";
    if (item == kFreeRadios) return L"radios";
    return kModuleKeys[item];
}

std::wstring Number(float v) {
    wchar_t text[32];
    swprintf(text, 32, L"%.1f", v);
    std::wstring t = text;
    if (t.size() > 2 && t.compare(t.size() - 2, 2, L".0") == 0) t.resize(t.size() - 2);
    return t;
}

std::wstring FreeLayoutText(const ModuleSet& mods) {
    if (!mods.free) return L"";
    std::wstring text = Number(mods.freeW) + L"," + Number(mods.freeH) + L"," + std::to_wstring(mods.freeScale);
    for (int i = 0; i < kFreeItems; ++i) {
        const FreeBox& b = mods.box[i];
        if (b.w <= 0 || b.h <= 0) continue;
        text += L"|" + std::wstring(FreeItemKey(i)) + L":" + Number(b.x) + L"," + Number(b.y) + L"," + Number(b.w) + L"," +
                Number(b.h);
    }
    return text;
}

// 读不出（空的、区域大小不对）就不是自由布局
void ParseFreeLayout(const std::wstring& text, ModuleSet& mods) {
    mods.free = false;
    mods.freeW = mods.freeH = 0;
    std::fill(mods.box, mods.box + kFreeItems, FreeBox());
    std::vector<std::wstring> parts;
    for (size_t start = 0; start < text.size();) {
        size_t end = text.find(L'|', start);
        if (end == std::wstring::npos) end = text.size();
        parts.push_back(ToLower(text.substr(start, end - start)));
        start = end + 1;
    }
    auto readValues = [](const wchar_t* p, std::initializer_list<float*> values) {
        int count = 0;
        for (float* value : values) {
            wchar_t* end = nullptr;
            const float parsed = std::wcstof(p, &end);
            if (end == p || !std::isfinite(parsed)) break;
            *value = parsed;
            ++count;
            if (*end != L',') break;
            p = end + 1;
        }
        return count;
    };
    float scale = 0;
    if (parts.empty() || readValues(parts[0].c_str(), {&mods.freeW, &mods.freeH, &scale}) < 2 ||
        mods.freeW < 8 || mods.freeH < 8 || mods.freeW > 20000 || mods.freeH > 20000)
        return;
    mods.freeScale = scale >= kMinIconSize && scale <= kMaxIconSize
                         ? static_cast<int>(std::lround(scale))
                         : g_settings.iconSize;
    for (size_t i = 1; i < parts.size(); ++i) {
        size_t colon = parts[i].find(L':');
        if (colon == std::wstring::npos) continue;
        std::wstring key = parts[i].substr(0, colon);
        int item = -1;
        for (int k = 0; k < kFreeItems; ++k)
            if (key == FreeItemKey(k)) item = k;
        FreeBox b;
        if (item < 0 || readValues(parts[i].c_str() + colon + 1, {&b.x, &b.y, &b.w, &b.h}) != 4) continue;
        if (std::abs(b.x) <= 20000 && std::abs(b.y) <= 20000 && b.w > 0 && b.w <= 20000 && b.h > 0 && b.h <= 20000)
            mods.box[item] = b;
    }
    mods.free = true;
}

}  // namespace

// 一份布局：“show=显示的开关;order=顺序;scale=大小;free=自由布局”，开关用设置文件里的键名
std::wstring ModuleSetText(const ModuleSet& mods) {
    std::wstring show;
    for (const ModuleKey& k : kModuleSetKeys)
        if (mods.*k.item) show += (show.empty() ? L"" : L",") + std::wstring(k.key);
    std::wstring hide;
    for (const AppModuleKey& k : kAppModuleKeys)
        if (!(mods.*k.item)) hide += (hide.empty() ? L"" : L",") + std::wstring(k.name);
    return L"show=" + show + L";order=" + ModuleOrderText(mods.order) + L";scale=" + ModuleScaleText(mods.scale) +
           L";free=" + FreeLayoutText(mods) + (hide.empty() ? L"" : L";hide=" + hide);
}

bool ParseModuleSetText(const std::wstring& text, ModuleSet& mods) {
    if (text.compare(0, 5, L"show=") != 0) return false;
    ModuleSet out;
    for (size_t start = 0; start < text.size();) {
        size_t end = text.find(L';', start);
        if (end == std::wstring::npos) end = text.size();
        std::wstring part = text.substr(start, end - start);
        start = end + 1;
        size_t eq = part.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring key = part.substr(0, eq), value = part.substr(eq + 1);
        if (key == L"show") {
            for (const ModuleKey& k : kModuleSetKeys) out.*k.item = false;
            ForEachPart(value, [&](const std::wstring& name) {
                for (const ModuleKey& k : kModuleSetKeys)
                    if (name == ToLower(k.key) || (k.oldKey && name == ToLower(k.oldKey))) out.*k.item = true;
            });
        } else if (key == L"order") {
            ParseModuleOrder(value, out.order);
        } else if (key == L"scale") {
            ParseModuleScale(value, out.scale);
        } else if (key == L"free") {
            ParseFreeLayout(value, out);
        } else if (key == L"hide") {
            ForEachPart(value, [&](const std::wstring& name) {
                for (const AppModuleKey& k : kAppModuleKeys)
                    if (name == k.name) out.*k.item = false;
            });
        }
    }
    mods = out;
    return true;
}

const Settings& ThreeBarDefaults() {
    static const Settings defaults = [] {
        Settings st;
        st.popupScale = 80;
        st.popupRadius = 18;
        st.popupLength = 719;
        st.popupAlign = kAlignCustom;
        st.popupOffset = 504;
        st.sideBar[kSideLeft - kSideLeft] = {kAlignSystem, 500, 614, 18};
        st.sideBar[kSideRight - kSideLeft] = {kAlignCustom, 479, 614, 18};
        st.iconSize = 80;
        st.iconGap = 9;
        st.clockSeconds = true;
        ParseModuleSetText(
            L"show=VolumeCapsule,BrightCapsule;free=912.2,100.3,80"
            L"|start:0,12.5,89.8,87.8|windows:95.8,11.5,816.4,88.8|tray:1073.7,26.2,48,48"
            L"|media:761.2,7.1,102.5,93.2|clock:869.7,1.9,81.8,53.4"
            L"|volume:959.3,0,33.3,100.3|brightness:994.7,0.4,37.5,98.2"
            L"|levels:1127.7,28.9,450,42.5|radios:869.7,62.1,89.6,35.4", st.modules[kSideBottom]);
        ParseModuleSetText(
            L"show=TrayIcons;free=134,867.4,80|start:0,0,70.5,70.5|windows:0,81.7,70.5,679.4"
            L"|tray:17.1,0,99.8,863.2|battery:0,772.4,70.5,45|clock:0,817.4,70.5,50;hide=start,windows",
            st.modules[kSideLeft]);
        ParseModuleSetText(
            L"show=ShowVolume,ShowBrightness,ShowRadios,ShowMedia,ShowIme,ShowClock;free=167.5,438.2,80"
            L"|start:11.8,435.7,70.5,70.5|windows:34.3,389.8,48,344.2|tray:50.6,-217.7,99.8,863.2"
            L"|media:0,0,167.5,173.4|ime:0,173.4,82.2,50.8|battery:33.5,554.7,70.5,45"
            L"|clock:0,359,77.1,79.2|levels:88.2,180.3,79.3,257.9|radios:0,224.2,88.2,134.8;hide=start,windows",
            st.modules[kSideRight]);
        return st;
    }();
    return defaults;
}

// 三边和单栏共用布局。只有仍在使用原始布局时才自动套用三边默认值。
bool ApplyThreeBarDefaultsIfPristine(Settings& st) {
    const Settings original;
    const int radius = DefaultPopupRadius(st.glassStyle);
    if (st.popupScale != original.popupScale || st.popupAlign != original.popupAlign ||
        st.popupOffset != original.popupOffset || st.popupLength != original.popupLength ||
        st.popupRadius != radius || st.iconSize != original.iconSize || st.iconGap != original.iconGap ||
        st.clockSeconds != original.clockSeconds)
        return false;
    for (const SideBarPlacement& bar : st.sideBar)
        if (bar.align != kAlignSystem || bar.offset != 500 || bar.length != 0 || bar.radius != radius)
            return false;
    const std::wstring originalModules = ModuleSetText(original.modules[kSideBottom]);
    for (const ModuleSet& modules : st.modules)
        if (ModuleSetText(modules) != originalModules) return false;

    const Settings& defaults = ThreeBarDefaults();
    std::copy_n(defaults.modules, kSideCount, st.modules);
    st.popupScale = defaults.popupScale;
    st.popupRadius = defaults.popupRadius;
    st.popupLength = defaults.popupLength;
    st.popupAlign = defaults.popupAlign;
    st.popupOffset = defaults.popupOffset;
    std::copy_n(defaults.sideBar, kSideCount - 1, st.sideBar);
    st.iconSize = defaults.iconSize;
    st.iconGap = defaults.iconGap;
    st.clockSeconds = defaults.clockSeconds;
    for (ScreenPlace& place : st.screens) {
        if (place.edge == kEdgeAll && place.align == kAlignSystem && place.offset == original.popupOffset) {
            place.align = defaults.popupAlign;
            place.offset = defaults.popupOffset;
        }
    }
    return true;
}

namespace {

void LoadSideBars(Settings& st, const std::wstring& file, const ModuleSet& legacy,
                  const std::wstring& legacySaved, const SideBarPlacement& legacyPlacement) {
    std::vector<wchar_t> buf(32768);
    for (int side : {kSideLeft, kSideRight}) {
        auto text = [&](const wchar_t* key, const wchar_t* fallback) {
            GetPrivateProfileStringW(L"General", EdgeKey(side, key).c_str(), fallback,
                                     buf.data(), static_cast<DWORD>(buf.size()), file.c_str());
            return std::wstring(buf.data());
        };
        auto value = [&](const wchar_t* key, int fallback) {
            return static_cast<int>(GetPrivateProfileIntW(L"General", EdgeKey(side, key).c_str(), fallback, file.c_str()));
        };
        st.modules[side] = legacy;
        ParseModuleSetText(text(L"Layout", L""), st.modules[side]);
        st.savedLayout[side] = text(L"SavedLayout", legacySaved.c_str());

        // 旧版只显示单个侧栏时，该栏用的是主栏的大小和位置。
        SideBarPlacement fallback = st.popupEdge == side
                                         ? SideBarPlacement{st.popupAlign, st.popupOffset, st.popupLength, st.popupRadius}
                                         : legacyPlacement;
        SideBarPlacement& bar = st.sideBar[side - kSideLeft];
        int align = value(L"Align", fallback.align);
        bar.align = align == kAlignCustom ? kAlignCustom : kAlignSystem;
        bar.offset = ClampOffset(value(L"Offset", fallback.offset));
        bar.length = std::clamp(value(L"Length", fallback.length), 0, kMaxPopupLength);
        bar.radius = std::clamp(value(L"Radius", fallback.radius), 0, kMaxPopupRadius);
    }
}

void SaveSideBars(const Settings& st, const std::wstring& file) {
    for (int side : {kSideLeft, kSideRight}) {
        auto write = [&](const wchar_t* key, const std::wstring& value) {
            WritePrivateProfileStringW(L"General", EdgeKey(side, key).c_str(), value.c_str(), file.c_str());
        };
        const SideBarPlacement& bar = st.sideBar[side - kSideLeft];
        write(L"Layout", ModuleSetText(st.modules[side]));
        write(L"SavedLayout", st.savedLayout[side]);
        write(L"Align", std::to_wstring(bar.align));
        write(L"Offset", std::to_wstring(bar.offset));
        write(L"Length", std::to_wstring(bar.length));
        write(L"Radius", std::to_wstring(bar.radius));
    }
}

}  // namespace

namespace {
constexpr wchar_t kHiddenTrayKey[] = L"HiddenTrayIcons";
constexpr wchar_t kTrayOrderKey[] = L"TrayIconOrder";
constexpr const wchar_t* kLegacyTrayFilterKeys[] = {L"TrayFilter", L"TrayApps"};
constexpr size_t kHiddenTrayLimit = 32768;

bool WriteTrayList(const wchar_t* key, const std::vector<std::wstring>& icons, const std::wstring& file) {
    std::wstring text;
    for (const auto& icon : icons) {
        if (!text.empty()) text += L'>';
        text += icon;
    }
    return text.size() < kHiddenTrayLimit - 1 &&
           WritePrivateProfileStringW(L"General", key, text.c_str(), file.c_str()) != FALSE;
}
}  // namespace

bool SaveHiddenTrayIcons(std::vector<std::wstring> icons) {
    SettingsFileGuard guard;
    EnsureUnicodeIni();
    if (!WriteTrayList(kHiddenTrayKey, icons, SettingsFile())) {
        Log(L"托盘：无法保存拖出隐藏的图标");
        return false;
    }
    g_settings.hiddenTrayIcons = std::move(icons);
    return true;
}

bool SaveTrayOrder(std::vector<std::wstring> icons) {
    SettingsFileGuard guard;
    EnsureUnicodeIni();
    if (!WriteTrayList(kTrayOrderKey, icons, SettingsFile())) return false;
    g_settings.trayOrder = std::move(icons);
    return true;
}

void LoadSettings() {
    SettingsFileGuard guard;
    EnsureUnicodeIni();
    std::wstring f = SettingsFile();
    std::vector<wchar_t> buf(32768);
    GetPrivateProfileStringW(L"General", L"Enhancements", L"", buf.data(), static_cast<DWORD>(buf.size()), f.c_str());
    if (!ParseEnhancements(buf.data(), g_settings.extra)) g_settings.extra = Enhancements{};
    g_settings.autoHideOnFullscreen = GetPrivateProfileIntW(L"General", L"AutoHideOnFullscreen", 1, f.c_str()) != 0;
    g_settings.alwaysHideTaskbar = GetPrivateProfileIntW(L"General", L"AlwaysHideTaskbar", 0, f.c_str()) != 0;
    g_settings.longPressPopup = GetPrivateProfileIntW(L"General", L"LongPressPopup", 1, f.c_str()) != 0;
    int ms = static_cast<int>(GetPrivateProfileIntW(L"General", L"LongPressMs", kDefaultLongPressMs, f.c_str()));
    g_settings.longPressMs = std::max(kMinLongPressMs, std::min(ms, kMaxLongPressMs));
    g_settings.showPinnedApps = GetPrivateProfileIntW(L"General", L"ShowPinnedApps", 1, f.c_str()) != 0;
    g_settings.groupWindows = GetPrivateProfileIntW(L"General", L"GroupWindows", 1, f.c_str()) != 0;
    g_settings.rankByUsage = GetPrivateProfileIntW(L"General", L"RankByUsage", 1, f.c_str()) != 0;
    g_settings.previewDelayMs = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"General", L"PreviewDelayMs", 400, f.c_str())), 0, 1500);
    g_settings.trayPinnedOnly = GetPrivateProfileIntW(L"General", L"TrayPinnedOnly", 0, f.c_str()) != 0;
    g_settings.trayColumns = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"General", L"TrayColumns", 0, f.c_str())), 0, 16);
    ModuleSet legacySide;
    for (const ModuleKey& k : kModuleSetKeys) {
        int def = k.oldKey ? static_cast<int>(GetPrivateProfileIntW(L"General", k.oldKey, k.def, f.c_str())) : k.def;
        bool bottom = GetPrivateProfileIntW(L"General", k.key, def, f.c_str()) != 0;
        g_settings.modules[kSideBottom].*k.item = bottom;
        int sideDef = !k.sideFollows ? k.def
                      : k.oldKey ? static_cast<int>(GetPrivateProfileIntW(L"General", SideKey(k.oldKey).c_str(), bottom, f.c_str()))
                                 : bottom;
        legacySide.*k.item = GetPrivateProfileIntW(L"General", SideKey(k.key).c_str(), sideDef, f.c_str()) != 0;
    }
    for (const AppModuleKey& k : kAppModuleKeys) {
        g_settings.modules[kSideBottom].*k.item = GetPrivateProfileIntW(L"General", k.key, 1, f.c_str()) != 0;
        legacySide.*k.item = GetPrivateProfileIntW(L"General", SideKey(k.key).c_str(), 1, f.c_str()) != 0;
    }
    g_settings.clockSeconds = GetPrivateProfileIntW(L"General", L"ClockSeconds", 0, f.c_str()) != 0;
    g_settings.clockWeekday = GetPrivateProfileIntW(L"General", L"ClockWeekday", 0, f.c_str()) != 0;
    g_settings.clockDate = GetPrivateProfileIntW(L"General", L"ClockDate", 1, f.c_str()) != 0;
    g_settings.showTitle = GetPrivateProfileIntW(L"General", L"ShowTitle", 1, f.c_str()) != 0;
    g_settings.iconSize = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"General", L"IconSize", 100, f.c_str())),
                                     kMinIconSize, kMaxIconSize);
    g_settings.iconGap = std::clamp(
        static_cast<int>(GetPrivateProfileIntW(L"General", L"IconGap", kDefaultIconGap, f.c_str())), 0, kMaxIconGap);
    g_settings.flashAlert = GetPrivateProfileIntW(L"General", L"FlashAlert", 1, f.c_str()) != 0;
    g_settings.edgePopup = GetPrivateProfileIntW(L"General", L"EdgePopup", 0, f.c_str()) != 0;
    g_settings.trayStyle = GetPrivateProfileIntW(L"General", L"TrayStyle", kTrayStacked, f.c_str()) == kTrayRow ? kTrayRow : kTrayStacked;
    int scale = static_cast<int>(GetPrivateProfileIntW(L"General", L"PopupScale", kDefaultPopupScale, f.c_str()));
    int edge = static_cast<int>(GetPrivateProfileIntW(L"General", L"PopupEdge", kEdgeBottom, f.c_str()));
    g_settings.popupEdge = edge >= kEdgeBottom && edge <= kEdgeAll ? edge : kEdgeBottom;
    int align = static_cast<int>(GetPrivateProfileIntW(L"General", L"PopupAlign", kAlignSystem, f.c_str()));
    g_settings.popupAlign = align >= kAlignSystem && align <= kAlignCustom ? align : kAlignSystem;
    g_settings.popupOffset = ClampOffset(static_cast<int>(GetPrivateProfileIntW(L"General", L"PopupOffset", 500, f.c_str())));
    g_settings.popupMonitor =
        GetPrivateProfileIntW(L"General", L"PopupMonitor", kPopupAtCursor, f.c_str()) == kPopupAtActive ? kPopupAtActive
                                                                                                       : kPopupAtCursor;
    g_settings.popupPerScreen = GetPrivateProfileIntW(L"General", L"PopupPerScreen", 0, f.c_str()) != 0;
    g_settings.keepOtherTaskbars = GetPrivateProfileIntW(L"General", L"KeepOtherTaskbars", 1, f.c_str()) != 0;
    int windows = static_cast<int>(GetPrivateProfileIntW(L"General", L"PopupWindows", kWindowsSystem, f.c_str()));
    g_settings.popupWindows = windows == kWindowsAll || windows == kWindowsOwnScreen ? windows : kWindowsSystem;
    g_settings.markScreens = GetPrivateProfileIntW(L"General", L"MarkScreens", 1, f.c_str()) != 0;
    g_settings.brightnessAllScreens = GetPrivateProfileIntW(L"General", L"BrightnessAllScreens", 0, f.c_str()) != 0;
    // 没设过语言：新装的跟随系统；以前用过的（设置文件里已经有东西，哪怕只有程序自己记的状态）保持原来的中文界面。
    // 马上记下来，不然新装的用过一次、设置文件里有了东西，下次启动就被当成以前用过的
    int language = static_cast<int>(GetPrivateProfileIntW(L"General", L"Language", -1, f.c_str()));
    if (language < kLangSystem || language > kLangEnglish) {
        wchar_t sections[64] = {};
        bool upgraded = GetPrivateProfileSectionNamesW(sections, ARRAYSIZE(sections), f.c_str()) > 0;
        language = upgraded ? kLangChinese : kLangSystem;
        WritePrivateProfileStringW(L"General", L"Language", std::to_wstring(language).c_str(), f.c_str());
    }
    g_settings.language = language;
    SetUiEnglish(LanguageIsEnglish(g_settings.language));
    g_settings.popupScale = std::max(kMinPopupScale, std::min(scale, kMaxPopupScale));
    g_debugLog = GetPrivateProfileIntW(L"General", L"DebugLog", 0, f.c_str()) != 0;
    g_settings.runAsAdmin = GetPrivateProfileIntW(L"General", L"RunAsAdmin", 0, f.c_str()) != 0;
    g_settings.checkUpdates = GetPrivateProfileIntW(L"General", L"CheckUpdates", 0, f.c_str()) != 0;
    g_settings.keepFloatsOnTop = GetPrivateProfileIntW(L"General", L"KeepFloatsOnTop", 1, f.c_str()) != 0;
    g_settings.pinTopmost = GetPrivateProfileIntW(L"General", L"PinTopmost", 0, f.c_str()) != 0;
    int style = static_cast<int>(GetPrivateProfileIntW(L"General", L"GlassStyle", kGlassLiquid, f.c_str()));
    g_settings.glassStyle = style == 1 || style == 2 ? kGlassWin11 : kGlassLiquid;  // 1 是以前的毛玻璃，2 是上一版的 Win11 原版
    int radius = static_cast<int>(GetPrivateProfileIntW(L"General", L"PopupRadius", DefaultPopupRadius(g_settings.glassStyle), f.c_str()));
    g_settings.popupRadius = std::max(0, std::min(radius, kMaxPopupRadius));
    int length = static_cast<int>(GetPrivateProfileIntW(L"General", L"PopupLength", 0, f.c_str()));
    g_settings.popupLength = std::max(0, std::min(length, kMaxPopupLength));
    int theme = static_cast<int>(GetPrivateProfileIntW(L"General", L"Theme", kThemeSystem, f.c_str()));
    g_settings.theme = theme == kThemeLight || theme == kThemeDark ? theme : kThemeSystem;
    g_settings.glassTransparency = std::clamp(
        static_cast<int>(GetPrivateProfileIntW(L"General", L"GlassTransparency", kDefaultGlassTransparency, f.c_str())), 0, 100);
    auto text = [&](const wchar_t* key, const wchar_t* fallback = L"") {
        GetPrivateProfileStringW(L"General", key, fallback, buf.data(), static_cast<DWORD>(buf.size()), f.c_str());
        return std::wstring(buf.data());
    };
    int* bottomOrder = g_settings.modules[kSideBottom].order;
    ParseModuleOrder(text(L"ModuleOrder"), bottomOrder);
    std::wstring sideOrder = text(SideKey(L"ModuleOrder").c_str());
    if (sideOrder.empty())
        std::copy(bottomOrder, bottomOrder + kModuleCount, legacySide.order);
    else
        ParseModuleOrder(sideOrder, legacySide.order);
    // 大小：侧边那份没写过（键不在）时跟着底部
    ParseModuleScale(text(L"ModuleScale"), g_settings.modules[kSideBottom].scale);
    wchar_t probe[4];
    DWORD got = GetPrivateProfileStringW(L"General", SideKey(L"ModuleScale").c_str(), L"\x01", probe, 4, f.c_str());
    bool sideScale = !(got == 1 && probe[0] == L'\x01');
    ParseModuleScale(text((sideScale ? SideKey(L"ModuleScale") : std::wstring(L"ModuleScale")).c_str()),
                     legacySide.scale);
    // 自由布局：底部和侧边排的方向不一样，侧边没写过就不是自由布局
    ParseFreeLayout(text(L"FreeLayout"), g_settings.modules[kSideBottom]);
    ParseFreeLayout(text(SideKey(L"FreeLayout").c_str()), legacySide);
    g_settings.savedLayout[kSideBottom] = text(L"SavedLayout");
    SideBarPlacement legacyPlacement;
    legacyPlacement.align = static_cast<int>(GetPrivateProfileIntW(L"General", L"SecondAlign", kAlignSystem, f.c_str()));
    legacyPlacement.offset = static_cast<int>(GetPrivateProfileIntW(L"General", L"SecondOffset", 500, f.c_str()));
    legacyPlacement.length = static_cast<int>(GetPrivateProfileIntW(L"General", L"SecondLength", 0, f.c_str()));
    legacyPlacement.radius = static_cast<int>(GetPrivateProfileIntW(L"General", L"SecondRadius", g_settings.popupRadius, f.c_str()));
    LoadSideBars(g_settings, f, legacySide, text(SideKey(L"SavedLayout").c_str()), legacyPlacement);
    g_settings.customTint = GetPrivateProfileIntW(L"General", L"CustomTint", 0, f.c_str()) != 0;
    g_settings.tintColor = ParseColor(text(L"TintColor"), RGB(32, 32, 36));
    g_settings.customAccent = GetPrivateProfileIntW(L"General", L"CustomAccent", 0, f.c_str()) != 0;
    g_settings.accentColor = ParseColor(text(L"AccentColor"), RGB(0, 120, 212));
    for (int id = 0; id < kHotkeyCount; ++id) {
        GetPrivateProfileStringW(L"General", kHotkeyKeys[id], L"", buf.data(), static_cast<DWORD>(buf.size()), f.c_str());
        g_settings.hotkey[id] = ParseHotkey(buf.data());
        std::wstring hold = std::wstring(kHotkeyKeys[id]) + L"Hold";
        g_settings.hotkeyHold[id] = GetPrivateProfileIntW(L"General", hold.c_str(), 0, f.c_str()) != 0;
        // 没设过的话用长按 Win 的时长（以前长按的快捷键和它共用）
        int holdMs = static_cast<int>(GetPrivateProfileIntW(L"General", (hold + L"Ms").c_str(), g_settings.longPressMs, f.c_str()));
        g_settings.hotkeyHoldMs[id] = std::max(kMinLongPressMs, std::min(holdMs, kMaxLongPressMs));
    }
    auto loadList = [&](const wchar_t* key, std::vector<std::wstring>& apps) {
        GetPrivateProfileStringW(L"General", key, L"", buf.data(), static_cast<DWORD>(buf.size()), f.c_str());
        apps.clear();
        std::wstring list = buf.data();
        for (size_t start = 0; start <= list.size();) {
            size_t end = list.find(L';', start);
            if (end == std::wstring::npos) end = list.size();
            std::wstring name = NormalizeExeName(list.substr(start, end - start));
            if (!name.empty() && !InAppList(apps, name)) apps.push_back(name);
            start = end + 1;
        }
    };
    loadList(L"ExcludeApps", g_settings.excludeApps);
    loadList(L"IncludeApps", g_settings.includeApps);
    auto readTrayList = [&](const wchar_t* key, std::vector<std::wstring>& items) {
        items.clear();
        DWORD length = GetPrivateProfileStringW(L"General", key, L"", buf.data(), static_cast<DWORD>(buf.size()), f.c_str());
        if (length >= buf.size() - 1) return;
        const std::wstring text(buf.data(), length);
        for (size_t begin = 0; begin < text.size();) {
            size_t end = text.find(L'>', begin);
            if (end == std::wstring::npos) end = text.size();
            if (end > begin) items.push_back(text.substr(begin, end - begin));
            begin = end + 1;
        }
    };
    readTrayList(kHiddenTrayKey, g_settings.hiddenTrayIcons);
    readTrayList(kTrayOrderKey, g_settings.trayOrder);
    // 不隐藏任务栏的屏幕（MonitorKey），用 ; 隔开
    GetPrivateProfileStringW(L"General", L"NoHideScreens", L"", buf.data(), static_cast<DWORD>(buf.size()), f.c_str());
    g_settings.noHideScreens.clear();
    std::wstring screens = buf.data();
    for (size_t start = 0; start < screens.size();) {
        size_t end = screens.find(L';', start);
        if (end == std::wstring::npos) end = screens.size();
        std::wstring key = ToLower(screens.substr(start, end - start));
        if (!key.empty() && !InAppList(g_settings.noHideScreens, key)) g_settings.noHideScreens.push_back(key);
        start = end + 1;
    }
    // 每块屏幕的位置和对齐：屏幕|边|对齐|自定义位置（以前的版本没有最后一项），用 ; 隔开
    GetPrivateProfileStringW(L"General", L"ScreenPlaces", L"", buf.data(), static_cast<DWORD>(buf.size()), f.c_str());
    g_settings.screens.clear();
    std::wstring places = buf.data();
    for (size_t start = 0; start < places.size();) {
        size_t end = places.find(L';', start);
        if (end == std::wstring::npos) end = places.size();
        std::wstring item = places.substr(start, end - start);
        size_t a = item.find(L'|'), b = a == std::wstring::npos ? a : item.find(L'|', a + 1);
        if (b != std::wstring::npos && a > 0) {
            ScreenPlace p;
            p.key = ToLower(item.substr(0, a));
            size_t c = item.find(L'|', b + 1);
            const int screenEdge = _wtoi(item.substr(a + 1, b - a - 1).c_str());
            const int screenAlign = _wtoi(item.substr(b + 1, c - b - 1).c_str());
            p.edge = screenEdge >= kEdgeBottom && screenEdge <= kEdgeAll ? screenEdge : kEdgeBottom;
            p.align = screenAlign >= kAlignSystem && screenAlign <= kAlignCustom ? screenAlign : kAlignSystem;
            if (c != std::wstring::npos) p.offset = ClampOffset(_wtoi(item.substr(c + 1).c_str()));
            if (!FindScreenPlace(g_settings.screens, p.key)) g_settings.screens.push_back(p);
        }
        start = end + 1;
    }
    // 只有记录了三边位置、还未写入布局的配置才使用默认值。
    const bool threeBars = g_settings.popupEdge == kEdgeAll ||
        (g_settings.popupPerScreen && std::any_of(g_settings.screens.begin(), g_settings.screens.end(),
            [](const ScreenPlace& place) { return place.edge == kEdgeAll; }));
    if (threeBars && text(L"FreeLayout", L"\x01") == L"\x01")
        ApplyThreeBarDefaultsIfPristine(g_settings);
}

void SaveSettings() {
    SettingsFileGuard guard;
    EnsureUnicodeIni();
    std::wstring f = SettingsFile();
    SaveEnhancements(f);
    WritePrivateProfileStringW(L"General", L"AutoHideOnFullscreen", g_settings.autoHideOnFullscreen ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"AlwaysHideTaskbar", g_settings.alwaysHideTaskbar ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"LongPressPopup", g_settings.longPressPopup ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"LongPressMs", std::to_wstring(g_settings.longPressMs).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"ShowPinnedApps", g_settings.showPinnedApps ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"GroupWindows", g_settings.groupWindows ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"RankByUsage", g_settings.rankByUsage ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"PreviewDelayMs", std::to_wstring(g_settings.previewDelayMs).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"TrayPinnedOnly", g_settings.trayPinnedOnly ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"TrayColumns", std::to_wstring(g_settings.trayColumns).c_str(), f.c_str());
    for (const ModuleKey& k : kModuleSetKeys)
        WritePrivateProfileStringW(L"General", k.key, g_settings.modules[kSideBottom].*k.item ? L"1" : L"0", f.c_str());
    for (const AppModuleKey& k : kAppModuleKeys)
        WritePrivateProfileStringW(L"General", k.key, g_settings.modules[kSideBottom].*k.item ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"ClockSeconds", g_settings.clockSeconds ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"ClockWeekday", g_settings.clockWeekday ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"ClockDate", g_settings.clockDate ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"ModuleOrder", ModuleOrderText(g_settings.modules[kSideBottom].order).c_str(),
                               f.c_str());
    WritePrivateProfileStringW(L"General", L"ModuleScale", ModuleScaleText(g_settings.modules[kSideBottom].scale).c_str(),
                               f.c_str());
    WritePrivateProfileStringW(L"General", L"FreeLayout", FreeLayoutText(g_settings.modules[kSideBottom]).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"SavedLayout", g_settings.savedLayout[kSideBottom].c_str(), f.c_str());
    SaveSideBars(g_settings, f);
    WritePrivateProfileStringW(L"General", L"ShowTitle", g_settings.showTitle ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"IconSize", std::to_wstring(g_settings.iconSize).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"IconGap", std::to_wstring(g_settings.iconGap).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"CustomTint", g_settings.customTint ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"TintColor", ColorText(g_settings.tintColor).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"CustomAccent", g_settings.customAccent ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"AccentColor", ColorText(g_settings.accentColor).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"FlashAlert", g_settings.flashAlert ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"EdgePopup", g_settings.edgePopup ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"TrayStyle", std::to_wstring(g_settings.trayStyle).c_str(), f.c_str());
    for (const wchar_t* key : kLegacyTrayFilterKeys) WritePrivateProfileStringW(L"General", key, nullptr, f.c_str());
    WritePrivateProfileStringW(L"General", L"PopupScale", std::to_wstring(g_settings.popupScale).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"PopupEdge", std::to_wstring(g_settings.popupEdge).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"PopupAlign", std::to_wstring(g_settings.popupAlign).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"PopupOffset", std::to_wstring(g_settings.popupOffset).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"PopupMonitor", std::to_wstring(g_settings.popupMonitor).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"PopupPerScreen", g_settings.popupPerScreen ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"KeepOtherTaskbars", g_settings.keepOtherTaskbars ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"PopupWindows", std::to_wstring(g_settings.popupWindows).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"MarkScreens", g_settings.markScreens ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"BrightnessAllScreens", g_settings.brightnessAllScreens ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"Language", std::to_wstring(g_settings.language).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"DebugLog", g_debugLog ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"RunAsAdmin", g_settings.runAsAdmin ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"CheckUpdates", g_settings.checkUpdates ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"KeepFloatsOnTop", g_settings.keepFloatsOnTop ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"PinTopmost", g_settings.pinTopmost ? L"1" : L"0", f.c_str());
    WritePrivateProfileStringW(L"General", L"GlassStyle", std::to_wstring(g_settings.glassStyle).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"PopupRadius", std::to_wstring(g_settings.popupRadius).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"PopupLength", std::to_wstring(g_settings.popupLength).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"Theme", std::to_wstring(g_settings.theme).c_str(), f.c_str());
    WritePrivateProfileStringW(L"General", L"GlassTransparency", std::to_wstring(g_settings.glassTransparency).c_str(), f.c_str());
    for (int id = 0; id < kHotkeyCount; ++id) {
        WritePrivateProfileStringW(L"General", kHotkeyKeys[id], HotkeyText(g_settings.hotkey[id]).c_str(), f.c_str());
        std::wstring hold = std::wstring(kHotkeyKeys[id]) + L"Hold";
        WritePrivateProfileStringW(L"General", hold.c_str(), g_settings.hotkeyHold[id] ? L"1" : L"0", f.c_str());
        WritePrivateProfileStringW(L"General", (hold + L"Ms").c_str(), std::to_wstring(g_settings.hotkeyHoldMs[id]).c_str(),
                                   f.c_str());
    }
    auto saveList = [&](const wchar_t* key, const std::vector<std::wstring>& apps) {
        std::wstring text;
        for (const std::wstring& name : apps) text += (text.empty() ? L"" : L";") + name;
        WritePrivateProfileStringW(L"General", key, text.c_str(), f.c_str());
    };
    saveList(L"ExcludeApps", g_settings.excludeApps);
    saveList(L"IncludeApps", g_settings.includeApps);
    saveList(L"NoHideScreens", g_settings.noHideScreens);
    WriteTrayList(kHiddenTrayKey, g_settings.hiddenTrayIcons, f);
    WriteTrayList(kTrayOrderKey, g_settings.trayOrder, f);
    std::wstring places;
    for (const ScreenPlace& p : g_settings.screens)
        places += (places.empty() ? L"" : L";") + p.key + L"|" + std::to_wstring(p.edge) + L"|" + std::to_wstring(p.align) +
                  L"|" + std::to_wstring(p.offset);
    WritePrivateProfileStringW(L"General", L"ScreenPlaces", places.c_str(), f.c_str());
}

namespace {

// 外观方案里存的键（和 [General] 里的同名）：材质、颜色、大小、模块、时钟、位置
const wchar_t* const kLookKeys[] = {
    L"GlassStyle",  L"Theme",       L"GlassTransparency", L"PopupRadius", L"PopupScale",   L"PopupLength", L"IconSize",
    L"IconGap",     L"ShowTitle",   L"CustomTint",        L"TintColor",   L"CustomAccent", L"AccentColor", L"ModuleOrder",
    L"TrayIcons",   L"TrayStyle",   L"ShowMedia",         L"ShowIme",     L"ShowBattery",  L"ShowClock",   L"ClockSeconds",
    L"ClockWeekday", L"ClockDate",  L"ShowLevels",        L"ShowRadios",  L"PopupEdge",    L"PopupAlign",  L"PopupOffset",
    L"SideModuleOrder", L"SideTrayIcons", L"SideShowMedia", L"SideShowIme", L"SideShowBattery", L"SideShowClock",
    L"SideShowLevels",  L"SideShowRadios", L"PopupPerScreen", L"ScreenPlaces", L"ShowVolume", L"ShowBrightness",
    L"VolumeVertical", L"BrightVertical", L"SideShowVolume", L"SideShowBrightness", L"SideVolumeVertical", L"SideBrightVertical",
    L"ModuleScale", L"SideModuleScale", L"FreeLayout", L"SideFreeLayout", L"ShowStart", L"ShowWindows", L"SideShowStart",
    L"SideShowWindows", L"SecondAlign", L"SecondOffset", L"SecondLength", L"SecondRadius", L"VolumeCapsule", L"BrightCapsule",
    L"SideVolumeCapsule", L"SideBrightCapsule", L"TrayColumns"};

std::wstring LookSection(int slot) { return L"Look" + std::to_wstring(slot); }

// [General] 也常见于其它应用。至少有一个能导入的设置，才允许重置旧版备份中缺少的字段和方案。
bool RecognizedSetting(const std::wstring& key) {
    static const wchar_t* const other[] = {
        L"AlwaysHideTaskbar", L"AutoHideOnFullscreen", L"BrightnessAllScreens", L"CheckUpdates", L"EdgePopup",
        L"Enhancements", L"ExcludeApps", L"FlashAlert", L"GroupWindows", L"IncludeApps", L"KeepFloatsOnTop",
        L"KeepOtherTaskbars", L"Language", L"LongPressMs", L"LongPressPopup", L"MarkScreens", L"NoHideScreens",
        L"PinTopmost", L"PopupMonitor", L"PopupWindows", L"PreviewDelayMs", L"RankByUsage", L"SavedLayout",
        L"SideSavedLayout", L"LeftSavedLayout", L"RightSavedLayout", L"ShowPinnedApps", L"TrayPinnedOnly",
        kHiddenTrayKey, kTrayOrderKey};
    auto matches = [&](const wchar_t* name) { return _wcsicmp(name, key.c_str()) == 0; };
    if (std::any_of(std::begin(kLookKeys), std::end(kLookKeys), matches) ||
        std::any_of(std::begin(other), std::end(other), matches)) return true;
    for (const wchar_t* hotkey : kHotkeyKeys)
        if (matches(hotkey) || matches((std::wstring(hotkey) + L"Hold").c_str()) ||
            matches((std::wstring(hotkey) + L"HoldMs").c_str())) return true;
    for (const wchar_t* name : kSideLookKeys)
        if (matches(EdgeKey(kSideLeft, name).c_str()) || matches(EdgeKey(kSideRight, name).c_str())) return true;
    return false;
}

// 把外观方案的键从一节抄到另一节。没有的键（旧版本存的方案）在目标那节也删掉，读的时候用默认值（侧边的跟着底部）
void CopyLookKeys(const wchar_t* fromSection, const wchar_t* toSection) {
    std::wstring f = SettingsFile();
    std::vector<wchar_t> buf(32768);  // 每块屏幕的位置一条八十多个字，见过的屏幕多了很长
    wchar_t* value = buf.data();
    auto copy = [&](const wchar_t* key) {
        DWORD n = GetPrivateProfileStringW(fromSection, key, L"\x01", value, static_cast<DWORD>(buf.size()), f.c_str());
        bool missing = n == 1 && value[0] == L'\x01';
        // 旧方案未保存的分屏位置、托盘列数沿用当前设置。
        if (missing && (!wcscmp(key, L"PopupPerScreen") || !wcscmp(key, L"ScreenPlaces") || !wcscmp(key, L"TrayColumns")))
            return;
        WritePrivateProfileStringW(toSection, key, missing ? nullptr : value, f.c_str());
    };
    for (const wchar_t* key : kLookKeys) copy(key);
    for (int side : {kSideLeft, kSideRight})
        for (const wchar_t* key : kSideLookKeys) copy(EdgeKey(side, key).c_str());
}

bool SectionExists(const wchar_t* section, const std::wstring& file) {
    wchar_t buf[4] = {};
    return GetPrivateProfileSectionW(section, buf, ARRAYSIZE(buf), file.c_str()) > 0;
}

// 暂存文件与目标位于同一目录，完成全部写入后再替换，避免半途失败时丢掉原文件。
class StagedIni {
public:
    explicit StagedIni(const std::wstring& path) {
        wchar_t full[MAX_PATH]{};
        wchar_t* name = nullptr;
        const DWORD len = GetFullPathNameW(path.c_str(), ARRAYSIZE(full), full, &name);
        if (!len || len >= ARRAYSIZE(full) || !name) return;
        target_ = full;
        *name = L'\0';
        if (!GetTempFileNameW(full, L"tbp", 0, temp_)) temp_[0] = L'\0';
    }

    ~StagedIni() { if (*temp_) DeleteFileW(temp_); }
    StagedIni(const StagedIni&) = delete;
    StagedIni& operator=(const StagedIni&) = delete;

    const wchar_t* Path() const { return temp_; }

    bool Commit() {
        if (!MoveFileExW(temp_, target_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return false;
        temp_[0] = L'\0';
        return true;
    }

private:
    std::wstring target_;
    wchar_t temp_[MAX_PATH]{};
};

bool IsSameIni(const std::wstring& a, const std::wstring& b) {
    if (_wcsicmp(a.c_str(), b.c_str()) == 0) return true;
    auto identity = [](const std::wstring& path, BY_HANDLE_FILE_INFORMATION& info) {
        HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        const BOOL ok = GetFileInformationByHandle(file, &info);
        CloseHandle(file);
        return ok != FALSE;
    };
    BY_HANDLE_FILE_INFORMATION x{}, y{};
    return identity(a, x) && identity(b, y) && x.dwVolumeSerialNumber == y.dwVolumeSerialNumber &&
           x.nFileIndexHigh == y.nFileIndexHigh && x.nFileIndexLow == y.nFileIndexLow;
}

}  // namespace

std::vector<int> LookPresets() {
    SettingsFileGuard guard;
    std::vector<int> slots;
    std::wstring f = SettingsFile();
    for (int slot = 1; slot <= kMaxLookPresets; ++slot)
        if (SectionExists(LookSection(slot).c_str(), f)) slots.push_back(slot);
    return slots;
}

int SaveLookPreset(int slot) {
    SettingsFileGuard guard;
    if (slot <= 0) {
        std::vector<int> used = LookPresets();
        for (slot = 1; slot <= kMaxLookPresets && std::find(used.begin(), used.end(), slot) != used.end(); ++slot) {
        }
        if (slot > kMaxLookPresets) return 0;
    }
    SaveSettings();
    CopyLookKeys(L"General", LookSection(slot).c_str());
    Log(L"存了外观方案 %d", slot);
    return slot;
}

void ApplyLookPreset(int slot) {
    {
        SettingsFileGuard guard;
        if (!SectionExists(LookSection(slot).c_str(), SettingsFile())) return;
        SaveSettings();
        CopyLookKeys(LookSection(slot).c_str(), L"General");
        LoadSettings();
    }
    ApplySettings();
    Log(L"换上了外观方案 %d", slot);
}

void DeleteLookPreset(int slot) {
    SettingsFileGuard guard;
    WritePrivateProfileStringW(LookSection(slot).c_str(), nullptr, nullptr, SettingsFile().c_str());
}

bool ExportSettings(const std::wstring& path) {
    SettingsFileGuard guard;
    const std::wstring f = SettingsFile();
    if (IsSameIni(path, f)) return false;
    StagedIni staged(path);
    if (!*staged.Path() || !EnsureUnicodeIni(staged.Path())) return false;
    SaveSettings();
    // [State] 是本机运行状态，只备份 [General] 和外观方案。
    std::vector<wchar_t> buf(65536);
    std::vector<std::wstring> sections = {L"General"};
    for (int slot : LookPresets()) sections.push_back(LookSection(slot));
    for (const std::wstring& section : sections) {
        DWORD n = GetPrivateProfileSectionW(section.c_str(), buf.data(), static_cast<DWORD>(buf.size()), f.c_str());
        if (!n || n == buf.size() - 2 || !WritePrivateProfileSectionW(section.c_str(), buf.data(), staged.Path())) return false;
    }
    if (!staged.Commit()) return false;
    Log(L"导出了设置：%ls", path.c_str());
    return true;
}

bool ImportSettings(const std::wstring& path) {
    std::unique_lock<std::recursive_mutex> lock(s_settingsFileLock);
    std::vector<wchar_t> buf(65536);
    DWORD n = GetPrivateProfileSectionW(L"General", buf.data(), static_cast<DWORD>(buf.size()), path.c_str());
    if (n == 0 || n == buf.size() - 2) return false;  // 没有设置或设置节太长、已被截断
    bool recognized = false;
    for (const wchar_t* p = buf.data(); *p; p += wcslen(p) + 1) {
        const wchar_t* eq = wcschr(p, L'=');
        if (!eq || eq == p) continue;
        const std::wstring key(p, eq);
        if (!recognized) recognized = RecognizedSetting(key);
        if (!_wcsicmp(key.c_str(), L"Enhancements")) {
            Enhancements parsed;
            if (!ParseEnhancements(eq + 1, parsed)) return false;
        }
        if ((!_wcsicmp(key.c_str(), kHiddenTrayKey) || !_wcsicmp(key.c_str(), kTrayOrderKey)) &&
            wcslen(eq + 1) >= kHiddenTrayLimit - 1) return false;
    }
    if (!recognized) return false;
    const std::wstring active = SettingsFile();
    if (IsSameIni(path, active)) {
        LoadSettings();
        lock.unlock();
        ApplySettings();
        return true;
    }
    CreateDirectoryW(SettingsDir().c_str(), nullptr);
    StagedIni staged(active);
    const wchar_t* f = staged.Path();
    if (!*f || (!CopyFileW(active.c_str(), f, FALSE) && GetLastError() != ERROR_FILE_NOT_FOUND) ||
        !EnsureUnicodeIni(f)) return false;
    auto write = [f](const std::wstring& key, const wchar_t* value = nullptr) {
        return WritePrivateProfileStringW(L"General", key.c_str(), value, f) != FALSE;
    };
    for (int side : {kSideLeft, kSideRight}) {
        for (const wchar_t* key : kSideLookKeys)
            if (!write(EdgeKey(side, key))) return false;
        if (!write(EdgeKey(side, L"SavedLayout"))) return false;
    }
    for (const wchar_t* key : {L"SideSavedLayout", L"SecondAlign", L"SecondOffset", L"SecondLength", L"SecondRadius"})
        if (!write(key)) return false;
    // 旧版本导出的没有侧边那份：先删掉现在的，读的时候跟着导入的底部
    // 音量、亮度分开的开关也是：旧版本导出的只有 ShowLevels，删掉现在的才会照它
    for (const ModuleKey& k : kModuleSetKeys) {
        if (!write(SideKey(k.key)) || (k.oldKey && !write(k.key))) return false;
    }
    if (!write(SideKey(L"ModuleOrder"))) return false;
    for (const wchar_t* key : {L"ModuleScale", L"FreeLayout"})
        if (!write(key) || !write(SideKey(key))) return false;
    for (const AppModuleKey& k : kAppModuleKeys) {
        if (!write(k.key) || !write(SideKey(k.key))) return false;
    }
    // 快捷键也先删掉：旧版本导出的没有后加的几个，留着现在的可能和导入的撞上
    for (const wchar_t* key : kHotkeyKeys)
        for (const wchar_t* suffix : {L"", L"Hold", L"HoldMs"})
            if (!write(std::wstring(key) + suffix)) return false;
    // 旧备份可能有应用筛选或没有拖拽隐藏记录。
    for (const wchar_t* key : kLegacyTrayFilterKeys)
        if (!write(key)) return false;
    for (const wchar_t* key : {kHiddenTrayKey, kTrayOrderKey, L"TrayPinnedOnly", L"TrayColumns", L"GroupWindows",
                               L"RankByUsage", L"PreviewDelayMs", L"Enhancements"})
        if (!write(key)) return false;
    for (const wchar_t* p = buf.data(); *p; p += wcslen(p) + 1) {
        std::wstring line = p;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos || eq == 0) continue;
        std::wstring key = line.substr(0, eq);
        if (std::any_of(std::begin(kLegacyTrayFilterKeys), std::end(kLegacyTrayFilterKeys),
                        [&](const wchar_t* legacy) { return _wcsicmp(key.c_str(), legacy) == 0; }))
            continue;
        // 以管理员身份运行要配合计划任务、UAC，诊断日志是排查问题时临时开的：都跟着这台电脑，不导入
        if (_wcsicmp(key.c_str(), L"RunAsAdmin") == 0 || _wcsicmp(key.c_str(), L"DebugLog") == 0) continue;
        if (!write(key, line.c_str() + eq + 1)) return false;
    }
    for (int slot = 1; slot <= kMaxLookPresets; ++slot) {  // 外观方案整个换成文件里的
        std::wstring section = LookSection(slot);
        DWORD len = GetPrivateProfileSectionW(section.c_str(), buf.data(), static_cast<DWORD>(buf.size()), path.c_str());
        if (len == buf.size() - 2) return false;
        if (len > 0) {
            if (!WritePrivateProfileSectionW(section.c_str(), buf.data(), f)) return false;
        } else if (!WritePrivateProfileStringW(section.c_str(), nullptr, nullptr, f)) {
            return false;
        }
    }
    if (!staged.Commit()) return false;
    LoadSettings();
    lock.unlock();
    ApplySettings();
    Log(L"导入了设置：%ls", path.c_str());
    return true;
}

bool GetRestoreAutoHideFlag() {
    SettingsFileGuard guard;
    return GetPrivateProfileIntW(L"State", L"RestoreAutoHide", 0, SettingsFile().c_str()) != 0;
}

void SetRestoreAutoHideFlag(bool value) {
    SettingsFileGuard guard;
    EnsureUnicodeIni();
    WritePrivateProfileStringW(L"State", L"RestoreAutoHide", value ? L"1" : L"0", SettingsFile().c_str());
}

void SetDesktopIconsHiddenFlag(bool hidden) {
    SettingsFileGuard guard;
    EnsureUnicodeIni();
    WritePrivateProfileStringW(L"State", L"DesktopIconsHidden", hidden ? L"1" : nullptr, SettingsFile().c_str());
}

namespace {
bool RunKeyExists() {
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &key) != ERROR_SUCCESS) return false;
    bool exists = RegQueryValueExW(key, kRunValue, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    RegCloseKey(key);
    return exists;
}
}  // namespace

// 开机自启有两种：普通权限写注册表的 Run；以管理员身份运行时用最高权限的计划任务（开机不弹 UAC）。
// 计划任务不管现在设没设以管理员身份运行都算：在的话开机照样会启动
bool IsAutoStartEnabled() { return RunKeyExists() || AdminTask_Exists(); }

void SetAutoStart(bool enabled) {
    // 管理员才能建、删最高权限的计划任务
    const bool useTask = enabled && g_settings.runAsAdmin && IsElevated();
    if (useTask && !AdminTask_Set(true)) {
        // 更新任务失败时保留原任务和 Run 项，避免丢失已有的自启设置。
        ShowTrayBalloon(Tr(L"开机自动启动"), Tr(L"创建计划任务失败，已保留原来的自启设置。"));
        return;
    }
    const std::wstring exe = enabled && !useTask ? CurrentExePath() : std::wstring{};
    if (enabled && !useTask && exe.empty()) return;
    if (!useTask) {
        if (IsElevated()) AdminTask_Set(false);
        else if (AdminTask_Exists()) AdminTask_DeleteElevated();
    }
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return;
    if (enabled && !useTask) {
        std::wstring value = L"\"" + exe + L"\"";
        RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                       static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(key, kRunValue);
    }
    RegCloseKey(key);
}

void ApplySettings() {
    if (g_mainWnd) {
        if (g_settings.extra.remember) SetTimer(g_mainWnd, kTimerRemember, 2000, nullptr);
        else {
            KillTimer(g_mainWnd, kTimerRemember);
            WindowMemory_Reset();
        }
    }
    // 设置窗口开着时它在预览选中的语言（关掉时会换回设置里的），别在托盘菜单里点了开关就把它打乱
    if (!SettingsDialog_Hwnd()) SetUiEnglish(LanguageIsEnglish(g_settings.language));
    NOTIFYICONDATAW tipNid = {};
    {
        std::lock_guard<std::mutex> guard(s_trayLock);
        if (s_nid.cbSize) {  // 托盘图标已经加上了：提示文字换成现在的语言
            lstrcpynW(s_nid.szTip, Tr(L"TaskbarPopup：全屏隐藏任务栏 / 长按 Win 弹出"), ARRAYSIZE(s_nid.szTip));
            tipNid = s_nid;
        }
    }
    if (tipNid.cbSize) {
        tipNid.uFlags = NIF_TIP;
        Shell_NotifyIconW(NIM_MODIFY, &tipNid);
    }
    // 关着“最大化或全屏时隐藏任务栏”时，名单里有程序也要看着前台（只给名单里的程序藏任务栏）；一直隐藏任务栏时总要开着
    Fullscreen_SetEnabled(g_settings.autoHideOnFullscreen || !g_settings.includeApps.empty() || g_settings.alwaysHideTaskbar);
    Hook_Configure(g_settings.longPressPopup, g_settings.longPressMs);
    Update_Configure();
    FloatWindows_Configure(g_settings.keepFloatsOnTop, g_settings.pinTopmost);
    Hotkeys_Apply();
    Attention_Configure();
    Popup_Configure();
}

}  // namespace app

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    using namespace app;

    // 切换权限时新实例带 kRestartArg 启动，等旧实例收拾完、退出后再运行。
    // 管理员实例建的互斥量普通权限打不开（ERROR_ACCESS_DENIED），也算已经在运行
    bool restart = wcsstr(GetCommandLineW(), kRestartArg) != nullptr;
    HANDLE mutex = nullptr;
    for (int i = 0;; ++i) {
        mutex = CreateMutexW(nullptr, TRUE, L"Local\\TaskbarPopup.SingleInstance");
        DWORD err = GetLastError();
        if (mutex && err != ERROR_ALREADY_EXISTS) break;
        if (mutex) CloseHandle(mutex);
        mutex = nullptr;
        if (!restart || i >= 250) return 0;  // 旧实例退出时最多拖 15 秒（kExitDeadlineMs），多等一会儿
        Sleep(100);
    }

    // 清单里也声明了，这里兜底。Win10 1703 以前没有这个函数，直接调用的话 exe 在那些系统上根本启动不了
    using SetDpiContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    if (auto setDpiContext = reinterpret_cast<SetDpiContextFn>(reinterpret_cast<void*>(
            GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"))))
        setDpiContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    g_instance = instance;
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_STANDARD_CLASSES | ICC_UPDOWN_CLASS};
    InitCommonControlsEx(&icc);

    Gdiplus::GdiplusStartupInput gdiplusInput;
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusInput, nullptr);

    SetUnhandledExceptionFilter(OnCrash);
    std::set_terminate([] {  // 未捕获的 C++ 异常不经过上面的过滤器
        Tray_RepairVeil(true);
        Taskbar_EmergencyRestore();
        DesktopIcons_EmergencyShow();
        std::abort();
    });
    LoadSettings();
    if (g_settings.runAsAdmin && !IsElevated()) {
        // 设置了以管理员身份运行却是普通权限启动的（比如双击 exe）：交给计划任务（不弹 UAC）或者弹 UAC 重新启动
        CloseHandle(mutex);
        mutex = nullptr;
        // 计划任务里记的是建任务时的程序路径：程序换了位置（解压了新版本）就别用它，弹 UAC，启动后会更新任务
        if ((AdminTask_MatchesExe() && AdminTask_Run()) || RelaunchElevated()) return 0;
        mutex = CreateMutexW(nullptr, TRUE, L"Local\\TaskbarPopup.SingleInstance");
        if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    }
    Log(L"---- 启动 ----");
    if (IsElevated()) Log(L"以管理员身份运行");
    Taskbar_RestoreAll();  // 上次异常退出可能把任务栏留在隐藏状态、自动隐藏还开着
    Tray_RepairVeil();     // 也可能留着点托盘图标时调的透明

    s_trayIcon = CreateAppIcon();
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = MainProc;
    wc.hInstance = instance;
    wc.lpszClassName = kMainClass;
    wc.hIcon = s_trayIcon;
    RegisterClassExW(&wc);
    g_mainWnd = CreateWindowExW(WS_EX_TOOLWINDOW, kMainClass, L"TaskbarPopup", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                                instance, nullptr);
    if (!g_mainWnd) {
        if (s_trayIcon) DestroyIcon(s_trayIcon);
        if (!s_keepGdiplus) Gdiplus::GdiplusShutdown(gdiplusToken);
        if (SUCCEEDED(co)) CoUninitialize();
        if (mutex) CloseHandle(mutex);
        return 1;
    }
    SendMessageW(g_mainWnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(s_trayIcon));
    s_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    // 以管理员身份运行时，资源管理器（普通权限）发来的消息默认会被拦下
    ChangeWindowMessageFilterEx(g_mainWnd, s_msgTaskbarCreated, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(g_mainWnd, WM_APP_TRAY, MSGFLT_ALLOW, nullptr);
    // 刚切换成以管理员身份运行：原来写在 Run 里的开机自启换成计划任务；程序换了位置时计划任务也改成现在的路径
    if (g_settings.runAsAdmin && IsElevated() && (RunKeyExists() || (!AdminTask_MatchesExe() && AdminTask_Exists())))
        SetAutoStart(true);
    Elevation_Init();

    Popup_Init();
    DiagnosticPopupState(false);
    SetTimer(g_mainWnd, kTimerRecover, 1000, nullptr);
    DesktopIcons_RecoverLayoutAtStartup();
    ApplySettings();
    if (g_debugLog) Fullscreen_LogState();
    if (!Hook_Install())
        MessageBoxW(nullptr, Tr(L"无法安装键盘钩子，长按 Win 功能不可用。"), L"TaskbarPopup", MB_ICONWARNING);
    AddTrayIcon();
    Hotkeys_Apply();  // 快捷键注册不上时，上面那次托盘图标还没加上、气泡弹不出来，现在再试一次

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    Log(L"退出：结束后台线程");
    Tray_Stop();
    Catalog_Stop();
    Tray_RepairVeil();
    FloatWindows_Configure(false);
    Elevation_Shutdown();
    Update_Stop();
    Popup_Destroy();
    Apps_Stop();
    Volume_Release();
    Windows_ClearCache();
    if (s_trayIcon) DestroyIcon(s_trayIcon);
    if (!s_keepGdiplus) Gdiplus::GdiplusShutdown(gdiplusToken);
    if (SUCCEEDED(co)) CoUninitialize();
    if (mutex) CloseHandle(mutex);
    Log(L"退出完成");
    // 后台线程（桌面图标、任务栏动画）没在限定时间里结束时还可能在用全局对象，
    // 正常 return 会跑静态析构、把它们释放掉。收尾已经做完，直接结束进程
    TerminateProcess(GetCurrentProcess(), 0);
    return 0;
}
