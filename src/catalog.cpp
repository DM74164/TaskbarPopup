// 外壳与窗口图标在一个 STA 中读取。主线程只复制已解码的结果，过期的请求不能覆盖新一代缓存。
#include "common.h"

#include <condition_variable>
#include <cmath>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <tuple>
#include <utility>

namespace app {
std::atomic<unsigned> g_catalogLoads{0};
namespace {
struct Key {
    HWND window;
    DWORD pid;
    int px;
    std::wstring path;
    bool operator<(const Key& b) const { return std::tie(window, pid, px, path) < std::tie(b.window, b.pid, b.px, b.path); }
};
struct Result {
    WindowEntry entry;
    ULONGLONG expires;
};
struct Loader {
    std::mutex lock;
    std::condition_variable changed;
    std::map<Key, Result> cache;
    std::deque<Key> pending;
    std::set<Key> requested;
    HWND notify = nullptr;
    HANDLE thread = nullptr;
    unsigned generation = 0;
    bool stopping = false, posted = false;
    std::vector<HWND> windows;
    ULONGLONG scannedAt = 0;
    unsigned revision = 0;
    bool scan = false;
};
Loader s;

std::vector<HWND> ScanWindows() {
    std::vector<HWND> handles;
    EnumWindows(
        [](HWND h, LPARAM data) -> BOOL {
            if (IsTaskbarWindow(h)) reinterpret_cast<std::vector<HWND>*>(data)->push_back(h);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&handles));
    return handles;
}

bool Valid(const Key& key) {
    DWORD pid = 0;
    return !key.window || (GetWindowThreadProcessId(key.window, &pid) && pid == key.pid && pid);
}

bool Query(Key key, WindowEntry& output, std::optional<unsigned> scanRevision = {});

DWORD WINAPI Worker(void*) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::unique_lock<std::mutex> lock(s.lock);
    unsigned current = s.generation;
    while (!s.stopping) {
        s.changed.wait(lock, [] { return s.stopping || s.scan || !s.pending.empty(); });
        if (s.stopping) break;
        if (s.scan) {
            s.scan = false;
            const auto revision = s.revision;
            lock.unlock();
            auto windows = ScanWindows();
            lock.lock();
            if (s.stopping || revision != s.revision) continue;
            s.windows = windows;
            s.scannedAt = GetTickCount64();
            for (auto it = s.cache.begin(); it != s.cache.end();) {
                const auto h = it->first.window;
                if (h && std::find(windows.begin(), windows.end(), h) == windows.end())
                    it = s.cache.erase(it);
                else
                    ++it;
            }
            lock.unlock();
            for (HWND h : windows) {
                DWORD pid = 0;
                if (!GetWindowThreadProcessId(h, &pid) || !pid) continue;
                const auto monitor = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
                WindowEntry item;
                Query({h, pid, static_cast<int>(std::lround(32 * MonitorScale(monitor))), {}}, item, revision);
            }
            lock.lock();
            continue;
        }
        const Key job = std::move(s.pending.front());
        s.pending.pop_front();
        const auto gen = s.generation;
        lock.unlock();
        if (gen != current) {
            current = gen;
            Windows_ClearCache();
            Pinned_ClearThreadIcons();
        }
        WindowEntry found;
        if (Valid(job)) {
            if (job.window) {
                found.title = GetWindowTitle(job.window);
                if (!found.title.empty()) found.titleIndex = IndexText(ToLower(found.title));
                found.exePath = ToLower(GetProcessPath(AppWindowTarget(job.window)));
                found.aumid = GetWindowAumid(job.window);
                if (!found.aumid.empty() && GetClassNameStr(job.window) == L"ApplicationFrameWindow")
                    found.icon = ShellItemIcon(L"shell:AppsFolder\\" + found.aumid, job.px);
                if (!found.icon) found.icon = ReadWindowIcon(job.window, found.exePath);
            } else
                found.icon = ShellItemIcon(job.path, job.px);
        }
        ++g_catalogLoads;
        bool valid = Valid(job);
        lock.lock();
        if (s.stopping || gen != s.generation) continue;
        s.requested.erase(job);
        if (!valid) continue;
        if (s.cache.size() >= 384 && !s.cache.count(job)) {
            auto oldest = std::min_element(s.cache.begin(), s.cache.end(), [](const auto& a, const auto& b) {
                return a.second.expires < b.second.expires;
            });
            s.cache.erase(oldest);
        }
        const DWORD ttl = !found.icon ? 3000 : job.window ? 10000 : 300000;
        s.cache[job] = {std::move(found), GetTickCount64() + ttl};
        if (!s.posted && s.notify) s.posted = PostMessageW(s.notify, WM_APP_IMAGES, 0, 0) != FALSE;
    }
    lock.unlock();
    if (SUCCEEDED(co)) CoUninitialize();
    return 0;
}

bool StartLocked() {
    if (!g_mainWnd || s.stopping) return false;
    if (!s.thread) {
        s.notify = g_mainWnd;
        s.thread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
    }
    return s.thread != nullptr;
}

bool Query(Key key, WindowEntry& output, std::optional<unsigned> scanRevision) {
    if (!g_mainWnd || (!key.window && key.path.empty())) return false;
    std::lock_guard<std::mutex> lock(s.lock);
    if (s.stopping || (scanRevision && *scanRevision != s.revision)) return false;
    auto at = s.cache.find(key);
    const bool exact = at != s.cache.end();
    if (!exact && key.window) {
        // 跨屏或自定义图标尺寸时先复用已有位图，后台再补目标尺寸。
        at = s.cache.lower_bound({key.window, key.pid, 0, {}});
        if (at != s.cache.end() && (at->first.window != key.window || at->first.pid != key.pid)) at = s.cache.end();
    }
    const bool cached = at != s.cache.end();
    if (cached) {
        if (output.title == at->second.entry.title) output.titleIndex = at->second.entry.titleIndex;
        output.exePath = at->second.entry.exePath;
        output.aumid = at->second.entry.aumid;
        output.icon = at->second.entry.icon;
        if (exact && GetTickCount64() < at->second.expires) return true;
    }
    if (s.requested.size() >= 256 || !s.requested.insert(key).second) return cached;
    if (!StartLocked()) {
        s.requested.erase(key);
        return cached;
    }
    if (key.window)
        s.pending.push_back(std::move(key));
    else
        s.pending.push_front(std::move(key));
    s.changed.notify_one();
    return cached;
}
}  // namespace

