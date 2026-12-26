// 桌面图标的位置。
//
// 打开 / 关闭自动隐藏任务栏会改变工作区，资源管理器接着让桌面按新的工作区重新排列图标，
// 关回去以后图标不一定落回原来的格子。所以打开前记下每个图标的位置，关掉以后把挪了的摆回去。
// 工作区一变，资源管理器就把桌面上所有图标按比例挪一小段（关掉网格对齐也一样）。打开自动隐藏时桌面被全屏窗口挡着，
// 看不见；关掉时桌面正露着，图标挪回去那一下看得清清楚楚。所以打开自动隐藏前把桌面图标藏起来，
// 关掉以后等图标都排回原位再显示（只有一块屏幕时这么做：多块屏幕的话别的屏上的桌面一直露着，不能藏）。
// 资源管理器排图标要几百毫秒，所以打开自动隐藏之前先给桌面拍张照（被窗口挡着也拍得到），藏起图标的同时把照片垫在桌面上面、
// 所有窗口下面（被全屏窗口挡着），回到桌面那一刻看到的就是照片；图标排好、显示出来以后再撤掉照片：
// 看上去图标一直在原处。
// 桌面的 IFolderView 通过 IShellWindows 找到（Raymond Chen 介绍过的办法），调用都跨进程到资源管理器，
// 图标多的时候要几百毫秒，所以放在单独的线程上做，不耽误主线程和动画。
#include "common.h"

#include <exdisp.h>
#include <shlguid.h>

#include <atomic>
#include <cwchar>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <utility>

namespace app {
namespace {

constexpr UINT kCmdSave = WM_APP + 1;
constexpr UINT kCmdRestore = WM_APP + 2;  // wParam：发出时的会话编号
constexpr UINT kCmdFinish = WM_APP + 3;
// 自动隐藏开着期间用户可能在（另一块屏上的）桌面上拖过图标：桌面到前台时读一遍位置（Mark），
// 离开桌面或者要关自动隐藏之前再读一遍（Update），两次之间挪过的图标按新位置记，免得之后被摆回旧位置。
// 只记用户挪过的：其余的还按打开自动隐藏之前的位置摆回去。wParam：会话编号
constexpr UINT kCmdMark = WM_APP + 4;
constexpr UINT kCmdUpdate = WM_APP + 5;
constexpr UINT kCmdRecover = WM_APP + 6;  // 上次藏起的桌面图标没来得及显示回来（被强行结束、崩溃）
constexpr UINT kCmdRecoverLayout = WM_APP + 7;
constexpr UINT kCmdCover = WM_APP + 8;    // 要回到桌面了：照片重新垫一下（资源管理器可能改过桌面窗口的层次）
// 上次关掉以后还没摆完又打开了自动隐藏：记下的位置接着用，图标已经显示回来的话重新拍照、藏起
constexpr UINT kCmdRehide = WM_APP + 9;
constexpr UINT kCmdDisplay = WM_APP + 10;  // 显示配置变了：旧照片作废，藏着的图标马上显示
constexpr UINT kCmdSaveCheckpoint = WM_APP + 11;
constexpr UINT kCmdTaskbarReady = WM_APP + 12;
constexpr UINT kCmdIdleLayout = WM_APP + 13;
constexpr UINT kCmdStopRestartRecovery = WM_APP + 14;
constexpr wchar_t kCoverClass[] = L"TaskbarPopupDesktopCover";

struct IconPos {
    PITEMID_CHILD pidl;
    POINT pt;
    std::wstring name;  // Shell 的解析名称，用来在新的 Explorer 进程里找回同一个图标
};

HANDLE s_thread = nullptr;
HANDLE s_orphan = nullptr;  // 退出时没等到的线程：它还用着下面这些全局的东西，退出前不能开新的
bool s_finishing = false;   // 分离旧线程到确认它结束（或记入 s_orphan）之间也不能启动新线程
DWORD s_threadId = 0;
HANDLE s_savedEvent = nullptr;  // 手动重置；记图标位置期间不发信号
HANDLE s_updatedEvent = nullptr;  // 手动重置；最后发出的那次 Update 还没读完时不发信号。关自动隐藏之前等它
UINT s_updatePosted = 0;          // 发出的 Update 的编号（s_lock 保护），读完的是最后一次才发信号
std::atomic<UINT> s_updateLate{0};  // 关自动隐藏那一刻最后发出的编号：这个编号及以前、还没读完的读到的位置不能用
std::mutex s_lock;              // 保护 s_session、s_snapshot
UINT s_session = 0;             // 每打开一次自动隐藏（和退出时）加一，旧的摆放请求看到变了就放弃
bool s_snapshot = false;        // 有一份打开自动隐藏之前记下的位置（可能还在记）
// 等记位置、拍照等得超时的那次会话的编号（等的一方不等了，自动隐藏已经打开）：这次及以前的会话记下的、拍下的都不能用。
// 只增不减：新会话开始时不清，免得把上一次还没记完的那份当成能用的
std::atomic<UINT> s_discardFrom{0};
bool Discarded(UINT session) { return s_discardFrom >= session; }
std::atomic<bool> s_quit{false};
std::atomic<bool> s_restartRecoveryEnabled{false};
std::vector<IconPos> s_icons;  // 只在图标线程上用
std::vector<POINT> s_layout;   // 关掉自动隐藏、桌面排好以后读到的位置（资源管理器排的），和 s_icons 一一对应
std::vector<POINT> s_mark;     // Mark 时读到的位置，和 s_icons 一一对应
HWND s_hiddenList = nullptr;   // 藏起来的桌面图标窗口，只在图标线程上用
std::atomic<HWND> s_hiddenNow{nullptr};  // 同上，给主线程看：退出等不及、崩溃时直接显示
// 桌面的照片，和盖在桌面上的照片窗口。只在图标线程上用
HDC s_shotDC = nullptr;
HBITMAP s_shot = nullptr;
HGDIOBJ s_shotOld = nullptr;
const DWORD* s_shotBits = nullptr;  // 照片的像素（s_shotWindow 那么大，从上到下）
// 照片只盖图标那些地方（s_shotArea 那么大，1 是要盖）：藏起图标后再拍一张只有壁纸的，和照片不一样的就是图标。空着就是整张盖
std::vector<BYTE> s_mask;
std::vector<size_t> s_iconSamples;  // 图标与壁纸颜色明显不同的原图像素，用于识别真实图标已画出
RECT s_shotWindow = {};          // 拍照时桌面窗口在屏幕上的范围（照片的原点）
RECT s_shotArea = {};            // 要盖住的范围：拍照时的工作区
HWND s_desktopRoot = nullptr;    // 放图标的顶层窗口（Progman / WorkerW），照片窗口紧贴在它上面
HWND s_cover = nullptr;
bool s_coverShown = false;
// 记位置时（打开自动隐藏之前）的图标窗口、它的位置大小和工作区：藏图标在开自动隐藏之后做，那时位置大小和工作区可能已经变了
HWND s_savedList = nullptr;
RECT s_savedListRect = {};
RECT s_savedWork = {};
RECT s_savedScreen = {};
float s_savedScale = 1;
std::wstring s_recoveryKey;
bool s_recoveryWritten = false;
enum class DeferredRestore { None, PendingLayout, Checkpoint, InMemoryRestart };
DeferredRestore s_deferredRestore = DeferredRestore::None;  // 退出全屏后继续核对已保存的布局
bool s_saveLayoutOnExit = false;  // 主线程在退出时安排记录
ULONGLONG s_recoveryTouchedExplorer = 0;  // 启动恢复期间用户操作过桌面，这一轮以用户的位置为准

constexpr wchar_t kRecoveryFormat[] = L"TaskbarPopup desktop layout 1";
constexpr wchar_t kCheckpointFormat[] = L"TaskbarPopup desktop layout 2";
constexpr wchar_t kRestartFormat[] = L"TaskbarPopup desktop layout 3";
constexpr DWORD kRecoveryLimit = 2 * 1024 * 1024;

std::wstring RecoveryPath() { return SettingsDir() + L"\\desktop-layout.pending"; }

using IconPositions = std::unordered_map<std::wstring, POINT>;

struct DesktopIconView {
    FOLDERVIEWMODE mode{};
    int iconSize = 0;
    bool snapToGrid = false;

    bool operator==(const DesktopIconView& other) const {
        return mode == other.mode && iconSize == other.iconSize && snapToGrid == other.snapToGrid;
    }
};

struct RecoveryRecord {
    std::wstring key;
    IconPositions positions;
    ULONGLONG explorer = 0;  // 采集布局时的 Explorer 启动时间。普通全屏待恢复记录为 0。
    std::optional<DesktopIconView> restartView;  // 运行中重启的快照需要核对新进程、视图和完整图标清单。

    bool Pending() const { return !explorer || restartView.has_value(); }
};

struct VerifiedLayout {
    RecoveryRecord record;
    ULONGLONG checked = 0;
    DesktopIconView view;

    bool Recent(ULONGLONG now) const {
        constexpr ULONGLONG maxAgeMs = 5 * 60000;
        return record.explorer && !record.positions.empty() && now - checked <= maxAgeMs;
    }
} s_verifiedLayout;  // 只由桌面线程使用，记录本次运行亲自核对过的位置

bool ReadRecovery(const std::wstring& path, RecoveryRecord& record) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    std::wstring data;
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= kRecoveryLimit &&
        size.QuadPart % sizeof(wchar_t) == 0) {
        const DWORD bytes = static_cast<DWORD>(size.QuadPart);
        DWORD read = 0;
        data.resize(bytes / sizeof(wchar_t));
        if (!ReadFile(file, data.data(), bytes, &read, nullptr) || read != bytes) data.clear();
    }
    CloseHandle(file);
    if (data.empty()) return false;
    std::wistringstream input(data);
    std::wstring header;
    RecoveryRecord parsed;
    if (!std::getline(input, header)) return false;
    if (header == kRestartFormat) {
        int mode = 0, iconSize = 0, snap = 0;
        if (!(input >> parsed.explorer >> mode >> iconSize >> snap) || !parsed.explorer ||
            mode < FVM_AUTO || mode > FVM_LAST || iconSize < 0 || (snap != 0 && snap != 1)) return false;
        parsed.restartView = DesktopIconView{static_cast<FOLDERVIEWMODE>(mode), iconSize, snap != 0};
    } else if (header == kCheckpointFormat) {
        if (!(input >> parsed.explorer) || !parsed.explorer) return false;
    } else if (header != kRecoveryFormat) {
        return false;
    }
    if (!(input >> std::quoted(parsed.key)) || parsed.key.empty()) return false;
    while (input >> std::ws && !input.eof()) {
        std::wstring name;
        POINT pt{};
        if (!(input >> std::quoted(name) >> pt.x >> pt.y) || name.empty() || !parsed.positions.emplace(std::move(name), pt).second)
            return false;
    }
    if (parsed.positions.empty()) return false;
    record = std::move(parsed);
    return true;
}

bool WriteRecovery(const std::wstring& path, const std::wstring& layoutKey, const std::vector<IconPos>& icons,
                   ULONGLONG explorer = 0, const DesktopIconView* restartView = nullptr) {
    if (layoutKey.empty() || (restartView && !explorer)) return false;
    std::unordered_map<std::wstring, const IconPos*> names;
    for (const IconPos& icon : icons) {
        if (icon.name.empty()) continue;
        auto [entry, inserted] = names.try_emplace(icon.name, &icon);
        if (!inserted) entry->second = nullptr;
    }
    std::wostringstream out;
    if (restartView) {
        out << kRestartFormat << L'\n' << explorer << L' ' << static_cast<int>(restartView->mode) << L' '
            << restartView->iconSize << L' ' << static_cast<int>(restartView->snapToGrid) << L'\n';
    } else {
        out << (explorer ? kCheckpointFormat : kRecoveryFormat) << L'\n';
        if (explorer) out << explorer << L'\n';
    }
    out << std::quoted(layoutKey) << L'\n';
    bool haveIcons = false;
    for (const auto& [name, icon] : names) {
        if (!icon) continue;
        out << std::quoted(name) << L' ' << icon->pt.x << L' ' << icon->pt.y << L'\n';
        haveIcons = true;
    }
    const std::wstring data = out.str();
    if (!haveIcons || data.size() > kRecoveryLimit / sizeof(wchar_t)) return false;
    const std::wstring temp = path + L".tmp";
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const DWORD bytes = static_cast<DWORD>(data.size() * sizeof(wchar_t));
    const bool ok = WriteFile(file, data.data(), bytes, &written, nullptr) && written == bytes && FlushFileBuffers(file);
    CloseHandle(file);
    if (ok && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(temp.c_str());
    return false;
}

bool WriteRecoveryRecord(const std::wstring& path, const RecoveryRecord& record, ULONGLONG explorer,
                         const DesktopIconView* restartView = nullptr) {
    if (!explorer) return false;
    std::vector<IconPos> icons;
    icons.reserve(record.positions.size());
    for (const auto& [name, pt] : record.positions) icons.push_back({nullptr, pt, name});
    return WriteRecovery(path, record.key, icons, explorer, restartView);
}

ULONGLONG ExplorerStarted(HWND window) {
    DWORD pid = 0;
    if (!GetWindowThreadProcessId(window, &pid) || !pid) return 0;
    HANDLE explorer = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!explorer) return 0;
    FILETIME start{}, end{}, kernel{}, user{};
    const bool read = GetProcessTimes(explorer, &start, &end, &kernel, &user) != FALSE;
    CloseHandle(explorer);
    return read ? (static_cast<ULONGLONG>(start.dwHighDateTime) << 32) | start.dwLowDateTime : 0;
}

bool CheckpointIsCurrent(const RecoveryRecord& record, ULONGLONG explorer) {
    return explorer && record.explorer == explorer;
}

