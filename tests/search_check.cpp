#include "checks.h"
#include "../src/apps.cpp"
#include "../src/search.cpp"

#include <filesystem>

void CheckSmartSearch(Checks& checks) {
    using namespace app;
    namespace fs = std::filesystem;
    const auto data = fs::temp_directory_path() / (L"TaskbarPopup-search-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                                                   std::to_wstring(GetTickCount64()));
    if (!fs::create_directory(data) || !SetEnvironmentVariableW(L"APPDATA", data.c_str())) {
        checks.Expect(false, "isolate app usage data");
        return;
    }
    SaveSettings();
    auto install = [](const std::wstring& name) {
        const auto id = L"shell:AppsFolder\\" + name;
        s_apps.push_back({name, id, ToLower(name) + L"\n" + ToLower(id)});
    };
    for (const auto* name : {L"微信", L"网易云音乐", L"记事本", L"Visual Studio Code", L"Google Chrome", L"计算器"})
        install(name);
    auto first = [&](const wchar_t* query, const wchar_t* expected) {
        auto result = Apps_Match(query, 1);
        checks.Expect(result.size() == 1 && result.front().name == expected, "top app for typed query");
        if (result.empty() || result.front().name != expected) std::fprintf(stderr, "query %ls\n", query);
    };
    first(L"wx", L"微信");
    first(L"wyy", L"网易云音乐");
    first(L"wyyyy", L"网易云音乐");
    first(L"bjb", L"记事本");
    first(L"jsb", L"记事本");
    first(L"jsq", L"计算器");
    first(L"vsc", L"Visual Studio Code");
    first(L"chrome", L"Google Chrome");
    first(L"chrm", L"Google Chrome");
    first(L"weixin", L"微信");
    first(L"jisuanqi", L"计算器");
    first(L"wangyiyunyinyue", L"网易云音乐");
    first(L"jishiben", L"记事本");
    checks.Expect(SearchScore(L"微信work", L"weixinwork") > 0 && SearchScore(L"code计算器", L"codejisuanqi") > 0,
                  "Latin and pinyin can be searched together");
    const auto shortScore = SearchScore(L"chrome", L"chrm");
    const auto longScore = SearchScore(L"changelog for 2026 update - chrome", L"chrm");
    checks.Expect(shortScore > longScore && longScore > 0, "a compact fuzzy suffix still matches after a similar prefix");
    checks.Expect(SearchScore(L"c" + std::wstring(16, L'x') + L"hrm", L"chrm") > 0 &&
                      SearchScore(L"c" + std::wstring(17, L'x') + L"hrm", L"chrm") == 0,
                  "fuzzy matching still enforces the original gap limit");
    checks.Expect(SearchScore(L"aa12345678901234567ababac", L"aac") > 0,
                  "repeated query letters can use a later overlapping start");
    checks.Expect(SearchScore(L"report\n微信\nwechat.exe", L"wx") > 0 && SearchScore(L"x\ny", L"xy") == 0 &&
                      SearchScore(L"微信", L"微") > SearchScore(L"我的微信", L"微") &&
                      SearchScore(L"chrome", L"chrome") > SearchScore(L"chrome beta", L"chrome"),
                  "match title, pin and exe separately, with exact and prefix priority");
    s_apps.clear();
    install(L"Editor A");
    install(L"Editor B");
    first(L"edit", L"Editor A");
    RecordAppUse(s_apps[1].launch);
    first(L"edit", L"Editor B");
    for (int i = 0; i < 4; ++i) RecordAppUse(s_apps[1].launch);
    RecordAppUse(s_apps[0].launch);
    first(L"edit", L"Editor B");
    s_usage.clear();
    s_loaded = false;
    first(L"edit", L"Editor B");
    wchar_t value[2048]{};
    GetPrivateProfileStringW(L"State", L"AppUsage", L"", value, ARRAYSIZE(value), SettingsFile().c_str());
    checks.Expect(*value && !std::wcsstr(value, L"Editor"), "the history has no plaintext titles or launch paths");
    g_settings.rankByUsage = false;
    RecordAppUse(L"private app");
    first(L"edit", L"Editor A");
    g_settings.rankByUsage = true;
    checks.Expect(!UsageBonus(L"private app"), "disabled history does not record launches");
    ClearAppUsage();
    s_loaded = false;
    checks.Expect(!UsageBonus(s_apps[1].launch), "clearing history removes the on-disk state");
    g_mainWnd = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    checks.Expect(g_mainWnd != nullptr, "create a message-only timer owner");
    if (g_mainWnd) {
        for (int i = 0; i < 5; ++i) RecordAppUse(s_apps[0].launch);
        checks.Expect(
            s_usageDirty && s_usage.size() == 1 && s_usage.front().count == 5 &&
                !GetPrivateProfileStringW(L"State", L"AppUsage", L"", value, ARRAYSIZE(value), SettingsFile().c_str()),
            "usage is accumulated in memory before a timer, suspend or exit");
        FlushAppUsage();
        checks.Expect(!s_usageDirty && GetPrivateProfileStringW(L"State", L"AppUsage", L"", value, ARRAYSIZE(value),
                                                                SettingsFile().c_str()),
                      "the pending batch is flushed");
        DestroyWindow(g_mainWnd);
        g_mainWnd = nullptr;
    }
    Apps_Invalidate();
    for (int i = 0; i < 1000; ++i) {
        install(L"编辑工具 Editor " + std::to_wstring(i));
        s_apps.back().index = IndexText(ToLower(s_apps.back().name));
    }
    g_settings.rankByUsage = false;
    const auto start = NowMs();
    int calls = 0;
    for (int i = 0; i < 20; ++i) {
        for (const auto* q :
             {L"e", L"ed", L"edi", L"edit", L"edito", L"editor", L"editor 9", L"editor 99", L"editor 999"}) {
            checks.Expect(!Apps_Match(q, 8).empty(), "incremental search retains candidates");
            ++calls;
        }
    }
    std::printf("1000 indexed apps, %d searches, mean %.3f ms per query\n", calls, (NowMs() - start) / calls);
    first(L"editor 1", L"编辑工具 Editor 1");
    Apps_Invalidate();
    checks.Expect(Apps_Match(L"editor", 1).empty(), "invalidated app lists cannot reuse stale search hits");
    fs::remove(SettingsFile());
    fs::remove(SettingsDir());
    fs::remove(data);
}

void CheckEnhancements(Checks& checks) {
    using namespace app;
    namespace fs = std::filesystem;
    const auto data = fs::temp_directory_path() / (L"TaskbarPopup-options-" + std::to_wstring(GetCurrentProcessId()) +
                                                   L"-" + std::to_wstring(GetTickCount64()));
    if (!fs::create_directory(data) || !SetEnvironmentVariableW(L"APPDATA", data.c_str())) {
        checks.Expect(false, "isolate enhancements tests");
        return;
    }
    checks.Expect(Calculate(L"= 2*(1+3.5)") == L"9" && Calculate(L"1+2*3") == L"7" && Calculate(L"1-2-3") == L"-4" &&
                      Calculate(L"3 / -2") == L"-1.5",
                  "arithmetic precedence and unary signs");
    for (const auto* bad : {L"1/0", L"1+(", L"42", L"1;cmd", L"=2 3", L"=()", L"1..2+4", L"5+1)"})
        checks.Expect(Calculate(bad).empty(), "invalid input cannot become a calculator result");
    auto& x = g_settings.extra;
    x.snapEdges = x.recent = x.remember = x.dynamicAccent = x.magnify = true;
    x.spring = 31;
    x.fade = 75;
    x.speed = 145;
    x.split = 65;
    x.foldDays = 21;
    x.rules.push_back({L"C:\\Data|A<B", L"QQ|工作%20", L"工作|group", true, true});
    x.aliases = L" NP = Notepad\r\nwx1=微信\r\nabc=x|y%";
    SaveSettings();
    g_settings = Settings{};
    LoadSettings();
    checks.Expect(x.snapEdges && x.recent && x.remember && x.dynamicAccent && x.magnify && x.speed == 145 && x.fade == 75 &&
                      x.spring == 31 && x.split == 65 && x.foldDays == 21,
                  "enhancements survive restart");
    checks.Expect(x.rules.size() == 1 && x.rules[0].key == L"C:\\Data|A<B" && x.rules[0].label == L"QQ|工作%20" &&
                      x.rules[0].group == L"工作|group" && x.rules[0].keep && x.rules[0].notify,
                  "tray rule escaping");
    checks.Expect(ExpandAlias(L"np") == L"notepad" && ExpandAlias(L"wx1") == L"微信" && ExpandAlias(L"abc") == L"x|y%" &&
                      ExpandAlias(L"np2") == L"np2",
                  "exact aliases, no command execution");
    x.aliases = L"=calc";
    checks.Expect(ExpandAlias(L"").empty(), "an invalid alias must never turn clearing the filter into a search");
    const RECT r{-1921, -120, 0, 969};
    for (auto start : {6, 9, 13}) {
        int n = start == 6 ? 3 : start == 9 ? 4 : 2;
        auto x0 = r.left;
        for (int i = 0; i < n; ++i) {
            auto cell = ZoneRect(r, start + i);
            checks.Expect(cell.left == x0 && cell.top == r.top && cell.bottom == r.bottom && cell.right > x0,
                          "zones are adjacent on a negative-origin odd-width monitor");
            x0 = cell.right;
        }
        checks.Expect(x0 == r.right, "all columns cover the monitor");
    }
    checks.Expect(ZoneRect(r, 13).right == r.left + (r.right - r.left) * 65 / 100, "custom percentage applied");
    checks.Expect(CaptureInterval(0) < CaptureInterval(7) && CaptureInterval(7) < CaptureInterval(31),
                  "less work after a static background");
    WritePrivateProfileStringW(L"General", L"Enhancements", L"1 0 400 1 -6 900 -1||", SettingsFile().c_str());
    LoadSettings();
    checks.Expect(x.speed == 50 && x.spring == 0 && x.fade == 100 && x.split == 80 && x.foldDays == 0,
                  "clamp imported preferences");
    fs::remove(SettingsFile());
    fs::remove(SettingsDir());
    fs::remove(data);
}