bool Catalog_Metadata(HWND window, DWORD pid, int px, WindowEntry& entry) {
    if (!window || !pid) return false;
    return Query({window, pid, px, {}}, entry);
}

std::shared_ptr<Gdiplus::Bitmap> Catalog_Icon(const std::wstring& path, int px) {
    WindowEntry result;
    Query({nullptr, 0, px, path}, result);
    return result.icon;
}

// 刷新画面只消费现有结果，不能因图标被逐出缓存而再排入一轮请求。
std::shared_ptr<Gdiplus::Bitmap> Catalog_Lookup(HWND window, const std::wstring& path, int px) {
    DWORD pid = 0;
    if (window && !GetWindowThreadProcessId(window, &pid)) return {};
    std::lock_guard<std::mutex> guard(s.lock);
    auto it = s.cache.find({window, pid, px, window ? std::wstring{} : path});
    if (window && it == s.cache.end()) {
        // 同批呼出的另一条栏可能使用不同的图标尺寸。
        it = s.cache.lower_bound({window, pid, 0, {}});
        if (it != s.cache.end() && (it->first.window != window || it->first.pid != pid)) return {};
    }
    return it == s.cache.end() ? nullptr : it->second.entry.icon;
}

void Catalog_Prime() {
    std::lock_guard<std::mutex> guard(s.lock);
    if (!StartLocked()) return;
    s.scan = true;
    s.changed.notify_one();
}

void Catalog_WindowsChanged() {
    std::lock_guard<std::mutex> guard(s.lock);
    ++s.revision;
    s.scannedAt = 0;
    if (g_mainWnd && !s.stopping) SetTimer(g_mainWnd, kTimerWindowList, 180, nullptr);
}

std::vector<HWND> Catalog_Windows(HWND foreground) {
    std::vector<HWND> windows;
    unsigned revision;
    bool recent;
    {
        std::lock_guard<std::mutex> guard(s.lock);
        revision = s.revision;
        recent = s.scannedAt && GetTickCount64() - s.scannedAt < 2000;
        if (recent) windows = s.windows;
    }
    if (recent && (!foreground || std::find(windows.begin(), windows.end(), foreground) != windows.end() ||
                   !IsTaskbarWindow(foreground))) {
        windows.erase(std::remove_if(windows.begin(), windows.end(), [](HWND h) { return !IsTaskbarWindow(h); }),
                      windows.end());
        return windows;
    }
    // 冷启动、虚拟桌面切换及外壳事件尚未送达时，前台窗口不能被旧快照漏掉。
    windows = ScanWindows();
    std::lock_guard<std::mutex> guard(s.lock);
    if (revision == s.revision && !s.stopping) {
        s.windows = windows;
        s.scannedAt = GetTickCount64();
    }
    return windows;
}

void Catalog_Commit() {
    std::lock_guard<std::mutex> guard(s.lock);
    s.posted = false;
}

void Catalog_Reset() {
    std::lock_guard<std::mutex> guard(s.lock);
    ++s.generation;
    ++s.revision;
    s.windows.clear();
    s.scannedAt = 0;
    s.scan = false;
    s.pending.clear();
    s.cache.clear();
    s.requested.clear();
    s.posted = false;
}

void Catalog_Stop() {
    HANDLE thread;
    {
        std::lock_guard<std::mutex> guard(s.lock);
        s.stopping = true;
        s.notify = nullptr;
        thread = std::exchange(s.thread, nullptr);
        s.changed.notify_one();
    }
    if (thread) {
        WaitForGraphicsThread(thread, 1500);
        CloseHandle(thread);
    }
    Catalog_Reset();
}
}  // namespace app