// 用完自动 Release 的接口指针
template <class T>
struct Ref {
    T* p = nullptr;
    Ref() = default;
    Ref(const Ref&) = delete;
    Ref& operator=(const Ref&) = delete;
    ~Ref() {
        if (p) p->Release();
    }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

// 桌面的 IFolderView。资源管理器没在运行、桌面还没建好时返回 false
bool DesktopView(Ref<IFolderView>& view) {
    Ref<IShellWindows> windows;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&windows.p)))) return false;
    VARIANT loc;
    VariantInit(&loc);
    loc.vt = VT_I4;
    loc.lVal = CSIDL_DESKTOP;
    VARIANT empty;
    VariantInit(&empty);
    long hwnd = 0;
    Ref<IDispatch> disp;
    if (windows->FindWindowSW(&loc, &empty, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH, &disp.p) != S_OK || !disp) return false;
    Ref<IServiceProvider> provider;
    if (FAILED(disp->QueryInterface(IID_PPV_ARGS(&provider.p)))) return false;
    Ref<IShellBrowser> browser;
    if (FAILED(provider->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser.p)))) return false;
    Ref<IShellView> shellView;
    if (FAILED(browser->QueryActiveShellView(&shellView.p)) || !shellView) return false;
    return SUCCEEDED(shellView->QueryInterface(IID_PPV_ARGS(&view.p)));
}

// 藏起图标时也记在设置文件里：被强行结束的话，下次启动时显示回来
bool SavedHidden() {
    SettingsFileGuard guard;
    return GetPrivateProfileIntW(L"State", L"DesktopIconsHidden", 0, SettingsFile().c_str()) != 0;
}

// 桌面上放图标的那个列表窗口
HWND IconList(IFolderView* view) {
    Ref<IShellView> shellView;
    HWND defView = nullptr;
    if (FAILED(view->QueryInterface(IID_PPV_ARGS(&shellView.p))) || FAILED(shellView->GetWindow(&defView)) || !defView)
        return nullptr;
    return FindWindowExW(defView, nullptr, L"SysListView32", nullptr);
}

std::vector<POINT> Read(int* viewCount = nullptr);
bool AtSaved(const std::vector<POINT>& now, bool allowMissing = true);
bool Current(UINT session);
void ShowIcons(UINT paintSession = 0);

bool SavedLayoutMatches() {
    if (!s_savedList) return true;
    HMONITOR monitor = MonitorFromWindow(s_savedList, MONITOR_DEFAULTTONULL);
    MONITORINFO mi = {sizeof(mi)};
    RECT now;
    return GetWindowRect(s_savedList, &now) && EqualRect(&now, &s_savedListRect) && monitor &&
           GetMonitorInfoW(monitor, &mi) && EqualRect(&mi.rcMonitor, &s_savedScreen) &&
           EqualRect(&mi.rcWork, &s_savedWork) && MonitorScale(monitor) == s_savedScale;
}

// 等 ms 毫秒，期间照样处理别的线程发来的消息：资源管理器广播工作区变化时要等每个顶层窗口（包括这个线程的照片窗口
// 和 COM 的隐藏窗口）处理完，这里干睡会拖慢它
void Pause(DWORD ms) {
    for (DWORD start = GetTickCount(), elapsed = 0; elapsed < ms; elapsed = GetTickCount() - start) {
        if (MsgWaitForMultipleObjectsEx(0, nullptr, ms - elapsed, QS_SENDMESSAGE, 0) != WAIT_OBJECT_0) break;
        MSG msg;
        PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
    }
}

void ReleaseMask();

void ReleaseShot() {
    ReleaseMask();
    if (s_shotDC) {
        SelectObject(s_shotDC, s_shotOld);
        DeleteDC(s_shotDC);
    }
    if (s_shot) DeleteObject(s_shot);
    s_shotDC = nullptr;
    s_shot = nullptr;
    s_shotOld = nullptr;
    s_shotBits = nullptr;
}

// 一块 32 位的内存位图
struct Dib {
    HDC dc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ old = nullptr;
    DWORD* bits = nullptr;
    int w = 0, h = 0;
    Dib() = default;
    Dib(const Dib&) = delete;
    Dib& operator=(const Dib&) = delete;
    ~Dib() {
        if (dc) {
            SelectObject(dc, old);
            DeleteDC(dc);
        }
        if (bmp) DeleteObject(bmp);
    }
    bool Create(int width, int height) {
        if (width <= 0 || height <= 0) return false;
        if (bits && w == width && h == height) return true;
        BITMAPINFO bi = {};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        void* p = nullptr;
        if (!dc) dc = CreateCompatibleDC(nullptr);
        HBITMAP b = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &p, nullptr, 0) : nullptr;
        if (!b || !p) {
            if (b) DeleteObject(b);
            return false;
        }
        HGDIOBJ prev = SelectObject(dc, b);
        if (!prev || prev == HGDI_ERROR) {
            DeleteObject(b);
            return false;
        }
        if (bmp) DeleteObject(bmp);
        else old = prev;
        bmp = b;
        bits = static_cast<DWORD*>(p);
        w = width;
        h = height;
        return true;
    }
};

// 两个像素看上去一样：每个颜色分量差得不多
bool Near(DWORD a, DWORD b, int tolerance = 6) {
    for (int shift = 0; shift < 24; shift += 8) {
        int d = static_cast<int>((a >> shift) & 0xFF) - static_cast<int>((b >> shift) & 0xFF);
        if (d > tolerance || d < -tolerance) return false;
    }
    return true;
}

std::unique_ptr<Dib> s_maskShot;  // 照片里只留要盖的地方（其余全透明），盖着的就是它
std::unique_ptr<Dib> s_bare;      // 诊断日志开着时留着：图标藏起来以后拍的那张（只有壁纸）

void ReleaseMask() {
    s_mask.clear();
    s_iconSamples.clear();
    s_maskShot.reset();
    s_bare.reset();
}

LRESULT CALLBACK CoverProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void HideCover() {
    if (!s_coverShown) return;
    ShowWindow(s_cover, SW_HIDE);
    s_coverShown = false;
}

// 给桌面拍照（被窗口挡着也拍得到），只要工作区那一块。拍到的是全黑（没拍成）就不要
void Capture(HWND list) {
    HideCover();
    ReleaseShot();
    HWND root = GetAncestor(list, GA_ROOT);
    RECT rr;
    RECT area;
    if (!root || !GetWindowRect(root, &rr) || !IntersectRect(&area, &s_savedWork, &rr)) return;
    int w = rr.right - rr.left, h = rr.bottom - rr.top;
    BITMAPINFO bi = {};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (!bmp) {
        if (dc) DeleteDC(dc);
        return;
    }
    HGDIOBJ old = SelectObject(dc, bmp);
    double start = NowMs();
    bool ok = PrintWindow(root, dc, PW_RENDERFULLCONTENT) != FALSE;
    GdiFlush();
    if (ok) {
        ok = false;
        const DWORD* px = static_cast<const DWORD*>(bits);
        for (int y = area.top - rr.top; y < area.bottom - rr.top && !ok; y += 37)
            for (int x = area.left - rr.left; x < area.right - rr.left && !ok; x += 41)
                ok = (px[static_cast<size_t>(y) * w + x] & 0xFFFFFF) != 0;
    }
    if (!ok) {
        SelectObject(dc, old);
        DeleteObject(bmp);
        DeleteDC(dc);
        Log(L"没拍到桌面的照片，本次直接显示真实图标");
        return;
    }
    s_shotDC = dc;
    s_shot = bmp;
    s_shotOld = old;
    s_shotBits = static_cast<const DWORD*>(bits);
    s_shotWindow = rr;
    s_shotArea = area;
    s_desktopRoot = root;
    Log(L"给桌面拍了照，用了 %.0f 毫秒", NowMs() - start);
}

// 诊断用：照片窗口到桌面窗口之间（照片下面、桌面上面）有哪些窗口，照片自己看不看得见
void LogCoverPlace() {
    std::wstring between;
    int n = 0;
    HWND w = GetWindow(s_cover, GW_HWNDNEXT);
    for (; w && w != s_desktopRoot && n < 20; w = GetWindow(w, GW_HWNDNEXT), ++n) {
        if (!IsWindowVisible(w)) continue;
        RECT r = {};
        GetWindowRect(w, &r);
        wchar_t item[96];
        swprintf(item, 96, L" %ls(%ld,%ld)-(%ld,%ld)%ls", GetClassNameStr(w).c_str(), r.left, r.top, r.right, r.bottom,
                 IsCloaked(w) ? L"隐身" : L"");
        between += item;
    }
    HWND up = GetWindow(s_cover, GW_HWNDPREV);
    Log(L"诊断：照片窗口%ls%ls，在 %ls 下面，%ls桌面窗口 %ls%ls", IsWindowVisible(s_cover) ? L"显示着" : L"没显示",
        IsCloaked(s_cover) ? L"（被系统隐身）" : L"", up ? GetClassNameStr(up).c_str() : L"(最上面)",
        w == s_desktopRoot ? L"下面就是" : L"没找到下面的", GetClassNameStr(s_desktopRoot).c_str(),
        between.empty() ? L"" : (L"，中间显示着的窗口：" + between).c_str());
}

// 诊断用：照片盖着、桌面露出来时，屏幕上（照片该盖的地方）看到的是照片还是藏起图标后的桌面
void LogCoverOnScreen() {
    if (!s_shotBits || !s_bare || !s_coverShown) return;
    int w = s_shotArea.right - s_shotArea.left, h = s_shotArea.bottom - s_shotArea.top;
    int sw = s_shotWindow.right - s_shotWindow.left;
    if (s_bare->w != sw || s_mask.size() != static_cast<size_t>(w) * h) return;
    Dib screen;
    if (!screen.Create(w, h)) return;
    HDC sdc = GetDC(nullptr);
    if (!sdc) return;
    BitBlt(screen.dc, 0, 0, w, h, sdc, s_shotArea.left, s_shotArea.top, SRCCOPY);
    ReleaseDC(nullptr, sdc);
    GdiFlush();
    size_t off = static_cast<size_t>(s_shotArea.top - s_shotWindow.top) * sw + (s_shotArea.left - s_shotWindow.left);
    long seen = 0, photo = 0, bare = 0;
    for (int y = 0; y < h; y += 8)
        for (int x = 0; x < w; x += 8) {
            if (!s_mask[static_cast<size_t>(y) * w + x]) continue;
            POINT pt = {s_shotArea.left + x, s_shotArea.top + y};
            if (GetAncestor(WindowFromPoint(pt), GA_ROOT) != s_desktopRoot) continue;  // 被别的窗口挡着
            size_t i = off + static_cast<size_t>(y) * sw + x;
            DWORD a = screen.bits[static_cast<size_t>(y) * w + x];
            bool likePhoto = Near(a, s_shotBits[i]), likeBare = Near(a, s_bare->bits[i]);
            if (likePhoto == likeBare) continue;  // 两张这里一样，看不出来
            ++seen;
            if (likePhoto) ++photo;
            else ++bare;
        }
    Log(L"诊断：照片该盖的地方屏幕上取了 %ld 个点，像照片的 %ld 个，像没图标的桌面的 %ld 个", seen, photo, bare);
}

// 把照片盖在桌面上（已经盖着的话重新贴到桌面窗口上面）。照片窗口紧贴在桌面窗口上面，别的窗口都在它上面，鼠标点得穿。
// 没有照片、没盖成时返回 false
bool ShowCover() {
    // 改了分辨率、缩放以后照片对不上了
    RECT root;
    if (!s_shot || !GetWindowRect(s_desktopRoot, &root) || !EqualRect(&root, &s_shotWindow) ||
        MonitorScale(MonitorFromWindow(s_desktopRoot, MONITOR_DEFAULTTONEAREST)) != s_savedScale) {
        HideCover();
        return false;
    }
    if (!s_cover) {
        WNDCLASSEXW wc = {sizeof(wc)};
        wc.lpfnWndProc = CoverProc;
        wc.hInstance = g_instance;
        wc.lpszClassName = kCoverClass;
        RegisterClassExW(&wc);
        s_cover = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kCoverClass, L"",
                                  WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, g_instance, nullptr);
        if (!s_cover) return false;
        BOOL disable = TRUE;  // 不要系统给弹出窗口加的淡入淡出
        DwmSetWindowAttribute(s_cover, DWMWA_TRANSITIONS_FORCEDISABLED, &disable, sizeof(disable));
    }
    // 已经盖着就不再传一遍照片（十几 MB，正回到桌面时传会掉帧）。
    if (!s_coverShown) {
        POINT dst = {s_shotArea.left, s_shotArea.top};
        SIZE size = {s_shotArea.right - s_shotArea.left, s_shotArea.bottom - s_shotArea.top};
        POINT src = {s_shotArea.left - s_shotWindow.left, s_shotArea.top - s_shotWindow.top};
        BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, 0};
        HDC from = s_shotDC;
        if (s_maskShot) {  // 只盖图标的：逐像素透明
            from = s_maskShot->dc;
            src = {0, 0};
            blend.AlphaFormat = AC_SRC_ALPHA;
        }
        if (!UpdateLayeredWindow(s_cover, nullptr, &dst, &size, from, &src, 0, &blend, ULW_ALPHA)) return false;
    }
    // 紧挨在桌面窗口上面的那个，照片放在它下面。放不进去（比如那个窗口属于别的层）就再往上找一个
    HWND above = GetWindow(s_desktopRoot, GW_HWNDPREV);
    bool placed = false;
    for (int tries = 0; tries < 8 && !placed; ++tries) {
        if (above == s_cover) above = GetWindow(s_cover, GW_HWNDPREV);
        placed = SetWindowPos(s_cover, above ? above : HWND_TOP, 0, 0, 0, 0,
                              SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != FALSE;
        if (!placed) {
            Log(L"照片放到 %ls 下面失败（错误 %lu），换一个", above ? GetClassNameStr(above).c_str() : L"最上面",
                GetLastError());
            if (!above) break;
            // 那个窗口刚好没了就从桌面窗口重新往上找。找到头了就不盖：放到最上面会盖住所有窗口
            HWND next = IsWindow(above) ? GetWindow(above, GW_HWNDPREV) : GetWindow(s_desktopRoot, GW_HWNDPREV);
            if (!next) break;
            above = next;
        }
    }
    if (!placed) {
        Log(L"照片放不到桌面上面，不盖照片");
        HideCover();
        return false;
    }
    if (g_debugLog && !s_coverShown) LogCoverPlace();
    s_coverShown = true;
    return true;
}

std::atomic<bool> s_keepShown{false};  // 一直隐藏任务栏：不藏图标（DesktopIcons_KeepShown）

// 要藏这个图标窗口：只有一块屏幕，用户也没关“显示桌面图标”，也不是一直隐藏任务栏
bool WillHide(HWND list) {
    return list && !s_keepShown && GetSystemMetrics(SM_CMONITORS) == 1 && IsWindowVisible(list);
}

