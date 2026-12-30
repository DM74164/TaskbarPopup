#include "common.h"

#include <array>
#include <cmath>
#include <iomanip>
#include <cstring>
#include <sstream>
#include <cwchar>
#include <cwctype>
#include <cstdlib>
#include <string_view>

namespace app {
namespace {

// GB 2312 一级汉字按拼音排列。只转换遇到的汉字，缓存结果，避免每次按键调用 NLS。
wchar_t Initial(wchar_t ch) {
    if (ch < 0x4e00 || ch > 0x9fff) return 0;
    static thread_local std::array<char, 0x5200> cache{};
    char& cached = cache[ch - 0x4e00];
    if (!cached) {
        cached = '-';
        char bytes[2]{};
        if (WideCharToMultiByte(936, WC_NO_BEST_FIT_CHARS, &ch, 1, bytes, 2, nullptr, nullptr) == 2) {
            const auto lead = static_cast<unsigned char>(bytes[0]);
            const auto tail = static_cast<unsigned char>(bytes[1]);
            const int code = lead * 256 + tail;
            constexpr int first[] = {0xb0a1, 0xb0c5, 0xb2c1, 0xb4ee, 0xb6ea, 0xb7a2, 0xb8c1, 0xb9fe,
                                     0xbbf7, 0xbfa6, 0xc0ac, 0xc2e8, 0xc4c3, 0xc5b6, 0xc5be, 0xc6da,
                                     0xc8bb, 0xc8f6, 0xcbfa, 0xcdda, 0xcef4, 0xd1b9, 0xd4d1};
            constexpr char letters[] = "abcdefghjklmnopqrstwxyz";
            if (tail >= 0xa1 && tail <= 0xfe && code >= first[0] && code <= 0xd7f9)
                cached = letters[std::upper_bound(std::begin(first), std::end(first), code) - first - 1];
        }
    }
    return cached == '-' ? 0 : cached;
}

bool Latin(wchar_t c) { return (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9'); }

// Windows 自带的 ICU 按词转写。每个线程独占一个转换器，旧系统保留首字母和常用程序拼音。
struct Romanizer {
    using Open = void*(__cdecl*)(const wchar_t*, int, int, const wchar_t*, int, void*, int*);
    using Convert = void(__cdecl*)(const void*, wchar_t*, int*, int, int, int*, int*);
    using Close = void(__cdecl*)(void*);
    void* handle = nullptr;
    Convert convert = nullptr;
    Close close = nullptr;
    template <class F>
    static F Symbol(HMODULE lib, const char* name) {
        FARPROC p = GetProcAddress(lib, name);
        F fn{};
        static_assert(sizeof(fn) == sizeof(p));
        std::memcpy(&fn, &p, sizeof(p));
        return fn;
    }
    Romanizer() {
        static HMODULE lib = LoadLibraryExW(L"icu.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!lib) return;
        auto open = Symbol<Open>(lib, "utrans_openU");
        convert = Symbol<Convert>(lib, "utrans_transUChars");
        close = Symbol<Close>(lib, "utrans_close");
        if (open && convert && close) {
            int ec = 0;
            handle = open(L"Han-Latin; NFD; [:Nonspacing Mark:] Remove; NFC; Lower", -1, 0, nullptr, 0, nullptr, &ec);
        }
    }
    ~Romanizer() {
        if (handle) close(handle);
    }
    std::wstring Run(std::wstring_view field) const {
        if (!handle || field.size() > 4096) return {};
        std::wstring value(field);
        int n = static_cast<int>(value.size()), limit = n, ec = 0;
        value.resize(value.size() * 10 + 16);
        convert(handle, value.data(), &n, static_cast<int>(value.size()), 0, &limit, &ec);
        if (ec > 0 || n < 0 || static_cast<size_t>(n) > value.size()) return {};
        value.resize(n);
        value.erase(std::remove_if(value.begin(), value.end(), [](wchar_t c) { return !Latin(c); }), value.end());
        if (field.find(L"音乐") != field.npos)
            for (size_t at = 0; (at = value.find(L"yinle", at)) != value.npos; at += 6) value.replace(at, 5, L"yinyue");
        return value;
    }
};

SearchIndex BuildIndex(std::wstring_view field) {
    SearchIndex index;
    auto& initials = index.initials;
    bool han = false;
    initials.reserve(std::min<size_t>(field.size(), 80));
    for (size_t i = 0; i < field.size(); ++i) {
        const wchar_t c = field[i];
        han = han || (c >= 0x4e00 && c <= 0x9fff);
        if (Latin(c)) {
            if (!i || !Latin(field[i - 1])) initials += c;
        } else if (wchar_t letter = Initial(c)) {
            if (i && field[i - 1] == L'音' && c == L'乐') letter = L'y';
            if (i && field[i - 1] == L'银' && c == L'行') letter = L'h';
            if (c == L'重' && i + 1 < field.size() && field[i + 1] == L'庆') letter = L'c';
            initials += letter;
        }
    }
    if (han) {
        static thread_local Romanizer roman;
        index.full = roman.Run(field);
        if (index.full.empty()) {
            constexpr std::wstring_view chars = L"微信计算器记事本网易云音乐浏览谷歌腾讯会议文件夹系统设置画图";
            const wchar_t* syllables[] = {L"wei",  L"xin",  L"ji",  L"suan", L"qi",  L"ji",  L"shi",  L"ben",
                                          L"wang", L"yi",   L"yun", L"yin",  L"yue", L"liu", L"lan",  L"gu",
                                          L"ge",   L"teng", L"xun", L"hui",  L"yi",  L"wen", L"jian", L"jia",
                                          L"xi",   L"tong", L"she", L"zhi",  L"hua", L"tu"};
            static_assert(chars.size() == ARRAYSIZE(syllables));
            for (wchar_t c : field) {
                auto pos = chars.find(c);
                if (pos != chars.npos)
                    index.full += syllables[pos];
                else if (Latin(c))
                    index.full += c;
            }
        }
    }
    return index;
}

int MatchField(std::wstring_view field, std::wstring_view q, const SearchIndex* ready = nullptr) {
    if (field.empty() || q.empty()) return 0;
    const auto pos = field.find(q);
    if (pos == 0) return field.size() == q.size() ? 1000 : 930;
    if ((q == L"bjb" || q == L"jsb") && (field == L"记事本" || field == L"notepad" || field == L"notepad.exe")) return 910;
    if (q == L"wx" && (field == L"wechat" || field == L"wechat.exe" || field == L"weixin" || field == L"weixin.exe"))
        return 910;
    if (q == L"wyy" && (field == L"netease cloud music" || field == L"cloudmusic.exe")) return 910;
    if (pos != field.npos && !Latin(field[pos - 1])) return 850;
    int best = pos == field.npos ? 0 : 730;
    if (!std::all_of(q.begin(), q.end(), Latin)) return best;
    SearchIndex temp;
    if (!ready) {
        temp = BuildIndex(field);
        ready = &temp;
    }
    const auto& initials = ready->initials;
    const auto full = ready->full.find(q);
    if (full == 0) return ready->full.size() == q.size() ? 960 : 920;
    if (full != ready->full.npos) best = std::max(best, 820);
    const auto at = initials.find(q);
    if (at == 0) return initials.size() == q.size() ? 910 : 870;
    if (at != initials.npos) best = std::max(best, 770);
    if (best || q.size() < 2) return best;

    // 从每个起点找最早的结束位置。跨度太大时，跳过即使在这里结束也一定超长的起点。
    for (auto text : {field, std::wstring_view(initials)}) {
        size_t start = text.find(q.front());
        while (start != text.npos && text.size() - start >= q.size()) {
            size_t end = start;
            for (size_t j = 1; j < q.size(); ++j) {
                end = text.find(q[j], end + 1);
                if (end == text.npos) break;
            }
            if (end == text.npos) break;  // 剩下的文字无法组成查询，换起点也不会有结果
            const size_t gaps = end + 1 - start - q.size();
            if (gaps > 4 * q.size()) {
                start = text.find(q.front(), end + 1 - 5 * q.size());
                continue;
            }
            best = std::max(best, 600 - (start ? 40 : 0) - static_cast<int>(std::min<size_t>(20, gaps)) * 6);
            break;
        }
    }
    return best;
}

// 仅主线程访问。按最近使用顺序保存最多 64 个应用标识的摘要和次数，不存标题、搜索词或明文路径。
struct Usage {
    unsigned long long id;
    unsigned count;
};
constexpr size_t kLimit = 64;
std::vector<Usage> s_usage;
bool s_loaded = false;
bool s_usageDirty = false;

unsigned long long ApplicationId(const std::wstring& app) {
    unsigned long long hash = 14695981039346656037ULL;
    for (wchar_t ch : ToLower(app)) hash = (hash ^ ch) * 1099511628211ULL;
    return hash;
}

void LoadUsage() {
    if (s_loaded) return;
    s_loaded = true;
    SettingsFileGuard guard;
    wchar_t data[2048]{};
    GetPrivateProfileStringW(L"State", L"AppUsage", L"", data, ARRAYSIZE(data), SettingsFile().c_str());
    for (wchar_t* p = data; *p && s_usage.size() < kLimit;) {
        wchar_t* end = nullptr;
        const auto id = std::wcstoull(p, &end, 16);
        if (end == p || *end != L',') break;
        p = end + 1;
        const auto count = std::wcstoul(p, &end, 10);
        if (end == p || !count || (*end && *end != L';')) break;
        s_usage.push_back({id, static_cast<unsigned>(std::min(9999UL, count))});
        p = *end ? end + 1 : end;
    }
}

void SaveUsage() {
    std::wstring data;
    for (const auto& record : s_usage) {
        wchar_t entry[32]{};
        std::swprintf(entry, ARRAYSIZE(entry), L"%llx,%u;", record.id, record.count);
        data += entry;
    }
    SettingsFileGuard guard;
    EnsureUnicodeIni();
    s_usageDirty =
        !WritePrivateProfileStringW(L"State", L"AppUsage", data.empty() ? nullptr : data.c_str(), SettingsFile().c_str());
}
}  // namespace

SearchIndex IndexText(const std::wstring& field) { return BuildIndex(field); }
int IndexedScore(const std::wstring& text, const SearchIndex& index, const std::wstring& q) {
    return MatchField(std::wstring_view(text).substr(0, text.find(L'\n')), q, &index);
}

std::wstring ExpandAlias(const std::wstring& q) {
    if (q.empty() || g_settings.extra.aliases.empty()) return q;
    auto trim = [](std::wstring text) {
        text.erase(0, text.find_first_not_of(L" \t\r"));
        if (!text.empty()) text.erase(text.find_last_not_of(L" \t\r") + 1);
        return ToLower(text);
    };
    std::wistringstream in(g_settings.extra.aliases);
    for (std::wstring line; std::getline(in, line);) {
        auto sep = line.find(L'=');
        if (sep != line.npos && trim(line.substr(0, sep)) == q) {
            auto target = trim(line.substr(sep + 1));
            if (!target.empty()) return target;
        }
    }
    return q;
}

int SearchScore(const std::wstring& fields, const std::wstring& query, std::vector<SearchIndex>* cache) {
    if (query.empty()) return 0;
    int best = 0;
    std::wstring_view text(fields);
    size_t index = 0;
    if (cache && !std::all_of(query.begin(), query.end(), Latin)) cache = nullptr;
    while (!text.empty()) {
        const auto line = text.find(L'\n');
        const auto field = text.substr(0, line);
        if (cache && index >= cache->size()) cache->push_back(BuildIndex(field));
        best = std::max(best, MatchField(field, query, cache ? &(*cache)[index] : nullptr));
        ++index;
        if (line == text.npos || best == 1000) break;
        text.remove_prefix(line + 1);
    }
    return best;
}

// 仅解析四则运算；不把输入交给脚本、命令行或外壳。
std::wstring Calculate(const std::wstring& query) {
    if (query.empty() || query.size() > 160 || query.find_first_not_of(L"0123456789+-*/(). =") != query.npos) return {};
    struct Parser {
        const std::wstring& q;
        size_t i = 0;
        bool ok = true, operation = false;
        wchar_t Peek() {
            while (i < q.size() && q[i] == L' ') ++i;
            return i < q.size() ? q[i] : 0;
        }
        double Expr(int prec = 0) {
            bool neg = Peek() == L'-';
            if (neg || Peek() == L'+') ++i;
            double n = 0;
            if (Peek() == L'(') {
                ++i;
                n = Expr();
                if (Peek() != L')')
                    ok = false;
                else
                    ++i;
            } else {
                bool digit = false, decimal = false;
                double scale = 1;
                while (i < q.size()) {
                    const wchar_t c = q[i];
                    if (c == L'.' && !decimal)
                        decimal = true;
                    else if (c >= L'0' && c <= L'9') {
                        digit = true;
                        if (!decimal)
                            n = n * 10 + (c - L'0');
                        else
                            n += (c - L'0') * (scale *= 0.1);
                    } else
                        break;
                    ++i;
                }
                if (!digit) ok = false;
            }
            if (neg) n = -n;
            while (ok) {
                const auto op = Peek();
                int p = op == L'*' || op == L'/' ? 2 : op == L'+' || op == L'-' ? 1 : 0;
                if (p <= prec) break;
                operation = true;
                ++i;
                double rhs = Expr(p);
                if (!ok || (op == L'/' && rhs == 0)) {
                    ok = false;
                    break;
                }
                n = op == L'+' ? n + rhs : op == L'-' ? n - rhs : op == L'*' ? n * rhs : n / rhs;
            }
            return n;
        }
    } parser{query};
    if (parser.Peek() == L'=') {
        ++parser.i;
        parser.operation = true;
    }
    double result = parser.Expr();
    if (!parser.ok || parser.Peek() || !parser.operation || !std::isfinite(result)) return {};
    std::wostringstream text;
    text << std::setprecision(12) << result;
    return text.str();
}

int UsageBonus(const std::wstring& application) {
    if (!g_settings.rankByUsage || application.empty()) return 0;
    LoadUsage();
    const auto id = ApplicationId(application);
    for (size_t i = 0; i < s_usage.size(); ++i) {
        if (s_usage[i].id != id) continue;
        return std::max(0, 24 - 2 * static_cast<int>(i)) + static_cast<int>(std::min(10u, s_usage[i].count)) * 3;
    }
    return 0;
}

void RecordAppUse(const std::wstring& application) {
    if (!g_settings.rankByUsage || application.empty()) return;
    LoadUsage();
    const auto id = ApplicationId(application);
    auto found = std::find_if(s_usage.begin(), s_usage.end(), [id](const Usage& u) { return u.id == id; });
    Usage entry{id, 1};
    if (found != s_usage.end()) {
        entry.count = std::min(9999u, found->count + 1);
        s_usage.erase(found);
    }
    s_usage.insert(s_usage.begin(), entry);
    if (s_usage.size() > kLimit) s_usage.resize(kLimit);
    s_usageDirty = true;
    if (!g_mainWnd || !SetTimer(g_mainWnd, kTimerSaveUsage, 3000, nullptr)) FlushAppUsage();
}

void FlushAppUsage() {
    if (g_mainWnd) KillTimer(g_mainWnd, kTimerSaveUsage);
    if (s_usageDirty) SaveUsage();
}

void ClearAppUsage() {
    if (g_mainWnd) KillTimer(g_mainWnd, kTimerSaveUsage);
    s_usage.clear();
    s_loaded = true;
    SaveUsage();
}
}  // namespace app
