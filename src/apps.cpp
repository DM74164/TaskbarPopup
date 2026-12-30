// 打字筛选时用到的“所有应用”：开始菜单“所有应用”里的程序（shell:AppsFolder，桌面程序和应用商店应用都有）。
// 读一遍要一两百毫秒，所以在后台线程上读，读完通知迷你任务栏；结果缓存 5 分钟。
#include "common.h"

#include <atomic>
#include <cwctype>
#include <mutex>
#include <system_error>
#include <thread>
#include <array>

namespace app {
namespace {

// MinGW 的 uuid 库里不一定有，自己定义
constexpr GUID kFolderIdAppsFolder = {0x1e87508d, 0x89c2, 0x42f0, {0x8a, 0x7e, 0x64, 0x5a, 0x0f, 0x50, 0xca, 0x58}};
constexpr GUID kBhidEnumItems = {0x94f60519, 0x2850, 0x4924, {0xaa, 0x5a, 0xd1, 0x5e, 0x84, 0x86, 0x80, 0x39}};
constexpr DWORD kRefreshMs = 5 * 60 * 1000;

std::mutex s_lock;
std::vector<InstalledApp> s_apps;
DWORD s_loadedAt = 0;  // 0 = 还没读过
std::atomic<bool> s_loading{false};
std::thread s_thread;
unsigned s_generation = 0;
bool s_withLocal = false, s_withEnglish = false;
std::wstring s_lastQuery;
std::vector<size_t> s_candidates;

void AddShortcuts(std::vector<InstalledApp>& apps, bool recent, bool en) {
    auto add = [&](std::wstring name, const std::wstring& target, const std::wstring& alt, bool local) {
        InstalledApp item{name, target, ToLower(name) + L"\n" + ToLower(alt)};
        item.local = local;
        apps.push_back(std::move(item));
    };
    auto link = [&](const wchar_t* zh, const wchar_t* english, const wchar_t* uri) {
        add(en ? english : zh, uri, en ? zh : english, false);
    };
    link(L"显示设置", L"Display settings", L"ms-settings:display");
    link(L"声音设置", L"Sound settings", L"ms-settings:sound");
    link(L"蓝牙设置", L"Bluetooth settings", L"ms-settings:bluetooth");
    link(L"网络设置", L"Network settings", L"ms-settings:network");
    link(L"系统更新", L"Windows Update", L"ms-settings:windowsupdate");
    link(L"个性化", L"Personalization", L"ms-settings:personalization");
    if (!recent) return;
    auto folder = [&](REFKNOWNFOLDERID id) {
        PWSTR raw = nullptr;
        std::wstring path;
        if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &raw)) && raw) path = raw;
        CoTaskMemFree(raw);
        return path;
    };
    auto place = [&](REFKNOWNFOLDERID id, const wchar_t* zh, const wchar_t* english) {
        const auto path = folder(id);
        if (!path.empty()) add(en ? english : zh, path, en ? zh : english, true);
    };
    place(FOLDERID_Desktop, L"桌面", L"Desktop");
    place(FOLDERID_Documents, L"文档", L"Documents");
    place(FOLDERID_Downloads, L"下载", L"Downloads");
    place(FOLDERID_Pictures, L"图片", L"Pictures");
    place(FOLDERID_Music, L"音乐", L"Music");
    place(FOLDERID_Videos, L"视频", L"Videos");
    auto path = folder(FOLDERID_Recent);
    if (path.empty()) return;
    std::vector<std::pair<ULONGLONG, std::wstring>> files;
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW((path + L"\\*.lnk").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        if (data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        const auto time = data.ftLastWriteTime;
        files.emplace_back((static_cast<ULONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime, data.cFileName);
    } while (FindNextFileW(find, &data));
    FindClose(find);
    std::sort(files.rbegin(), files.rend());
    if (files.size() > 80) files.resize(80);
    for (const auto& file : files) {
        auto title = file.second.substr(0, file.second.size() - 4);
        if (!title.empty()) add(title, path + L"\\" + file.second, L"", true);
    }
}

std::wstring TakeName(IShellItem* item, SIGDN form) {
    PWSTR text = nullptr;
    std::wstring result;
    if (SUCCEEDED(item->GetDisplayName(form, &text)) && text) {
        result = text;
        CoTaskMemFree(text);
    }
    return result;
}

std::vector<InstalledApp> Enumerate() {
    std::vector<InstalledApp> apps;
    IShellItem* folder = nullptr;
    if (FAILED(SHGetKnownFolderItem(kFolderIdAppsFolder, KF_FLAG_DEFAULT, nullptr, IID_IShellItem,
                                    reinterpret_cast<void**>(&folder))))
        return apps;
    IEnumShellItems* items = nullptr;
    if (SUCCEEDED(folder->BindToHandler(nullptr, kBhidEnumItems, IID_IEnumShellItems, reinterpret_cast<void**>(&items)))) {
        IShellItem* item = nullptr;
        while (items->Next(1, &item, nullptr) == S_OK) {
            InstalledApp app;
            app.name = TakeName(item, SIGDN_NORMALDISPLAY);
            std::wstring id = TakeName(item, SIGDN_PARENTRELATIVEPARSING);  // AppUserModelID，或者 {已知文件夹}\程序路径
            item->Release();
            std::wstring lower = ToLower(app.name);
            // 卸载程序之类的条目搜出来也没用（“Uninstall X”“卸载 X”，不算“Revo Uninstaller”这种卸载工具）
            size_t un = lower.find(L"uninstall");
            bool uninstall = un != std::wstring::npos && (un + 9 >= lower.size() || !std::iswalpha(lower[un + 9]));
            if (app.name.empty() || id.empty() || uninstall || lower.find(L"卸载") != std::wstring::npos) continue;
            app.launch = L"shell:AppsFolder\\" + id;
            app.search = lower + L"\n" + ToLower(id);
            apps.push_back(std::move(app));
        }
        items->Release();
    }
    folder->Release();
    return apps;
}

}  // namespace