// 藏起记位置时找到的桌面图标窗口。照片在记位置时已经拍好了
void HideIcons() {
    HWND list = s_savedList;
    if (s_quit || s_hiddenList || !IsWindow(list) || !WillHide(list)) return;
    SetDesktopIconsHiddenFlag(true);  // 先记下再藏，藏的这一刻被强行结束也能找回来
    s_hiddenNow = list;
    ShowWindow(list, SW_HIDE);
    if (s_quit) ShowWindowAsync(list, SW_SHOWNA);  // 藏的同时主线程不等了：它可能没看到这次
    s_hiddenList = list;
    Log(L"藏起桌面图标，任务栏回来、图标排回原位以后再显示");
}

// 打开自动隐藏前先把照片盖上、等它上屏再藏图标。拍不到合适的照片时直接用真实图标。
void CoverAndHide() {
    if (s_hiddenList) {
        if (!ShowCover()) ShowIcons();
        return;
    }
    if (!IsWindow(s_savedList) || !WillHide(s_savedList) || !ShowCover()) return;
    // 刚建的分层窗口要一两帧才真正上屏，等 DWM 画出来再藏图标。
    WaitForVBlank();
    WaitForVBlank();
    WaitForVBlank();
    HideIcons();
    if (!s_hiddenList) HideCover();
}

// 上次关掉以后还没摆完又要打开自动隐藏（kCmdRehide），打开之前做：图标还藏着的话照片也接着用；已经显示回来的话，
// 图标位置、窗口和工作区与之前一样才重新拍照，否则继续显示真实图标。
void Reshoot(UINT session) {
    if (s_hiddenList || s_deferredRestore != DeferredRestore::None) return;
    ReleaseShot();
    HWND list = s_savedList;
    if (!IsWindow(list) || !WillHide(list)) return;
    if (!SavedLayoutMatches() || !AtSaved(Read())) {
        Log(L"桌面图标还没排回原位，这次不拍照");
        return;
    }
    Capture(list);
    // 等的一方已经不等了：自动隐藏可能已经打开，照片也许拍到了挪动中的图标
    if (Discarded(session) && s_shot) {
        ReleaseShot();
        Log(L"拍照太慢，照片不用");
    }
}

// 换屏后图标坐标可能还在旧屏幕上，先裁到照片范围再计算行偏移。
void MarkIconCell(std::vector<BYTE>& cell, const RECT& area, POINT pt, POINT spacing) {
    const LONG width = area.right - area.left, height = area.bottom - area.top;
    const LONGLONG x = static_cast<LONGLONG>(pt.x) - area.left, y = static_cast<LONGLONG>(pt.y) - area.top;
    const auto left = std::max<LONGLONG>(0, x - 8), top = std::max<LONGLONG>(0, y - 8);
    const auto right = std::min<LONGLONG>(width, x + spacing.x + 8);
    const auto bottom = std::min<LONGLONG>(height, y + spacing.y + 8);
    if (left >= right || top >= bottom) return;
    for (auto row = top; row < bottom; ++row)
        std::fill_n(cell.data() + row * width + left, right - left, BYTE{1});
}

// 图标刚藏起来、照片整张盖着（被全屏窗口挡着，看不见）：再给桌面拍一张，这张只有壁纸。和照片比，不一样的地方
// （只看图标所在的格子）就是图标和文字，向外多留两个点；照片改成只盖这些地方，其余透明。动态壁纸、幻灯片壁纸照常露着动，
// 换回真图标时也只换图标那一块，不会看到壁纸跳一下
void MaskCover() {
    if (!s_shotBits || !s_coverShown || !s_hiddenList || s_maskShot || !IsWindow(s_desktopRoot)) return;
    RECT rr;
    if (!GetWindowRect(s_desktopRoot, &rr) || !EqualRect(&rr, &s_shotWindow)) return;
    int w = rr.right - rr.left, h = rr.bottom - rr.top;
    LONG aw = s_shotArea.right - s_shotArea.left, ah = s_shotArea.bottom - s_shotArea.top;
    LONG ox = s_shotArea.left - s_shotWindow.left, oy = s_shotArea.top - s_shotWindow.top;
    if (aw <= 0 || ah <= 0 || ox < 0 || oy < 0 || aw > w - ox || ah > h - oy) return;
    double start = NowMs();
    WaitForVBlank();  // 图标窗口藏起来要等一帧才从画面上消失
    auto bareShot = std::make_unique<Dib>();
    Dib& bare = *bareShot;
    if (!bare.Create(w, h) || !PrintWindow(s_desktopRoot, bare.dc, PW_RENDERFULLCONTENT)) return;
    GdiFlush();

    // 图标所在的格子（屏幕坐标转成 s_shotArea 里的坐标）。读不到间距时整块都算
    std::vector<BYTE> cell(static_cast<size_t>(aw) * ah, 0);
    POINT spacing = {};
    Ref<IFolderView> view;
    bool cells = !s_icons.empty() && DesktopView(view) && SUCCEEDED(view->GetSpacing(&spacing)) && spacing.x > 0 &&
                 spacing.y > 0;
    if (cells) {
        for (const IconPos& icon : s_icons) {
            POINT pt = icon.pt;
            MapWindowPoints(s_hiddenList, nullptr, &pt, 1);
            MarkIconCell(cell, s_shotArea, pt, spacing);
        }
    } else {
        std::fill(cell.begin(), cell.end(), BYTE{1});
    }
    // 不一样的点，再向外扩两个点（先横着扩、再竖着扩）
    std::vector<BYTE> diff(cell.size(), 0), wide(cell.size(), 0);
    for (LONG y = 0; y < ah; ++y) {
        const DWORD* p = s_shotBits + static_cast<size_t>(y + oy) * w + ox;
        const DWORD* q = bare.bits + static_cast<size_t>(y + oy) * w + ox;
        for (LONG x = 0; x < aw; ++x) {
            size_t i = static_cast<size_t>(y) * aw + x;
            if (cell[i] && !Near(p[x], q[x])) diff[i] = 1;
        }
    }
    constexpr LONG kGrow = 2;
    for (LONG y = 0; y < ah; ++y)
        for (LONG x = 0; x < aw; ++x)
            if (diff[static_cast<size_t>(y) * aw + x])
                for (LONG k = std::max<LONG>(0, x - kGrow); k <= std::min<LONG>(aw - 1, x + kGrow); ++k)
                    wide[static_cast<size_t>(y) * aw + k] = 1;
    std::fill(diff.begin(), diff.end(), BYTE{0});
    long covered = 0;
    for (LONG y = 0; y < ah; ++y)
        for (LONG x = 0; x < aw; ++x)
            if (wide[static_cast<size_t>(y) * aw + x])
                for (LONG k = std::max<LONG>(0, y - kGrow); k <= std::min<LONG>(ah - 1, y + kGrow); ++k) {
                    size_t i = static_cast<size_t>(k) * aw + x;
                    if (!diff[i]) ++covered;
                    diff[i] = 1;
                }
    if (!covered) {
        // 桌面上有图标却没拍出来：多半是资源管理器还没把图标那块重画，照片整张接着盖着
        if (!s_icons.empty()) {
            Log(L"藏起图标后的桌面和照片一样（可能还没重画），照片整张盖着");
            return;
        }
        Log(L"藏起图标后的桌面和照片一样，不盖照片");  // 桌面上没有图标：照片没用了
        HideCover();
        ReleaseShot();
        return;
    }

    auto masked = std::make_unique<Dib>();
    if (!masked->Create(aw, ah)) return;
    for (LONG y = 0; y < ah; ++y) {
        const DWORD* p = s_shotBits + static_cast<size_t>(y + oy) * w + ox;
        DWORD* d = masked->bits + static_cast<size_t>(y) * aw;
        const BYTE* m = diff.data() + static_cast<size_t>(y) * aw;
        for (LONG x = 0; x < aw; ++x) d[x] = m[x] ? (p[x] | 0xFF000000) : 0;  // 只有全透明和不透明，不用预乘
    }
    GdiFlush();
    POINT dst = {s_shotArea.left, s_shotArea.top}, src = {0, 0};
    SIZE size = {aw, ah};
    BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    if (!UpdateLayeredWindow(s_cover, nullptr, &dst, &size, masked->dc, &src, 0, &blend, ULW_ALPHA)) return;
    s_mask = std::move(diff);
    s_maskShot = std::move(masked);
    if (cells) {
        for (LONG y = 0; y < ah; y += 4) {
            const size_t row = static_cast<size_t>(y + oy) * w + ox;
            for (LONG x = 0; x < aw; x += 4) {
                if (cell[static_cast<size_t>(y) * aw + x] && !Near(s_shotBits[row + x], bare.bits[row + x], 48))
                    s_iconSamples.push_back(row + x);
            }
        }
    }
    if (g_debugLog) s_bare = std::move(bareShot);
    Log(L"照片改成只盖图标（%.1f%% 的地方%ls），用了 %.0f 毫秒", 100.0 * covered / (static_cast<double>(aw) * ah),
        cells ? L"" : L"，没读到图标格子", NowMs() - start);
}

// 诊断日志开着时：照片撤掉以后，把屏幕上露着的桌面和照片比一比，两张图存到设置文件夹里（desktop-photo.png、
// desktop-screen.png），看照片和真桌面哪里不一样
void DiagnoseShot() {
    if (!g_debugLog || !s_shotBits) return;
    int w = s_shotArea.right - s_shotArea.left, h = s_shotArea.bottom - s_shotArea.top;
    int sw = s_shotWindow.right - s_shotWindow.left;
    const DWORD* photo = s_shotBits + static_cast<size_t>(s_shotArea.top - s_shotWindow.top) * sw +
                         (s_shotArea.left - s_shotWindow.left);
    Dib screen;
    if (!screen.Create(w, h)) return;
    HDC sdc = GetDC(nullptr);
    if (!sdc) return;
    BitBlt(screen.dc, 0, 0, w, h, sdc, s_shotArea.left, s_shotArea.top, SRCCOPY);
    ReleaseDC(nullptr, sdc);
    GdiFlush();
    long seen = 0, bad = 0;
    double sum = 0;
    for (int y = 0; y < h; y += 16)
        for (int x = 0; x < w; x += 16) {
            POINT pt = {s_shotArea.left + x, s_shotArea.top + y};
            if (GetAncestor(WindowFromPoint(pt), GA_ROOT) != s_desktopRoot) continue;  // 被别的窗口挡着
            if (!s_mask.empty() && !s_mask[static_cast<size_t>(y) * w + x]) continue;    // 照片没盖这里
            DWORD a = screen.bits[static_cast<size_t>(y) * w + x], b = photo[static_cast<size_t>(y) * sw + x];
            ++seen;
            if (!Near(a, b)) ++bad;
            for (int shift = 0; shift < 24; shift += 8)
                sum += std::abs(static_cast<int>((a >> shift) & 0xFF) - static_cast<int>((b >> shift) & 0xFF));
        }
    MSG pending;  // 又要开始下一轮了（存图要几百毫秒）：不存了
    bool busy = PeekMessageW(&pending, reinterpret_cast<HWND>(-1), 0, 0, PM_NOREMOVE) != FALSE;
    Log(L"诊断：屏幕上露着的桌面（照片盖着的地方）取了 %ld 个点，和照片不一样的 %ld 个，平均每个颜色分量差 %.2f", seen, bad,
        seen ? sum / seen / 3 : 0.0);
    if (busy || s_quit) return;
    CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    Gdiplus::Bitmap a(w, h, sw * 4, PixelFormat32bppRGB, reinterpret_cast<BYTE*>(const_cast<DWORD*>(photo)));
    Gdiplus::Bitmap b(w, h, w * 4, PixelFormat32bppRGB, reinterpret_cast<BYTE*>(screen.bits));
    std::wstring dir = SettingsDir() + L"\\";
    a.Save((dir + L"desktop-photo.png").c_str(), &png, nullptr);
    b.Save((dir + L"desktop-screen.png").c_str(), &png, nullptr);
}

constexpr size_t kMinIconSamples = 16;

// 消息队列已经响应时 Explorer 仍可能只画出了壁纸。比对图标显著像素，确认下面的真实内容。
bool WaitForIconPaint(HWND list, UINT session) {
    constexpr DWORD kPaintWaitMs = 1000;
    if (!s_shotBits || s_iconSamples.size() < kMinIconSamples) return false;
    Dib frame;
    size_t matching = 0;
    const DWORD start = GetTickCount();
    while (Current(session) && SavedLayoutMatches() && GetTickCount() - start < kPaintWaitMs) {
        RECT bounds;
        if (!IsWindow(list) || !GetWindowRect(s_desktopRoot, &bounds) || !EqualRect(&bounds, &s_shotWindow) ||
            IsHungAppWindow(s_desktopRoot) || !frame.Create(bounds.right - bounds.left, bounds.bottom - bounds.top) ||
            !PrintWindow(s_desktopRoot, frame.dc, PW_RENDERFULLCONTENT)) break;
        GdiFlush();
        matching = static_cast<size_t>(std::count_if(s_iconSamples.begin(), s_iconSamples.end(), [&](size_t i) {
            return Near(frame.bits[i], s_shotBits[i], 12);
        }));
        if (matching * 5 >= s_iconSamples.size() * 4) {
            if (!Current(session)) break;
            WaitForVBlank();
            WaitForVBlank();
            Log(L"真实桌面图标已画出：%zu/%zu 个采样匹配，等待 %lu 毫秒", matching, s_iconSamples.size(),
                GetTickCount() - start);
            return true;
        }
        Pause(50);
    }
    Log(L"撤下桌面图标照片：%zu/%zu 个采样匹配，等待 %lu 毫秒", matching, s_iconSamples.size(), GetTickCount() - start);
    return false;
}

// 确认照片与布局一致时，等真实图标重画后再撤掉照片。照片过期时直接撤掉。
void ShowIcons(UINT paintSession) {
    if (!s_hiddenList) return;
    HWND list = s_hiddenList;
    const bool diagnose = g_debugLog && s_coverShown;
    if (diagnose) LogCoverOnScreen();
    if (!paintSession) HideCover();
    bool painted = false;
    if (IsWindow(list)) {
        ShowWindow(list, SW_SHOWNA);
        if (RedrawWindow(list, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN) && paintSession)
            painted = WaitForIconPaint(list, paintSession);
    }
    HideCover();
    s_hiddenList = nullptr;
    s_hiddenNow = nullptr;
    SetDesktopIconsHiddenFlag(false);
    Log(painted ? L"显示桌面图标，像素匹配后撤下照片"
                : paintSession ? L"显示桌面图标，重绘等待结束后撤下照片" : L"显示桌面图标");
    if (diagnose) DiagnoseShot();
    ReleaseShot();  // 下一轮重新拍
}

// 上次藏起、没来得及显示回来的
void Recover() {
    if (s_hiddenList && !IsWindow(s_hiddenList)) ShowIcons();
    if (s_hiddenList || !SavedHidden()) return;
    Ref<IFolderView> view;
    if (!DesktopView(view)) return;  // 资源管理器没在运行：记号留着，它起来以后再试
    HWND list = IconList(view.p);
    if (list && !IsWindowVisible(list)) {
        ShowWindow(list, SW_SHOWNA);
        Log(L"上次藏起的桌面图标没显示回来，现在显示");
    }
    SetDesktopIconsHiddenFlag(false);
}

void ClearIconPositions(std::vector<IconPos>& icons) {
    for (const IconPos& icon : icons) CoTaskMemFree(icon.pidl);
    icons.clear();
}

void Clear() {
    ClearIconPositions(s_icons);
    s_layout.clear();
    s_mark.clear();
    s_recoveryKey.clear();
    s_recoveryWritten = false;
    s_deferredRestore = DeferredRestore::None;
}

// 用户正在桌面上按着鼠标主键（可能在拖图标）。在别的窗口上按着（拖窗口标题栏之类）不算。
// GetAsyncKeyState 看的是物理按键，左右键对调过的要看右键
bool DesktopPressed() {
    int key = GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON;
    if (!(GetAsyncKeyState(key) & 0x8000)) return false;
    POINT pt;
    if (!GetCursorPos(&pt)) return false;
    HWND root = GetAncestor(WindowFromPoint(pt), GA_ROOT);
    wchar_t cls[32] = {};
    if (!root || !GetClassNameW(root, cls, 32)) return false;
    return !wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW");
}

std::wstring RecoveryLayoutKey(IFolderView* view, HWND list) {
    RECT rect;
    POINT spacing{};
    const auto monitors = MonitorsInOrder();
    if (monitors.empty() || !GetWindowRect(list, &rect) || FAILED(view->GetSpacing(&spacing)) ||
        spacing.x <= 0 || spacing.y <= 0) return {};
    std::wostringstream key;
    auto appendRect = [&](const RECT& r) { key << L' ' << r.left << L' ' << r.top << L' ' << r.right << L' ' << r.bottom; };
    appendRect(rect);
    key << L' ' << spacing.x << L' ' << spacing.y << L' ' << monitors.size();
    for (HMONITOR monitor : monitors) {
        MONITORINFO mi{sizeof(mi)};
        std::wstring name = MonitorKey(monitor);
        if (name.empty() || !GetMonitorInfoW(monitor, &mi)) return {};
        key << L' ' << std::quoted(name) << L' ' << std::lround(96 * MonitorScale(monitor));
        appendRect(mi.rcMonitor);
        appendRect(mi.rcWork);
    }
    return key.str();
}

DesktopIconView ReadDesktopIconView(IFolderView* view) {
    Ref<IFolderView2> details;
    DesktopIconView result;
    DWORD flags = 0;
    if (FAILED(view->QueryInterface(IID_PPV_ARGS(&details.p))) || !details ||
        FAILED(details->GetViewModeAndIconSize(&result.mode, &result.iconSize)) ||
        FAILED(details->GetCurrentFolderFlags(&flags))) return {};
    result.snapToGrid = (flags & FWF_SNAPTOGRID) != 0;
    return result;
}

struct MonitorLayout {
    std::wstring name;
    int dpi = 0;
    RECT screen{}, work{};
};

struct DesktopLayout {
    RECT list{};
    POINT spacing{};
    std::vector<MonitorLayout> monitors;
};

bool ReadLayoutKey(const std::wstring& key, DesktopLayout& layout) {
    auto readRect = [](std::wistream& input, RECT& rect) {
        return static_cast<bool>(input >> rect.left >> rect.top >> rect.right >> rect.bottom);
    };
    std::wistringstream input(key);
    DesktopLayout parsed;
    int count = 0;
    if (!readRect(input, parsed.list) || !(input >> parsed.spacing.x >> parsed.spacing.y >> count) ||
        parsed.spacing.x <= 0 || parsed.spacing.y <= 0 || count <= 0) return false;
    for (int i = 0; i < count; ++i) {
        MonitorLayout monitor;
        if (!(input >> std::quoted(monitor.name) >> monitor.dpi) ||
            !readRect(input, monitor.screen) || !readRect(input, monitor.work)) return false;
        parsed.monitors.push_back(std::move(monitor));
    }
    if (!(input >> std::ws).eof()) return false;
    layout = std::move(parsed);
    return true;
}

// 工作区只能扩大，屏幕位置、缩放和桌面列表的坐标系保持一致。
bool WorkAreaExpanded(const DesktopLayout& saved, const DesktopLayout& current) {
    if (saved.monitors.size() != current.monitors.size() || !EqualRect(&saved.list, &current.list)) return false;
    bool wider = false, taller = false;
    for (size_t i = 0; i < saved.monitors.size(); ++i) {
        const auto& before = saved.monitors[i];
        const auto& after = current.monitors[i];
        if (before.name != after.name || before.dpi != after.dpi || !EqualRect(&before.screen, &after.screen) ||
            before.work.left < after.work.left || before.work.top < after.work.top ||
            before.work.right > after.work.right || before.work.bottom > after.work.bottom) return false;
        wider |= before.work.left != after.work.left || before.work.right != after.work.right;
        taller |= before.work.top != after.work.top || before.work.bottom != after.work.bottom;
    }
    return (wider || taller) && (wider || saved.spacing.x == current.spacing.x) &&
           (taller || saved.spacing.y == current.spacing.y);
}

bool PositionMatches(POINT actual, POINT saved) {
    return actual.x == saved.x && actual.y == saved.y;
}

struct WorkAreaExpansion {
    DesktopLayout saved, current;
};

bool CheckRecoveryLayout(IFolderView* view, const RecoveryRecord& record, const std::wstring& currentKey,
                         const DesktopIconView* savedView, std::optional<WorkAreaExpansion>& grid) {
    grid.reset();
    if (currentKey.empty()) return false;
    if (currentKey == record.key) return true;
    WorkAreaExpansion expansion;
    if (!savedView || savedView->iconSize <= 0 || !ReadLayoutKey(record.key, expansion.saved) ||
        !ReadLayoutKey(currentKey, expansion.current) || !WorkAreaExpanded(expansion.saved, expansion.current) ||
        !(ReadDesktopIconView(view) == *savedView)) return false;
    if (savedView->snapToGrid) grid = std::move(expansion);
    return true;
}

// 对齐网格时，从每块屏幕的实际图标读出格线偏移，按行列恢复，避免下方各行的像素偏差累积到相邻格。
bool MapGridPositions(const WorkAreaExpansion& grid, const IconPositions& saved, const std::vector<IconPos>& current,
                      IconPositions& result) {
    struct GridPosition {
        size_t monitor;
        long long x, y;  // 相对于该屏工作区左上角
    };
    auto locate = [](const DesktopLayout& layout, POINT point) -> std::optional<GridPosition> {
        const long long x = static_cast<long long>(point.x) + layout.list.left;
        const long long y = static_cast<long long>(point.y) + layout.list.top;
        std::optional<GridPosition> found;
        for (size_t i = 0; i < layout.monitors.size(); ++i) {
            const RECT& work = layout.monitors[i].work;
            if (x < work.left || x >= work.right || y < work.top || y >= work.bottom) continue;
            if (found) return std::nullopt;
            found = GridPosition{i, x - work.left, y - work.top};
        }
        return found;
    };
    auto learnOrigin = [](std::optional<POINT>& origin, const GridPosition& position, POINT spacing) {
        POINT offset{static_cast<LONG>(position.x % spacing.x), static_cast<LONG>(position.y % spacing.y)};
        if (origin) return PositionMatches(*origin, offset);
        origin = offset;
        return true;
    };
    std::vector<std::optional<POINT>> savedOrigins(grid.saved.monitors.size());
    std::vector<std::optional<POINT>> currentOrigins(grid.current.monitors.size());
    for (const auto& entry : saved) {
        const auto position = locate(grid.saved, entry.second);
        if (!position || !learnOrigin(savedOrigins[position->monitor], *position, grid.saved.spacing)) return false;
    }
    for (const IconPos& icon : current) {
        const auto position = locate(grid.current, icon.pt);
        if (!position || !learnOrigin(currentOrigins[position->monitor], *position, grid.current.spacing)) return false;
    }
    IconPositions mapped;
    mapped.reserve(saved.size());
    for (const auto& [name, point] : saved) {
        const auto position = locate(grid.saved, point);
        const size_t monitor = position->monitor;
        const POINT oldOrigin = *savedOrigins[monitor];
        // 新工作区的这块屏尚无图标时，沿用同一视图保存在该屏的偏移；摆放后仍核对精确坐标。
        const POINT newOrigin = currentOrigins[monitor].value_or(oldOrigin);
        if (newOrigin.x >= grid.current.spacing.x || newOrigin.y >= grid.current.spacing.y) return false;
        const long long column = (position->x - oldOrigin.x) / grid.saved.spacing.x;
        const long long row = (position->y - oldOrigin.y) / grid.saved.spacing.y;
        const RECT& work = grid.current.monitors[monitor].work;
        const long long x = static_cast<long long>(work.left) + newOrigin.x + column * grid.current.spacing.x;
        const long long y = static_cast<long long>(work.top) + newOrigin.y + row * grid.current.spacing.y;
        if (x >= work.right || y >= work.bottom) return false;
        const long long viewX = x - grid.current.list.left;
        const long long viewY = y - grid.current.list.top;
        if (viewX < LONG_MIN || viewX > LONG_MAX || viewY < LONG_MIN || viewY > LONG_MAX) return false;
        mapped.emplace(name, POINT{static_cast<LONG>(viewX), static_cast<LONG>(viewY)});
    }
    result = std::move(mapped);
    return true;
}

const IconPositions* RecoveryTargets(const RecoveryRecord& record, const std::vector<IconPos>& icons,
                                     const std::optional<WorkAreaExpansion>& grid, IconPositions& mapped) {
    if (!grid) return &record.positions;
    return MapGridPositions(*grid, record.positions, icons, mapped) ? &mapped : nullptr;
}

bool SavedViewMatches(IFolderView* view) {
    return s_savedList && IconList(view) == s_savedList &&
           (s_recoveryKey.empty() || RecoveryLayoutKey(view, s_savedList) == s_recoveryKey);
}

std::wstring IconParsingName(IShellFolder* folder, PCUITEMID_CHILD child) {
    Ref<IShellItem> item;
    if (!folder || FAILED(SHCreateItemWithParent(nullptr, folder, child, IID_PPV_ARGS(&item.p))) || !item) return {};
    PWSTR name = nullptr;
    std::wstring result;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING, &name)) && name) result = name;
    CoTaskMemFree(name);
    return result;
}

bool ReadDesktopIcons(IFolderView* view, std::vector<IconPos>& icons, bool names) {
    Ref<IShellFolder> folder;
    if (names && FAILED(view->GetFolder(IID_PPV_ARGS(&folder.p)))) return false;
    Ref<IEnumIDList> items;
    if (FAILED(view->Items(SVGIO_ALLVIEW, IID_PPV_ARGS(&items.p))) || !items) return false;
    for (;;) {
        PITEMID_CHILD child = nullptr;
        HRESULT result = items->Next(1, &child, nullptr);
        if (result != S_OK || !child) {
            CoTaskMemFree(child);
            if (result == S_FALSE) return true;
            ClearIconPositions(icons);
            return false;
        }
        POINT pt;
        if (SUCCEEDED(view->GetItemPosition(child, &pt))) icons.push_back({child, pt, IconParsingName(folder.p, child)});
        else CoTaskMemFree(child);
    }
}

void RememberVerifiedLayout(const std::wstring& key, const std::vector<IconPos>& icons, ULONGLONG explorer,
                            DesktopIconView iconView = {}) {
    RecoveryRecord record{key, {}, explorer};
    record.positions.reserve(icons.size());
    for (const IconPos& icon : icons) {
        if (icon.name.empty() || !record.positions.emplace(icon.name, icon.pt).second) {
            s_verifiedLayout = {};
            return;
        }
    }
    s_verifiedLayout = {std::move(record), GetTickCount64(), iconView};
}

// 空闲时只更新内存。退出或刚完成全屏还原时，也把这份位置留给下次启动。
void SaveCheckpoint(UINT session, bool requireCurrent, bool persist = true) {
    if (!Current(session) || DesktopPressed()) return;
    Ref<IFolderView> view;
    if (!DesktopView(view)) return;
    const HWND list = IconList(view.p);
    const ULONGLONG explorer = ExplorerStarted(list);
    if (!explorer || (!persist && !IsWindowVisible(list))) return;
    if (!persist && !CheckpointIsCurrent(s_verifiedLayout.record, explorer) && s_verifiedLayout.Recent(GetTickCount64()))
        return;  // 新 Explorer 先等就绪通知，不能用刚加载的位置覆盖崩溃前的记录。
    const std::wstring path = RecoveryPath();
    RecoveryRecord old;
    if (requireCurrent && ReadRecovery(path, old) && !CheckpointIsCurrent(old, explorer) &&
        s_recoveryTouchedExplorer != explorer && (persist || old.Pending()))
        return;
    const HRESULT arrange = view->GetAutoArrange();
    if (arrange == S_OK) {
        s_verifiedLayout = {};
        if (persist && Current(session)) DeleteFileW(path.c_str());
        return;
    }
    const std::wstring key = RecoveryLayoutKey(view.p, list);
    if (arrange != S_FALSE || key.empty()) return;
    std::vector<IconPos> icons;
    if (!ReadDesktopIcons(view.p, icons, true)) return;
    int count = 0;
    if (!icons.empty() && SUCCEEDED(view->ItemCount(SVGIO_ALLVIEW, &count)) && count == static_cast<int>(icons.size()) &&
        key == RecoveryLayoutKey(view.p, list) && ExplorerStarted(list) == explorer && Current(session) && !DesktopPressed()) {
        RememberVerifiedLayout(key, icons, explorer, ReadDesktopIconView(view.p));
        if (persist && WriteRecovery(path, key, icons, explorer))
            Log(L"已确认桌面图标布局，保留 %zu 个位置供下次开机恢复", icons.size());
    }
    ClearIconPositions(icons);
}