void Apps_Invalidate() {
    std::lock_guard<std::mutex> guard(s_lock);
    ++s_generation;
    s_loadedAt = 0;
    s_lastQuery.clear();
    s_apps.clear();
}

void Apps_Refresh(HWND notify) {
    if (s_loading) return;
    const bool recent = g_settings.extra.recent, english = UiEnglish();
    unsigned generation;
    {
        std::lock_guard<std::mutex> guard(s_lock);
        if (s_loadedAt && recent == s_withLocal && english == s_withEnglish &&
            GetTickCount() - s_loadedAt < (recent ? 60000u : kRefreshMs)) return;
        generation = s_generation;
    }
    if (s_thread.joinable()) s_thread.join();
    s_loading = true;
    try {
        s_thread = std::thread([notify, recent, english, generation] {
            HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            double start = NowMs();
            std::vector<InstalledApp> apps = Enumerate();
            AddShortcuts(apps, recent, english);
            for (auto& a : apps) a.index = IndexText(ToLower(a.name));
            Log(L"读到 %d 个应用，用了 %.0f 毫秒", static_cast<int>(apps.size()), NowMs() - start);
            {
                std::lock_guard<std::mutex> guard(s_lock);
                if (generation == s_generation) {
                    s_apps = std::move(apps);
                    s_withLocal = recent;
                    s_withEnglish = english;
                    s_lastQuery.clear();
                    s_loadedAt = std::max<DWORD>(1, GetTickCount());
                }
            }
            if (SUCCEEDED(co)) CoUninitialize();
            s_loading = false;
            if (notify) PostMessageW(notify, WM_APP_APPS, 0, 0);
        });
    } catch (const std::system_error&) {
        s_loading = false;
        Log(L"无法启动读取应用列表的线程");
    }
}

std::vector<InstalledApp> Apps_Match(const std::wstring& filter, size_t max) {
    struct Hit {
        int score;
        const InstalledApp* app;
    };
    std::vector<InstalledApp> result;
    std::lock_guard<std::mutex> guard(s_lock);
    if (filter.empty() || !max) return result;
    std::vector<Hit> hits;
    // 延长输入时仅检查上次仍有可能匹配的候选。跨度限制会随长度增加，因此不能只留上次命中的条目。
    if (s_lastQuery.empty() || filter.rfind(s_lastQuery, 0) != 0) {
        s_candidates.resize(s_apps.size());
        for (size_t i = 0; i < s_apps.size(); ++i) s_candidates[i] = i;
    }
    s_lastQuery = filter;
    auto possible = [&](const std::wstring& text) {
        size_t at = 0;
        for (wchar_t c : text) if (filter[at] == c && ++at == filter.size()) return true;
        return false;
    };
    size_t kept = 0;
    for (size_t i : s_candidates) {
        if (i >= s_apps.size()) continue;
        InstalledApp& a = s_apps[i];
        if (a.local && !g_settings.extra.recent) continue;
        if (a.index.initials.empty() && a.index.full.empty()) a.index = IndexText(ToLower(a.name));
        int score = IndexedScore(a.search, a.index, filter);
        // 只按原文搜应用 ID，防止一串 GUID 被模糊匹配。
        if (!score && a.search.find(filter, a.name.size() + 1) != std::wstring::npos) score = 350;
        if (score) hits.push_back({score + (a.local ? 0 : UsageBonus(a.launch)), &a});
        if (score || filter.size() <= 3 || possible(a.search) || possible(a.index.initials) || possible(a.index.full))
            s_candidates[kept++] = i;
    }
    s_candidates.resize(kept);
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& x, const Hit& y) {
        return x.score != y.score ? x.score > y.score : x.app->name.size() < y.app->name.size();
    });
    for (size_t i = 0; i < hits.size() && i < max; ++i) {
        result.push_back(*hits[i].app);
        result.back().score = hits[i].score;
    }
    return result;
}

void Apps_Stop() {
    if (!s_thread.joinable()) return;
    // 后台还在读开始菜单（某个应用或外壳扩展卡住时可能一直读不完）：最多等半秒，等不到就不等了，
    // 进程最后用 TerminateProcess 结束
    for (int i = 0; i < 50 && s_loading; ++i) Sleep(10);
    if (s_loading) {
        Log(L"读应用列表的线程没有及时结束");
        s_thread.detach();
    } else {
        s_thread.join();
    }
}

}  // namespace app