bool HasOnlyRecordedIcons(const RecoveryRecord& record, const std::unordered_map<std::wstring, size_t>& counts) {
    return std::all_of(counts.begin(), counts.end(), [&](const auto& icon) {
        return icon.second == 1 && record.positions.count(icon.first);
    });
}

bool HasSameIcons(const RecoveryRecord& record, const std::unordered_map<std::wstring, size_t>& counts) {
    return counts.size() == record.positions.size() && HasOnlyRecordedIcons(record, counts);
}

bool PersistRestartLayout(const VerifiedLayout& layout) {
    return WriteRecoveryRecord(RecoveryPath(), layout.record, layout.record.explorer, &layout.view);
}

enum class RecordDesktopState { Incompatible, NeedsRestore, AlreadyAligned };

RecordDesktopState InspectDesktopAgainstRecord(IFolderView* view, HWND list, const RecoveryRecord& record,
                                               const DesktopIconView* savedView = nullptr) {
    if (!view || !list || record.positions.empty()) return RecordDesktopState::Incompatible;
    const std::wstring currentKey = RecoveryLayoutKey(view, list);
    std::optional<WorkAreaExpansion> grid;
    if (!CheckRecoveryLayout(view, record, currentKey, savedView, grid)) return RecordDesktopState::Incompatible;
    std::vector<IconPos> icons;
    if (!ReadDesktopIcons(view, icons, true) || icons.empty()) return RecordDesktopState::NeedsRestore;
    int count = 0;
    if (FAILED(view->ItemCount(SVGIO_ALLVIEW, &count)) || count != static_cast<int>(icons.size())) {
        ClearIconPositions(icons);
        return RecordDesktopState::NeedsRestore;
    }
    std::unordered_map<std::wstring, size_t> counts;
    for (const IconPos& icon : icons) ++counts[icon.name];
    if (savedView && !HasSameIcons(record, counts)) {
        ClearIconPositions(icons);
        return HasOnlyRecordedIcons(record, counts) ? RecordDesktopState::NeedsRestore : RecordDesktopState::Incompatible;
    }
    IconPositions mapped;
    const IconPositions* targets = RecoveryTargets(record, icons, grid, mapped);
    if (!targets) {
        ClearIconPositions(icons);
        return RecordDesktopState::NeedsRestore;
    }
    size_t matched = 0;
    bool aligned = true;
    for (const IconPos& icon : icons) {
        auto saved = targets->find(icon.name);
        if (saved == targets->end() || counts[icon.name] != 1) continue;
        ++matched;
        if (!PositionMatches(icon.pt, saved->second)) {
            aligned = false;
            break;
        }
    }
    ClearIconPositions(icons);
    if (!matched) return RecordDesktopState::Incompatible;
    return aligned ? RecordDesktopState::AlreadyAligned : RecordDesktopState::NeedsRestore;
}

// 批量摆放图标并核对落点，减少对齐网格时的互相挤位。重试期间只提交已保存的位置。
template <class View, class Pred>
bool PositionItems(View* view, const std::vector<PCUITEMID_CHILD>& pidls, const std::vector<POINT>& targets,
                   bool allowMissing, const Pred& canContinue) {
    if (pidls.empty()) return true;
    auto applyBatch = [&](std::vector<PCUITEMID_CHILD>& items, std::vector<POINT> pts) {
        if (!canContinue()) return;
        if (SUCCEEDED(view->SelectAndPositionItems(static_cast<UINT>(items.size()), items.data(), pts.data(),
                                                   SVSI_POSITIONITEM)))
            return;
        for (size_t i = 0; i < items.size() && canContinue(); ++i) {
            PCUITEMID_CHILD one[1] = {items[i]};
            view->SelectAndPositionItems(1, one, &pts[i], SVSI_POSITIONITEM);
        }
    };

    std::vector<PCUITEMID_CHILD> remaining = pidls;
    std::vector<POINT> remainingPts = targets;
    for (int pass = 0; pass < 3 && !remaining.empty(); ++pass) {
        if (!canContinue()) return false;
        applyBatch(remaining, remainingPts);
        std::vector<PCUITEMID_CHILD> nextPidls;
        std::vector<POINT> nextPts;
        for (size_t i = 0; i < pidls.size(); ++i) {
            if (!canContinue()) return false;
            POINT actual{};
            if (FAILED(view->GetItemPosition(pidls[i], &actual))) {
                if (allowMissing) continue;
                nextPidls.push_back(pidls[i]);
                nextPts.push_back(targets[i]);
            } else if (!PositionMatches(actual, targets[i])) {
                nextPidls.push_back(pidls[i]);
                nextPts.push_back(targets[i]);
            }
        }
        if (nextPidls.empty()) return true;
        remaining = std::move(nextPidls);
        remainingPts = std::move(nextPts);
    }
    return false;
}

void ParkPendingRestartRecovery();

// 只用当前 Explorer 枚举出来的 PIDL。运行中重启还要求图标名单一致、新列表属于预期的 Explorer。
bool RestoreRecord(UINT session, const RecoveryRecord& record, bool confirm, ULONGLONG replacementExplorer = 0,
                   const DesktopIconView& savedIconView = {}) {
    const auto canRestore = [&] {
        return Current(session) && (!replacementExplorer || s_restartRecoveryEnabled) && !DesktopPressed();
    };
    if (!canRestore()) return false;
    Ref<IFolderView> view;
    if (!DesktopView(view)) {
        if (confirm) Log(L"恢复桌面图标：资源管理器的桌面列表还未就绪，保留布局记录");
        return false;
    }
    HWND list = IconList(view.p);
    const ULONGLONG explorer = ExplorerStarted(list);
    if (replacementExplorer && (explorer != replacementExplorer || !IsWindowVisible(list))) return false;
    if (CheckpointIsCurrent(record, explorer) || (explorer && explorer == s_recoveryTouchedExplorer)) return true;
    if (record.explorer && !explorer) return false;
    std::wstring currentKey = RecoveryLayoutKey(view.p, list);
    const bool changedWorkArea = currentKey != record.key;
    std::optional<WorkAreaExpansion> grid;
    if (!CheckRecoveryLayout(view.p, record, currentKey, replacementExplorer ? &savedIconView : nullptr, grid)) {
        if (confirm) Log(L"恢复桌面图标：显示配置与保存时不同，保留布局记录");
        return false;
    }
    const HRESULT arrange = view->GetAutoArrange();
    if (arrange == S_OK) {
        if (!replacementExplorer && Current(session)) DeleteFileW(RecoveryPath().c_str());
        return true;
    }
    if (arrange != S_FALSE) return false;
    std::vector<IconPos> icons;
    if (!ReadDesktopIcons(view.p, icons, true) || icons.empty()) return false;
    std::unordered_map<std::wstring, size_t> counts;
    for (const IconPos& icon : icons) ++counts[icon.name];
    if (replacementExplorer) {
        int count = 0;
        if (!HasSameIcons(record, counts) || FAILED(view->ItemCount(SVGIO_ALLVIEW, &count)) ||
            count != static_cast<int>(icons.size())) {
            ClearIconPositions(icons);
            return false;
        }
    }
    IconPositions mapped;
    const IconPositions* targets = RecoveryTargets(record, icons, grid, mapped);
    if (!targets) {
        ClearIconPositions(icons);
        if (confirm) Log(L"恢复桌面图标：当前网格无法与原格位匹配，保留布局记录");
        return false;
    }
    // 保留活的 PIDL 到最后一次验证，资源管理器后摆的图标可能会挤动前面已经摆好的。
    std::vector<const IconPos*> verify;
    std::vector<PCUITEMID_CHILD> movePidls;
    std::vector<POINT> movePts;
    for (const IconPos& icon : icons) {
        if (!canRestore()) {
            ClearIconPositions(icons);
            return false;
        }
        auto saved = targets->find(icon.name);
        if (saved == targets->end() || counts[icon.name] != 1) continue;
        verify.push_back(&icon);
        if (!PositionMatches(icon.pt, saved->second)) {
            movePidls.push_back(icon.pidl);
            movePts.push_back(saved->second);
        }
    }
    const int moved = static_cast<int>(movePidls.size());
    bool complete = PositionItems(view.p, movePidls, movePts, false, canRestore);
    // 核对全部已匹配图标；若被移动的图标顺带挤动了原本在原位的邻居，再统一补摆一次。
    for (int verifyPass = 0; verifyPass < 2 && complete; ++verifyPass) {
        std::vector<PCUITEMID_CHILD> bumpedPidls;
        std::vector<POINT> bumpedPts;
        for (const IconPos* icon : verify) {
            if (!canRestore()) {
                complete = false;
                break;
            }
            POINT actual{};
            auto saved = targets->find(icon->name);
            if (FAILED(view->GetItemPosition(icon->pidl, &actual))) {
                complete = false;
                break;
            }
            if (!PositionMatches(actual, saved->second)) {
                bumpedPidls.push_back(icon->pidl);
                bumpedPts.push_back(saved->second);
            }
        }
        if (!complete || bumpedPidls.empty()) break;
        if (verifyPass == 0)
            complete = PositionItems(view.p, bumpedPidls, bumpedPts, false, canRestore);
        else
            complete = false;
    }
    const size_t matched = verify.size();
    ClearIconPositions(icons);
    if (!complete || RecoveryLayoutKey(view.p, list) != currentKey || ExplorerStarted(list) != explorer ||
        (changedWorkArea && !(ReadDesktopIconView(view.p) == savedIconView)) || !canRestore())
        return false;
    if (replacementExplorer) {
        int count = 0;
        if (FAILED(view->ItemCount(SVGIO_ALLVIEW, &count)) || count != static_cast<int>(matched) ||
            ExplorerStarted(FindWindowW(L"Shell_TrayWnd", nullptr)) != explorer) return false;
    }
    if (!matched) {
        if (confirm) Log(L"恢复桌面图标：当前列表未匹配到已保存的图标");
        return false;
    }
    if (moved || confirm) {
        if (replacementExplorer) Log(L"资源管理器重启后恢复桌面图标，核对 %zu 个，归位 %d 个", matched, moved);
        else Log(L"从记录恢复桌面图标，核对 %zu 个，归位 %d 个，待匹配 %zu 个", matched, moved, record.positions.size() - matched);
    }
    // 初始化期间桌面列表可能被重新加载。保留完整坐标，最后一次核对完才标记为当前 Explorer 的布局。
    if (!confirm) return false;
    // 对齐网格时，记录已经精确核对过的新格位坐标。
    RecoveryRecord checkpoint{std::move(currentKey), grid ? std::move(mapped) : record.positions, explorer};
    const bool persisted = WriteRecoveryRecord(RecoveryPath(), checkpoint, explorer);
    if (explorer && HasSameIcons(record, counts)) {
        s_verifiedLayout = {std::move(checkpoint), GetTickCount64(), ReadDesktopIconView(view.p)};
    }
    return persisted;
}

bool ReadLayoutToRecover(RecoveryRecord& record, bool includeCheckpoint) {
    if (!ReadRecovery(RecoveryPath(), record)) return false;
    return record.restartView ? s_restartRecoveryEnabled.load() : (record.Pending() || includeCheckpoint);
}

bool RecoverLayout(UINT session, bool includeCheckpoint, bool confirm) {
    RecoveryRecord record;
    if (!ReadLayoutToRecover(record, includeCheckpoint)) return true;
    if (record.restartView) {
        const ULONGLONG explorer = ExplorerStarted(FindWindowW(L"Shell_TrayWnd", nullptr));
        if (!explorer || explorer == record.explorer) return false;
        return RestoreRecord(session, record, confirm, explorer, *record.restartView);
    }
    return RestoreRecord(session, record, confirm);
}

void DeferSavedLayout(DeferredRestore mode) {
    s_savedList = nullptr;
    s_recoveryWritten = true;
    s_deferredRestore = mode;
}

bool HasRestartLayout() {
    return s_restartRecoveryEnabled && s_verifiedLayout.Recent(GetTickCount64()) &&
           s_verifiedLayout.record.explorer != s_recoveryTouchedExplorer;
}

bool DeferRestartLayout(UINT session) {
    if (!Current(session) || !HasRestartLayout()) return false;
    if (PersistRestartLayout(s_verifiedLayout)) {
        DeferSavedLayout(DeferredRestore::PendingLayout);
    } else {
        // 记录没写入磁盘时仍保留快照，避免把重启后尚未归位的桌面采为新布局。
        s_savedList = nullptr;
        s_recoveryWritten = false;
        s_deferredRestore = DeferredRestore::InMemoryRestart;
        Log(L"无法写入重启恢复记录，保留内存中的桌面布局");
    }
    return true;
}

void FinishLayoutCapture(UINT session, bool capturedLayout, bool includeCheckpoint) {
    if (Discarded(session)) {
        ReleaseShot();
        if (capturedLayout) {
            // 截图超时前已确认的坐标仍然有效，正常走全屏退出后的恢复。
            Log(L"桌面截图超时，保留拍照前确认的图标位置");
        } else {
            Log(L"记图标位置太慢，取消本次采集");
            Clear();
            s_savedList = nullptr;
            if (Current(session)) {
                RecoveryRecord pending;
                if (ReadLayoutToRecover(pending, includeCheckpoint))
                    DeferSavedLayout(pending.Pending() ? DeferredRestore::PendingLayout : DeferredRestore::Checkpoint);
                else if (DeferRestartLayout(session))
                    Log(L"本次采集超时，保留崩溃前已验证的布局待退出全屏后恢复");
            }
        }
    }
    if (capturedLayout && Current(session)) s_verifiedLayout = {};
    if (s_icons.empty() && s_deferredRestore == DeferredRestore::None && !s_hiddenList) {
        std::lock_guard<std::mutex> guard(s_lock);
        if (session == s_session) s_snapshot = false;
    }
}

void Save(UINT session) {
    if (!Current(session)) return;
    ParkPendingRestartRecovery();
    const bool includeCheckpoint = s_deferredRestore == DeferredRestore::Checkpoint;
    Clear();
    s_savedList = nullptr;
    s_savedListRect = s_savedWork = s_savedScreen = {};
    double start = NowMs();
    bool capturedLayout = false;
    Recover();
    RecoveryRecord pending;
    auto deferPending = [&] {
        DeferSavedLayout(pending.Pending() ? DeferredRestore::PendingLayout : DeferredRestore::Checkpoint);
        Log(L"上次待恢复的桌面布局尚未归位，本次全屏保留旧记录待退出全屏后恢复");
    };
    Ref<IFolderView> view;
    if (!DesktopView(view)) {
        Log(L"找不到桌面，不记图标位置");
        if (ReadLayoutToRecover(pending, includeCheckpoint) && Current(session)) {
            deferPending();
            return;
        }
        if (DeferRestartLayout(session)) {
            Log(L"桌面尚未就绪，保留崩溃前已验证的布局待退出全屏后恢复");
        }
    } else {
        const HRESULT arrange = view->GetAutoArrange();
        s_savedList = IconList(view.p);
        const ULONGLONG explorer = s_savedList ? ExplorerStarted(s_savedList) : 0;
        // 上一轮恢复尚未归位，或刚接管一个尚未恢复的新 Explorer：不要拿当前错位的桌面去覆盖待恢复记录。
        if (arrange == S_FALSE && explorer && explorer != s_recoveryTouchedExplorer) {
            if (ReadLayoutToRecover(pending, includeCheckpoint) && !CheckpointIsCurrent(pending, explorer) &&
                InspectDesktopAgainstRecord(view.p, s_savedList, pending, pending.restartView ? &*pending.restartView : nullptr) ==
                    RecordDesktopState::NeedsRestore &&
                Current(session)) {
                deferPending();
                return;
            }
            if (HasRestartLayout() && s_verifiedLayout.record.explorer != explorer &&
                InspectDesktopAgainstRecord(view.p, s_savedList, s_verifiedLayout.record, &s_verifiedLayout.view) ==
                    RecordDesktopState::NeedsRestore &&
                DeferRestartLayout(session)) {
                Log(L"资源管理器刚重启且桌面尚未恢复，保留崩溃前布局待退出全屏后恢复");
                return;
            }
        }
        // 自动排列时图标的位置由顺序决定，工作区变回来以后自己就排回去了，不用摆；位置照样记下，用来判断排好了没有
        if (arrange == S_OK) {
            s_verifiedLayout = {};
            Log(L"桌面图标是自动排列的，不用摆回去");
        }
        if (arrange == S_FALSE) s_recoveryKey = RecoveryLayoutKey(view.p, s_savedList);
        if (!ReadDesktopIcons(view.p, s_icons, !s_recoveryKey.empty())) {
            s_recoveryKey.clear();
            ReadDesktopIcons(view.p, s_icons, false);
        }
        Log(L"记下 %d 个桌面图标的位置，用了 %.0f 毫秒", static_cast<int>(s_icons.size()), NowMs() - start);
        if (s_savedList) {
            MONITORINFO mi = {sizeof(mi)};
            HMONITOR monitor = MonitorFromWindow(s_savedList, MONITOR_DEFAULTTONEAREST);
            GetWindowRect(s_savedList, &s_savedListRect);
            if (GetMonitorInfoW(monitor, &mi)) {
                s_savedWork = mi.rcWork;
                s_savedScreen = mi.rcMonitor;
                s_savedScale = MonitorScale(monitor);
            }
            int count = 0;
            capturedLayout = !s_recoveryKey.empty() && !s_icons.empty() &&
                             SUCCEEDED(view->ItemCount(SVGIO_ALLVIEW, &count)) &&
                             count == static_cast<int>(s_icons.size()) &&
                             s_recoveryKey == RecoveryLayoutKey(view.p, s_savedList) &&
                             Current(session) && !Discarded(session);
            if (capturedLayout) {
                s_recoveryWritten = WriteRecovery(RecoveryPath(), s_recoveryKey, s_icons);
                if (s_recoveryWritten) {
                    if (s_recoveryTouchedExplorer == explorer) s_recoveryTouchedExplorer = 0;
                    Log(L"已保存本次全屏切换前的桌面图标位置");
                }
            }
            // 照片也要在打开自动隐藏之前拍：一打开资源管理器就开始挪图标，这时再找桌面、拍照都要排队等它，拍到的已经挪了
            if (!s_icons.empty() && WillHide(s_savedList)) Capture(s_savedList);
        } else if (GetSystemMetrics(SM_CMONITORS) == 1) {
            Log(L"找不到放桌面图标的窗口，不藏图标");
        }
    }
    FinishLayoutCapture(session, capturedLayout, includeCheckpoint);
}

// 记下的图标现在的位置。读不到桌面时返回空
std::vector<POINT> Read(int* viewCount) {
    if (viewCount) *viewCount = -1;
    std::vector<POINT> now;
    Ref<IFolderView> view;
    if (!DesktopView(view)) return now;
    if (viewCount) {
        int count = -1;
        if (SUCCEEDED(view->ItemCount(SVGIO_ALLVIEW, &count))) *viewCount = count;
    }
    for (const IconPos& icon : s_icons) {
        POINT pt = {LONG_MIN, LONG_MIN};
        view->GetItemPosition(icon.pidl, &pt);
        now.push_back(pt);
    }
    return now;
}

bool Same(const std::vector<POINT>& a, const std::vector<POINT>& b) {
    return !a.empty() && a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](const POINT& p, const POINT& q) { return p.x == q.x && p.y == q.y; });
}

bool Current(UINT session) {
    std::lock_guard<std::mutex> guard(s_lock);
    return session == s_session && !s_quit;
}

// 只挪位置变了的，返回挪了几个。
// onlyAt 不为空时只挪还停在 onlyAt 里那个位置上的（资源管理器又排了一遍）：位置又变了的是用户自己拖过的，不动
int Restore(UINT session, const std::vector<POINT>* onlyAt) {
    if (s_icons.empty() || !Current(session) || !SavedLayoutMatches()) return 0;
    Ref<IFolderView> view;
    if (!DesktopView(view) || view->GetAutoArrange() != S_FALSE || !SavedViewMatches(view.p)) return 0;
    std::vector<PCUITEMID_CHILD> batchPidls;
    std::vector<POINT> batchPts;
    std::vector<size_t> missingIndices;
    bool loggedExample = false;
    auto collectItem = [&](size_t i, PCUITEMID_CHILD pidl, POINT cur) {
        const IconPos& icon = s_icons[i];
        if (cur.x == icon.pt.x && cur.y == icon.pt.y) return;
        if (onlyAt && (i >= onlyAt->size() || (*onlyAt)[i].x != cur.x || (*onlyAt)[i].y != cur.y)) return;
        if (!loggedExample) {
            Log(L"桌面图标 (%ld,%ld) 摆回 (%ld,%ld)", cur.x, cur.y, icon.pt.x, icon.pt.y);
            loggedExample = true;
        }
        batchPidls.push_back(pidl);
        batchPts.push_back(icon.pt);
    };
    for (size_t i = 0; i < s_icons.size() && Current(session); ++i) {
        POINT cur{};
        if (FAILED(view->GetItemPosition(s_icons[i].pidl, &cur))) {
            if (!s_icons[i].name.empty()) missingIndices.push_back(i);
            continue;
        }
        collectItem(i, s_icons[i].pidl, cur);
    }
    // 若 SysListView32 期间发生刷新导致旧 PIDL 失效，按解析名称回查当前活的 PIDL。
    std::vector<IconPos> freshIcons;
    if (!missingIndices.empty() && Current(session)) {
        int count = 0;
        if (SUCCEEDED(view->ItemCount(SVGIO_ALLVIEW, &count)) && count > 0 && ReadDesktopIcons(view.p, freshIcons, true)) {
            std::unordered_map<std::wstring, const IconPos*> byName;
            for (const IconPos& icon : freshIcons) {
                if (icon.name.empty()) continue;
                auto [entry, inserted] = byName.try_emplace(icon.name, &icon);
                if (!inserted) entry->second = nullptr;
            }
            for (size_t i : missingIndices) {
                auto found = byName.find(s_icons[i].name);
                if (found != byName.end() && found->second) collectItem(i, found->second->pidl, found->second->pt);
            }
        }
    }
    const int moved = static_cast<int>(batchPidls.size());
    if (!batchPidls.empty()) {
        const auto canContinue = [&] { return Current(session); };
        PositionItems(view.p, batchPidls, batchPts, true, canContinue);
    }
    ClearIconPositions(freshIcons);
    return moved;
}

// 等 ms 毫秒。中途又打开了自动隐藏（会话变了）或者要退出时返回 false。
// pressed 不为空时顺便看用户有没有在桌面上按过鼠标
bool Wait(DWORD ms, UINT session, bool* pressed = nullptr) {
    for (DWORD start = GetTickCount(); GetTickCount() - start < ms;) {
        if (!Current(session)) return false;
        if (pressed && DesktopPressed()) *pressed = true;
        Pause(50);
    }
    return Current(session);
}

constexpr UINT kStartupPollMs = 200;
constexpr DWORD kStartupRetryMs = 1000;
constexpr DWORD kStartupRecoveryMs = 8000;
constexpr DWORD kExplorerSettleMs = 1800;
constexpr DWORD kIdleLayoutCheckMs = 60000;
constexpr DWORD kDesktopIdleCaptureMs = 5000;
HWND s_lastIdleDesktop = nullptr;  // 主线程
DWORD s_idleChecked = 0;
bool s_desktopTouched = false;
bool s_desktopForgetSent = false;

struct StartupRecovery {
    UINT_PTR timer = 0;
    UINT session = 0;
    DWORD started = 0;
    DWORD checked = 0;
    bool includeCheckpoint = false;
    ULONGLONG replacementExplorer = 0;
    VerifiedLayout restartLayout;

    bool Final(DWORD now) const { return now - started >= kStartupRecoveryMs; }
    bool Due(DWORD now) const { return Final(now) || now - checked >= kStartupRetryMs; }
} s_startupRecovery;

void StopStartupRecovery() {
    if (s_startupRecovery.timer) KillTimer(nullptr, s_startupRecovery.timer);
    s_startupRecovery = {};
}

// 恢复定时器结束前 Explorer 还可能重新加载桌面。被全屏打断时保留崩溃前的快照。
void ParkPendingRestartRecovery() {
    if (s_startupRecovery.timer && s_startupRecovery.includeCheckpoint)
        s_deferredRestore = DeferredRestore::Checkpoint;
    if (s_startupRecovery.timer && s_startupRecovery.replacementExplorer && s_restartRecoveryEnabled &&
        s_startupRecovery.replacementExplorer != s_recoveryTouchedExplorer &&
        s_startupRecovery.restartLayout.Recent(GetTickCount64())) {
        if (s_verifiedLayout.record.positions.empty() ||
            s_startupRecovery.restartLayout.checked > s_verifiedLayout.checked) {
            s_verifiedLayout = s_startupRecovery.restartLayout;
        }
    }
    StopStartupRecovery();
}

bool StartLayoutRecovery(UINT session, bool includeCheckpoint, ULONGLONG replacementExplorer = 0,
                         const VerifiedLayout& restartLayout = {}) {
    if (!Current(session)) return false;
    const DWORD now = GetTickCount();
    StopStartupRecovery();
    // Explorer 可能先显示上一份列表，任务栏就绪数秒后再清空、重新加载。定时检查不占住图标线程。
    const UINT_PTR timer = SetTimer(nullptr, 0, kStartupPollMs, nullptr);
    if (!timer) {
        if (!replacementExplorer && !GetRestoreAutoHideFlag()) RecoverLayout(session, includeCheckpoint, false);
        return false;
    }
    s_startupRecovery = {timer, session, now, now - kStartupRetryMs, includeCheckpoint, replacementExplorer, restartLayout};
    return true;
}

void ExtendLayoutRecovery(UINT session, DWORD now) {
    if (s_startupRecovery.timer && !s_startupRecovery.replacementExplorer && s_startupRecovery.session == session &&
        !s_startupRecovery.Final(now) && Current(session))
        s_startupRecovery.started = now;
}

void RecoverAfterExplorerRestart(UINT session, ULONGLONG explorer, ULONGLONG now) {
    const RecoveryRecord& previous = s_verifiedLayout.record;
    if (!s_restartRecoveryEnabled || !explorer || explorer == previous.explorer || !s_verifiedLayout.Recent(now))
        return;
    if (StartLayoutRecovery(session, false, explorer, s_verifiedLayout)) s_verifiedLayout = {};
}

void HandleTaskbarReady(UINT session, bool allowRestartRecovery, ULONGLONG explorer, ULONGLONG now) {
    if (!Current(session)) return;
    if (s_startupRecovery.timer && s_startupRecovery.session != session) ParkPendingRestartRecovery();
    if (!s_startupRecovery.timer) {
        if (allowRestartRecovery) RecoverAfterExplorerRestart(session, explorer, now);
        return;
    }
    const DWORD tick = static_cast<DWORD>(now);
    if (!s_startupRecovery.replacementExplorer) {
        ExtendLayoutRecovery(session, tick);
        return;
    }
    // 连续重启时沿用原始快照，只给当前的新进程重新计时。
    if (allowRestartRecovery && explorer && explorer != s_startupRecovery.replacementExplorer &&
        explorer != s_startupRecovery.restartLayout.record.explorer && s_startupRecovery.restartLayout.Recent(now)) {
        s_startupRecovery.replacementExplorer = explorer;
        s_startupRecovery.started = tick;
        s_startupRecovery.checked = tick - kStartupRetryMs;
    }
}

void ForgetLayoutWhileOnDesktop(ULONGLONG explorer) {
    if (!explorer) return;
    if (CheckpointIsCurrent(s_verifiedLayout.record, explorer)) s_verifiedLayout = {};
    const bool recovering = s_startupRecovery.timer &&
                            (!s_startupRecovery.replacementExplorer || explorer == s_startupRecovery.replacementExplorer);
    RecoveryRecord record;
    const std::wstring path = RecoveryPath();
    const bool pending = ReadRecovery(path, record) &&
                         (record.Pending() || (recovering && !CheckpointIsCurrent(record, explorer)));
    if (!recovering && !pending) return;
    s_recoveryTouchedExplorer = explorer;
    s_verifiedLayout = {};
    if (recovering) StopStartupRecovery();
    // 用户位置优先，即使上一轮定时器已超时，也不能在下次切换时再用待恢复记录。
    if (pending && !DeleteFileW(path.c_str()))
        Log(L"桌面有用户操作，停止恢复，但未能删除旧布局记录");
}

void PollStartupRecovery(DWORD now) {
    if (!Current(s_startupRecovery.session)) {
        ParkPendingRestartRecovery();
        return;
    }
    if (s_startupRecovery.replacementExplorer &&
        (!s_restartRecoveryEnabled || !s_startupRecovery.restartLayout.Recent(GetTickCount64()))) {
        StopStartupRecovery();
        return;
    }
    if (DesktopPressed()) {
        ForgetLayoutWhileOnDesktop(ExplorerStarted(GetShellWindow()));
        StopStartupRecovery();
        return;
    }
    const bool final = s_startupRecovery.Final(now);
    if (GetRestoreAutoHideFlag()) {
        if (final) StopStartupRecovery();
        return;
    }
    if (s_startupRecovery.replacementExplorer && now - s_startupRecovery.started < kExplorerSettleMs) return;
    if (!s_startupRecovery.Due(now)) return;
    s_startupRecovery.checked = now;
    if (s_startupRecovery.replacementExplorer) {
        RestoreRecord(s_startupRecovery.session, s_startupRecovery.restartLayout.record, final,
                      s_startupRecovery.replacementExplorer, s_startupRecovery.restartLayout.view);
        if (final) StopStartupRecovery();
        return;
    }
    if (s_startupRecovery.includeCheckpoint && GetFileAttributesW(RecoveryPath().c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (final) {
            SaveCheckpoint(s_startupRecovery.session, true);
            StopStartupRecovery();
        }
        return;
    }
    if (RecoverLayout(s_startupRecovery.session, s_startupRecovery.includeCheckpoint, final) || final) StopStartupRecovery();
}

// 用户正在桌面上按着鼠标：等松开，最多 10 秒
bool WaitReleased(UINT session, bool& pressed) {
    for (DWORD start = GetTickCount(); DesktopPressed() && GetTickCount() - start < 10000;) {
        pressed = true;
        if (!Wait(100, session)) return false;
    }
    return !DesktopPressed();
}

// 桌面重新排列图标是资源管理器过一会儿才做的：每 150 毫秒读一次位置，连续两次没变（或者等了 2 秒）再摆回去。
// 用户在桌面上按着鼠标（可能在拖图标）时不算排好，等松开。
// 期间用户在桌面上按过鼠标（pressed）的话，只摆从按下之前到现在没动过的：动过的可能是用户自己拖的
bool RestoreWhenSettled(UINT session, bool& pressed, bool& listLost) {
    s_layout.clear();
    listLost = false;
    if (!Current(session)) return false;
    if (s_icons.empty()) return true;
    auto checkListLost = [&] {
        if (s_savedList && !IsWindow(s_savedList)) {
            listLost = true;
            return true;
        }
        return false;
    };
    if (checkListLost()) return false;
    const bool canDrag = !s_hiddenList;
    int viewCount = -1;
    std::vector<POINT> last = Read(&viewCount);
    std::vector<POINT> beforePress = last;  // 第一次按下之前最后读到的（资源管理器那时已经排过的也在里面）
    int stable = 0;
    for (DWORD start = GetTickCount(); stable < 2 && GetTickCount() - start < 2000;) {
        if (!Wait(150, session, canDrag ? &pressed : nullptr)) return false;
        if (checkListLost()) return false;
        std::vector<POINT> now = Read(&viewCount);
        const int readable = static_cast<int>(
            std::count_if(now.begin(), now.end(), [](POINT pt) { return pt.x != LONG_MIN; }));
        const int expected = viewCount > 0 ? std::min<int>(viewCount, static_cast<int>(s_icons.size())) : 1;
        const bool readIcons = viewCount != 0 && readable >= expected;
        stable = readIcons && Same(now, last) && (!canDrag || !DesktopPressed()) && SavedLayoutMatches() ? stable + 1 : 0;
        if (!pressed) beforePress = now;
        last = std::move(now);
    }
    if (canDrag && !WaitReleased(session, pressed)) return false;
    if (!Current(session) || checkListLost()) return false;
    if (!SavedLayoutMatches()) {
        Log(L"桌面工作区或缩放和记录不一致，沿用资源管理器的图标位置");
        return true;
    }
    if (pressed) {
        last = Read();  // 松开以后的位置
        // 和按下之前不一样的可能是用户刚拖过的：第二遍别把它当成“还停在资源管理器排的位置上”
        for (size_t i = 0; i < last.size(); ++i)
            if (i >= beforePress.size() || last[i].x != beforePress[i].x || last[i].y != beforePress[i].y)
                last[i] = {LONG_MIN, LONG_MIN};
    }
    s_layout = std::move(last);
    if (pressed) Log(L"用户在桌面上按过鼠标，只摆没被拖过的图标");
    const int moved = Restore(session, pressed ? &beforePress : nullptr);
    Log(L"桌面图标摆回原位 %d 个", moved);
    // 资源管理器可能紧接着再排一次（或者刚关自动隐藏时稍晚才开始排）。真实图标还藏着时，再观察并补一次。
    if (!canDrag) {
        if (!Wait(250, session)) return false;
        if (checkListLost()) return false;
        if (int changed = Restore(session, nullptr)) Log(L"又摆回 %d 个桌面图标", changed);
    }
    return Current(session) && !checkListLost();
}

// 读取至少一个有效图标，确认其余能读到的图标也都在记下的位置。
bool AtSaved(const std::vector<POINT>& now, bool allowMissing) {
    if (now.size() != s_icons.size()) return false;
    bool found = false;
    for (size_t i = 0; i < now.size(); ++i) {
        if (now[i].x == LONG_MIN) {
            if (!allowMissing) return false;
            continue;
        }
        if (now[i].x != s_icons[i].pt.x || now[i].y != s_icons[i].pt.y) return false;
        found = true;
    }
    return found;
}

void SignalSaved(UINT session) {
    std::lock_guard<std::mutex> guard(s_lock);
    if (session == s_session) SetEvent(s_savedEvent);
}

// 这一轮用完了：会话没变（没有又打开自动隐藏）就丢掉记下的位置，下次打开前重新记
void Done(UINT session) {
    {
        std::lock_guard<std::mutex> guard(s_lock);
        if (session != s_session) return;
        Clear();
        s_snapshot = false;
    }
}

void KeepRestoredLayout(UINT session, bool pressed) {
    if (!s_recoveryWritten || !Current(session) || !SavedLayoutMatches()) return;
    if (pressed) {
        SaveCheckpoint(session, false);  // 保留用户这一轮拖过的图标位置
        return;
    }
    const ULONGLONG explorer = ExplorerStarted(s_savedList);
    if (!explorer) return;
    const auto positions = Read();
    if (AtSaved(positions) && SavedLayoutMatches() && Current(session)) {
        Ref<IFolderView> view;
        if (!DesktopView(view) || view->GetAutoArrange() != S_FALSE || !SavedViewMatches(view.p) || !Current(session)) return;
        if (AtSaved(positions, false)) RememberVerifiedLayout(s_recoveryKey, s_icons, explorer, ReadDesktopIconView(view.p));
        if (WriteRecovery(RecoveryPath(), s_recoveryKey, s_icons, explorer))
            Log(L"桌面图标已归位，保留已验证的布局供下次开机恢复");
    }
}

void RestoreDesktop(UINT session) {
    if (Current(session) && (s_deferredRestore != DeferredRestore::None || (s_savedList && !IsWindow(s_savedList)))) {
        HideCover();
        ReleaseShot();
        Recover();
        // 桌面列表消失或延后恢复时，只接回待恢复布局。
        if (s_deferredRestore == DeferredRestore::InMemoryRestart)
            RecoverAfterExplorerRestart(session, ExplorerStarted(FindWindowW(L"Shell_TrayWnd", nullptr)), GetTickCount64());
        else if (s_recoveryWritten || s_deferredRestore != DeferredRestore::None)
            StartLayoutRecovery(session, s_deferredRestore == DeferredRestore::Checkpoint);
        Done(session);
        return;
    }
    const bool wasHidden = s_hiddenList != nullptr;
    bool pressed = false;
    bool listLost = false;
    if (RestoreWhenSettled(session, pressed, listLost) && Current(session)) {
        const bool aligned = wasHidden && s_coverShown && s_iconSamples.size() >= kMinIconSamples &&
                             AtSaved(Read(), false) && SavedLayoutMatches();
        if (!Current(session)) return;
        ShowIcons(aligned ? session : 0);
        // 无论单屏还是多屏，都在显示后再观察一小段时间，拦住资源管理器延迟或显示后触发的二次重排；用户拖过则避开。
        if (!s_icons.empty() && Wait(1000, session, &pressed)) {
            if (s_savedList && !IsWindow(s_savedList)) {
                listLost = true;
            } else if (!wasHidden) {
                if (!s_layout.empty() && WaitReleased(session, pressed))
                    if (int moved = Restore(session, pressed ? &s_layout : nullptr)) Log(L"又摆回 %d 个桌面图标", moved);
            } else if (!pressed && WaitReleased(session, pressed) && !AtSaved(Read())) {
                if (int moved = Restore(session, nullptr)) Log(L"显示后又摆回 %d 个桌面图标", moved);
            }
        }
        if (Current(session) && s_savedList && !IsWindow(s_savedList)) {
            listLost = true;
        } else {
            KeepRestoredLayout(session, pressed);
        }
    }
    if (Current(session) && (listLost || (s_savedList && !IsWindow(s_savedList)))) {
        HideCover();
        ReleaseShot();
        Recover();
        if (s_recoveryWritten) StartLayoutRecovery(session, false);
    }
    Done(session);
}

DWORD WINAPI ThreadProc(LPVOID ready) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    MSG msg;
    PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);  // 建好消息队列以后才能收 PostThreadMessage
    SetEvent(static_cast<HANDLE>(ready));
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.hwnd) {  // 照片窗口的消息
            DispatchMessageW(&msg);
            continue;
        }
        if (s_quit) continue;
        switch (msg.message) {
            case WM_TIMER:
                if (s_startupRecovery.timer && msg.wParam == s_startupRecovery.timer) PollStartupRecovery(GetTickCount());
                break;
            case kCmdSave: {
                Save(static_cast<UINT>(msg.wParam));
                // 照片现在就垫上：回到桌面时不管多快都不会先露出没有图标的桌面。藏好了再让动画线程去开自动隐藏，
                // 免得资源管理器在图标还露着时就挪它们。已经要退出（会话变了）就不藏
                if (Current(static_cast<UINT>(msg.wParam)) && !Discarded(static_cast<UINT>(msg.wParam))) CoverAndHide();
                SignalSaved(static_cast<UINT>(msg.wParam));
                MaskCover();  // 自动隐藏可以去开了，这时图标已经藏好、照片盖着，再把照片改成只盖图标
                break;
            }
            case kCmdRehide:
                Reshoot(static_cast<UINT>(msg.wParam));
                if (Current(static_cast<UINT>(msg.wParam)) && !Discarded(static_cast<UINT>(msg.wParam))) CoverAndHide();
                SignalSaved(static_cast<UINT>(msg.wParam));
                MaskCover();
                break;
            case kCmdDisplay:
                s_verifiedLayout = {};
                if (s_startupRecovery.replacementExplorer) StopStartupRecovery();
                ShowIcons();
                break;
            case kCmdCover:
                if (Current(static_cast<UINT>(msg.wParam)) && s_hiddenList) ShowCover();
                break;
            case kCmdRestore:
                RestoreDesktop(static_cast<UINT>(msg.wParam));
                break;
            case kCmdMark:
                s_mark.clear();
                // 真实图标被本程序藏着时用户拖不到它们，不要把资源管理器后台重排当成用户拖图标。
                if (Current(static_cast<UINT>(msg.wParam)) && !s_icons.empty() && !s_hiddenList) s_mark = Read();
                break;
            case kCmdUpdate: {
                UINT number = static_cast<UINT>(msg.lParam);
                if (Current(static_cast<UINT>(msg.wParam)) && !s_mark.empty() && !s_hiddenList) {
                    std::vector<POINT> now = Read();
                    // 等的一方已经不等了：自动隐藏可能正在关，读到的也许是资源管理器重新排的位置
                    if (number > s_updateLate && now.size() == s_mark.size()) {
                        int moved = 0;
                        for (size_t i = 0; i < now.size(); ++i) {
                            const POINT& a = s_mark[i];
                            const POINT& b = now[i];
                            if (a.x == LONG_MIN || b.x == LONG_MIN || (a.x == b.x && a.y == b.y)) continue;
                            s_icons[i].pt = b;
                            ++moved;
                        }
                        if (moved) {
                            Log(L"自动隐藏期间用户挪过 %d 个桌面图标，按新位置记", moved);
                            if (s_recoveryWritten && Current(static_cast<UINT>(msg.wParam)))
                                WriteRecovery(RecoveryPath(), s_recoveryKey, s_icons);
                        }
                    }
                }
                s_mark.clear();
                std::lock_guard<std::mutex> guard(s_lock);
                if (number == s_updatePosted) SetEvent(s_updatedEvent);  // 后面还排着一次的话等它
                break;
            }
            case kCmdFinish: {
                UINT session = static_cast<UINT>(msg.wParam);
                bool pressed = false;
                bool listLost = false;
                if (s_deferredRestore != DeferredRestore::None || (s_savedList && !IsWindow(s_savedList))) {
                    if (s_deferredRestore != DeferredRestore::InMemoryRestart &&
                        (s_recoveryWritten || s_deferredRestore != DeferredRestore::None))
                        RecoverLayout(session, s_deferredRestore == DeferredRestore::Checkpoint, false);
                } else if (RestoreWhenSettled(session, pressed, listLost)) {
                    KeepRestoredLayout(session, pressed);
                } else if (listLost && s_recoveryWritten) {
                    RecoverLayout(session, false, false);
                }
                ShowIcons();
                Done(session);
                break;
            }
            case kCmdRecover:
                Recover();
                break;
            case kCmdRecoverLayout:
                StartLayoutRecovery(static_cast<UINT>(msg.wParam), msg.lParam != 0);
                break;
            case kCmdTaskbarReady: {
                const bool allowRestartRecovery = msg.lParam && s_restartRecoveryEnabled;
                const ULONGLONG explorer = allowRestartRecovery ? ExplorerStarted(FindWindowW(L"Shell_TrayWnd", nullptr)) : 0;
                HandleTaskbarReady(static_cast<UINT>(msg.wParam), allowRestartRecovery, explorer, GetTickCount64());
                break;
            }
            case kCmdIdleLayout:
                if (HWND desktop = reinterpret_cast<HWND>(msg.lParam)) ForgetLayoutWhileOnDesktop(ExplorerStarted(desktop));
                else if (s_restartRecoveryEnabled && Current(static_cast<UINT>(msg.wParam)) &&
                         !s_startupRecovery.timer && !GetRestoreAutoHideFlag())
                    SaveCheckpoint(static_cast<UINT>(msg.wParam), true, false);
                break;
            case kCmdStopRestartRecovery:
                s_verifiedLayout = {};
                if (s_startupRecovery.replacementExplorer) StopStartupRecovery();
                break;
            case kCmdSaveCheckpoint:
                if (!GetRestoreAutoHideFlag()) SaveCheckpoint(static_cast<UINT>(msg.wParam), true);
                break;
        }
    }
    StopStartupRecovery();
    s_verifiedLayout = {};
    if (!s_quit) ShowIcons();
    else if (IsWindow(s_hiddenList)) ShowWindowAsync(s_hiddenList, SW_SHOWNA);  // 主线程不等了：直接显示，不淡出
    HideCover();
    if (s_cover) DestroyWindow(s_cover);
    s_cover = nullptr;
    ReleaseShot();
    Clear();
    if (SUCCEEDED(co)) CoUninitialize();
    return 0;
}

bool EnsureThread() {
    if (s_finishing) return false;
    if (s_thread) return true;
    if (s_orphan) {
        if (WaitForSingleObject(s_orphan, 0) != WAIT_OBJECT_0) return false;
        CloseHandle(s_orphan);
        s_orphan = nullptr;
    }
    if (!s_savedEvent) s_savedEvent = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    if (!s_updatedEvent) s_updatedEvent = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!s_savedEvent || !s_updatedEvent || !ready) {
        if (ready) CloseHandle(ready);
        return false;
    }
    s_quit = false;
    s_thread = CreateThread(nullptr, 0, ThreadProc, ready, 0, &s_threadId);
    if (s_thread) WaitForSingleObject(ready, INFINITE);
    CloseHandle(ready);
    return s_thread != nullptr;
}

}  // namespace

void DesktopIcons_BeginSession() {
    std::lock_guard<std::mutex> guard(s_lock);
    ++s_session;
    // 上次关掉以后还没摆完：记下的还是打开之前的样子，接着用；图标可能已经显示回来了，要重新藏起
    UINT cmd = s_snapshot ? kCmdRehide : kCmdSave;
    if (!EnsureThread()) return;
    s_snapshot = true;
    ResetEvent(s_savedEvent);
    if (!PostThreadMessageW(s_threadId, cmd, s_session, 0)) {
        if (cmd == kCmdSave) s_snapshot = false;
        SetEvent(s_savedEvent);
    }
}

void DesktopIcons_WaitSaved(DWORD ms) {
    HANDLE ev = nullptr;
    UINT session = 0;
    {
        std::lock_guard<std::mutex> guard(s_lock);
        ev = s_savedEvent;
        session = s_session;
    }
    if (!ev) return;
    if (WaitForSingleObject(ev, ms) != WAIT_TIMEOUT) return;
    std::lock_guard<std::mutex> guard(s_lock);
    if (session == s_session) s_discardFrom = session;
}

bool DesktopIcons_Mark() {
    std::lock_guard<std::mutex> guard(s_lock);
    return s_thread && s_snapshot && PostThreadMessageW(s_threadId, kCmdMark, s_session, 0);
}

void DesktopIcons_UpdateMoved() {
    std::lock_guard<std::mutex> guard(s_lock);
    if (!s_thread || !s_snapshot || !s_updatedEvent) return;
    UINT number = ++s_updatePosted;
    ResetEvent(s_updatedEvent);
    if (!PostThreadMessageW(s_threadId, kCmdUpdate, s_session, number)) SetEvent(s_updatedEvent);
}

void DesktopIcons_WaitUpdated(DWORD ms) {
    HANDLE ev = nullptr;
    {
        std::lock_guard<std::mutex> guard(s_lock);
        ev = s_updatedEvent;
    }
    if (ev) WaitForSingleObject(ev, ms);
}

void DesktopIcons_AbandonUpdates() {
    std::lock_guard<std::mutex> guard(s_lock);
    s_updateLate = s_updatePosted;
}

void DesktopIcons_RestoreLater() {
    std::lock_guard<std::mutex> guard(s_lock);
    if (s_thread && s_snapshot) PostThreadMessageW(s_threadId, kCmdRestore, s_session, 0);
}

void DesktopIcons_Cover() {
    std::lock_guard<std::mutex> guard(s_lock);
    if (s_thread && s_snapshot) PostThreadMessageW(s_threadId, kCmdCover, s_session, 0);
}

void DesktopIcons_Recover() {
    if (!SavedHidden()) return;
    std::lock_guard<std::mutex> guard(s_lock);
    if (EnsureThread()) PostThreadMessageW(s_threadId, kCmdRecover, 0, 0);
}

void DesktopIcons_RecoverLayoutAtStartup() {
    const bool includeCheckpoint = g_settings.autoHideOnFullscreen;
    if (!includeCheckpoint && GetFileAttributesW(RecoveryPath().c_str()) == INVALID_FILE_ATTRIBUTES) return;
    std::lock_guard<std::mutex> guard(s_lock);
    if (!s_snapshot && EnsureThread()) PostThreadMessageW(s_threadId, kCmdRecoverLayout, s_session, includeCheckpoint);
}

void DesktopIcons_TaskbarReady() {
    std::lock_guard<std::mutex> guard(s_lock);
    if (s_thread)
        PostThreadMessageW(s_threadId, kCmdTaskbarReady, s_session, s_restartRecoveryEnabled && !s_snapshot);
}

void DesktopIcons_ConfigureRestartRecovery(bool enabled) {
    if (s_restartRecoveryEnabled.exchange(enabled) == enabled) return;
    s_lastIdleDesktop = nullptr;
    s_idleChecked = 0;
    s_desktopTouched = false;
    s_desktopForgetSent = false;
    if (enabled) return;
    std::lock_guard<std::mutex> guard(s_lock);
    if (s_thread) PostThreadMessageW(s_threadId, kCmdStopRestartRecovery, 0, 0);
}

void DesktopIcons_ObserveIdle(HWND desktop) {
    // 沿用全屏检查的节奏：在桌面上按住鼠标拖动时立刻作废旧快照，松开停稳 5 秒或离开桌面后再采集新布局；
    // 仅停留在桌面上查看时不清空崩溃前快照，避免桌面在前台时 Explorer 崩溃无法恢复。
    const DWORD now = GetTickCount();
    if (desktop && DesktopPressed()) {
        s_desktopTouched = true;
        s_lastIdleDesktop = desktop;
        s_idleChecked = now;
        if (!s_desktopForgetSent) {
            std::lock_guard<std::mutex> guard(s_lock);
            if (!s_snapshot &&
                (s_thread || s_restartRecoveryEnabled || GetFileAttributesW(RecoveryPath().c_str()) != INVALID_FILE_ATTRIBUTES) &&
                EnsureThread() && PostThreadMessageW(s_threadId, kCmdIdleLayout, s_session, reinterpret_cast<LPARAM>(desktop)))
                s_desktopForgetSent = true;
        }
        return;
    }
    s_desktopForgetSent = false;
    if (!s_restartRecoveryEnabled) return;
    if (desktop) {
        if (desktop != s_lastIdleDesktop) {
            s_lastIdleDesktop = desktop;
            s_idleChecked = now;
            s_desktopTouched = true;  // 进桌面后若用右键菜单改过排列，停稳 5 秒后自动刷新快照
            return;
        }
        const DWORD interval = s_desktopTouched ? kDesktopIdleCaptureMs : kIdleLayoutCheckMs;
        if (s_idleChecked && now - s_idleChecked < interval) return;
        std::lock_guard<std::mutex> guard(s_lock);
        if (s_snapshot || !EnsureThread()) return;
        if (PostThreadMessageW(s_threadId, kCmdIdleLayout, s_session, 0)) {
            s_idleChecked = now;
            s_desktopTouched = false;
        }
        return;
    }
    if (s_idleChecked && !s_lastIdleDesktop && now - s_idleChecked < kIdleLayoutCheckMs) return;
    std::lock_guard<std::mutex> guard(s_lock);
    if (s_snapshot || !EnsureThread()) return;
    if (PostThreadMessageW(s_threadId, kCmdIdleLayout, s_session, 0)) {
        s_lastIdleDesktop = nullptr;
        s_idleChecked = now;
        s_desktopTouched = false;
    }
}

void DesktopIcons_SaveLayoutOnExit() { s_saveLayoutOnExit = true; }

void DesktopIcons_DisplayChanged() {
    std::lock_guard<std::mutex> guard(s_lock);
    if (s_thread) PostThreadMessageW(s_threadId, kCmdDisplay, 0, 0);
}

void DesktopIcons_KeepShown(bool keep) {
    if (s_keepShown.exchange(keep) == keep || !keep) return;
    DesktopIcons_DisplayChanged();
}

void DesktopIcons_EmergencyShow() {
    if (HWND list = s_hiddenNow.exchange(nullptr)) ShowWindowAsync(list, SW_SHOWNA);  // 记号留着，下次启动时再看一眼
}

namespace {
// 一个窗口的样子：句柄、自己有没有 WS_VISIBLE（v / h）、位置大小
std::wstring WindowText(HWND hwnd) {
    RECT r = {};
    GetWindowRect(hwnd, &r);
    wchar_t text[96];
    swprintf(text, ARRAYSIZE(text), L"%p %ls (%ld,%ld)-(%ld,%ld)", static_cast<void*>(hwnd),
             (GetWindowLongW(hwnd, GWL_STYLE) & WS_VISIBLE) ? L"v" : L"h", r.left, r.top, r.right, r.bottom);
    return text;
}

// 放图标的那几层窗口：Progman / WorkerW → SHELLDLL_DefView → SysListView32
std::wstring DesktopChain(HWND top) {
    std::wstring out = GetClassNameStr(top) + L" " + WindowText(top);
    for (HWND child = nullptr; (child = FindWindowExW(top, child, nullptr, nullptr)) != nullptr;) {
        std::wstring cls = GetClassNameStr(child);
        if (cls != L"SHELLDLL_DefView" && cls != L"WorkerW") continue;
        out += L" > " + cls + L" " + WindowText(child);
        if (cls != L"SHELLDLL_DefView") continue;
        if (HWND list = FindWindowExW(child, nullptr, L"SysListView32", nullptr)) {
            DWORD_PTR count = 0;
            SendMessageTimeoutW(list, LVM_GETITEMCOUNT, 0, 0, SMTO_ABORTIFHUNG, 50, &count);
            wchar_t extra[48];
            swprintf(extra, ARRAYSIZE(extra), L"，%llu 个图标", static_cast<unsigned long long>(count));
            out += L" > 图标 " + WindowText(list) + extra;
        }
    }
    return out;
}

std::wstring s_lastDesktop;  // 上次记下的桌面窗口的样子
}  // namespace

// 诊断：桌面那几层窗口（显示 / 隐藏、位置、父窗口）一变就记一行，查图标被谁藏掉
void DesktopIcons_LogWindows() {
    if (!g_debugLog) {
        s_lastDesktop.clear();
        return;
    }
    std::wstring now;
    HWND progman = GetShellWindow();
    if (progman) now += DesktopChain(progman);
    for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, L"WorkerW", nullptr)) != nullptr;)
        if (FindWindowExW(w, nullptr, L"SHELLDLL_DefView", nullptr) || (GetWindowLongW(w, GWL_STYLE) & WS_VISIBLE))
            now += L" | " + DesktopChain(w);
    DWORD hide = 0, size = sizeof(hide);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"HideIcons",
                 RRF_RT_REG_DWORD, nullptr, &hide, &size);
    now += hide ? L" | 设置：不显示桌面图标" : L"";
    if (s_hiddenNow) now += L" | 本程序藏着图标";
    if (now == s_lastDesktop) return;
    s_lastDesktop = now;
    HWND fg = GetForegroundWindow();
    Log(L"诊断：桌面窗口 %ls（前台 %ls %ls）", now.c_str(), GetClassNameStr(fg).c_str(), GetProcessPath(fg).c_str());
}

void DesktopIcons_Finish(DWORD ms) {
    HANDLE thread = nullptr;
    DWORD threadId = 0;
    {
        std::lock_guard<std::mutex> guard(s_lock);
        if (s_finishing) return;
        const bool checkpoint = s_saveLayoutOnExit && !s_snapshot && g_settings.autoHideOnFullscreen;
        s_saveLayoutOnExit = false;
        if (!s_thread && (!checkpoint || !EnsureThread())) return;
        ++s_session;  // 还在排队、在等的摆放请求都作废
        if (s_snapshot) PostThreadMessageW(s_threadId, kCmdFinish, s_session, 0);
        else if (checkpoint) PostThreadMessageW(s_threadId, kCmdSaveCheckpoint, s_session, 0);
        s_snapshot = false;
        thread = std::exchange(s_thread, nullptr);
        threadId = std::exchange(s_threadId, 0);
        s_finishing = true;
    }
    PostThreadMessageW(threadId, WM_QUIT, 0, 0);
    const bool done = WaitForGraphicsThread(thread, ms);
    if (!done) {
        s_quit = true;  // 资源管理器卡住了，不等了；线程读完这次就退出
        DesktopIcons_EmergencyShow();  // 图标还藏着的话先显示出来，不摆位置了
        Log(L"摆桌面图标超时，不等了");
    } else {
        s_quit = false;
        CloseHandle(thread);
    }
    std::lock_guard<std::mutex> guard(s_lock);
    if (!done) s_orphan = thread;
    if (s_savedEvent) SetEvent(s_savedEvent);
    if (s_updatedEvent) SetEvent(s_updatedEvent);
    s_finishing = false;
}

}  // namespace app
