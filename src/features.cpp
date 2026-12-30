#include "common.h"

#include <cwchar>
#include <cwctype>
#include <set>
#include <sstream>

namespace app {
namespace {
std::wstring Encode(const std::wstring& s) {
    std::wstring out;
    for (wchar_t c : s) {
        if (c == L'%' || c == L'|' || c < 32 || c == L'=' || c == L'"') {
            wchar_t code[8]{};
            std::swprintf(code, ARRAYSIZE(code), L"%%%02X", static_cast<unsigned>(c));
            out += code;
        } else
            out += c;
    }
    return out;
}

std::wstring Decode(const std::wstring& s) {
    std::wstring out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'%' && i + 2 < s.size() && iswxdigit(s[i + 1]) && iswxdigit(s[i + 2])) {
            const auto value = std::wcstol(s.substr(i + 1, 2).c_str(), nullptr, 16);
            if (value) out += static_cast<wchar_t>(value);
            i += 2;
        } else
            out += s[i];
    }
    return out;
}

std::wstring ReadText(HWND dlg, int id) {
    std::wstring text(GetWindowTextLengthW(GetDlgItem(dlg, id)) + 1, L'\0');
    text.resize(GetDlgItemTextW(dlg, id, text.data(), static_cast<int>(text.size())));
    return text;
}

void English(HWND dlg, const wchar_t* title, std::initializer_list<std::pair<int, const wchar_t*>> labels) {
    if (!UiEnglish()) return;
    SetWindowTextW(dlg, title);
    SetDlgItemTextW(dlg, IDOK, L"Save");
    SetDlgItemTextW(dlg, IDCANCEL, L"Cancel");
    for (const auto& it : labels) SetDlgItemTextW(dlg, it.first, it.second);
}

bool ValidAliases(const std::wstring& aliases) {
    if (aliases.size() > 2048) return false;
    std::wistringstream lines(aliases);
    for (std::wstring line; std::getline(lines, line);) {
        const auto eq = line.find(L'=');
        if (line.find_first_not_of(L" \r\t") == line.npos) continue;
        if (eq == line.npos || line.substr(0, eq).find_first_not_of(L" \r\t") == line.npos ||
            line.find_first_not_of(L" \t\r", eq + 1) == line.npos) return false;
    }
    return true;
}

INT_PTR CALLBACK OptionsProc(HWND dlg, UINT msg, WPARAM wp, LPARAM) {
    auto& x = g_settings.extra;
    if (msg == WM_INITDIALOG) {
        English(dlg, L"Enhancements",
                {{100, L"Windows"},
                 {101, L"Snap preview at screen edges"},
                 {102, L"Remember app positions and screens"},
                 {103, L"Custom split, left side (20–80%)"},
                 {110, L"Search"},
                 {111, L"Include recent files and common folders"},
                 {112, L"One alias per line, e.g. np=Notepad"},
                 {120, L"Icons and animation"},
                 {121, L"Magnify icons near the pointer"},
                 {122, L"Accent from the active app icon"},
                 {123, L"Alert badges"},
                 {124, L"Reduce effects on battery power"},
                 {125, L"Speed (50–200%)"},
                 {126, L"Bounce (0–150%)"},
                 {127, L"Fade (0–100%)"},
                 {140, L"Tray"},
                 {141, L"Fold unused icons after 1–365 days (0 disables)"},
                 {143, L"Pinned icons stay visible. Manage groups, alerts and exceptions in Tray manager."}});
        CheckDlgButton(dlg, 101, x.snapEdges);
        CheckDlgButton(dlg, 102, x.remember);
        CheckDlgButton(dlg, 111, x.recent);
        CheckDlgButton(dlg, 121, x.magnify);
        CheckDlgButton(dlg, 122, x.dynamicAccent);
        CheckDlgButton(dlg, 123, x.badges);
        CheckDlgButton(dlg, 124, x.batterySaver);
        SendDlgItemMessageW(dlg, 113, EM_SETLIMITTEXT, 2048, 0);
        SetDlgItemTextW(dlg, 113, x.aliases.c_str());
        SetDlgItemInt(dlg, 104, x.split, FALSE);
        SetDlgItemInt(dlg, 128, x.speed, FALSE);
        SetDlgItemInt(dlg, 129, x.spring, FALSE);
        SetDlgItemInt(dlg, 130, x.fade, FALSE);
        SetDlgItemInt(dlg, 142, x.foldDays, FALSE);
        return TRUE;
    }
    if (msg != WM_COMMAND) return FALSE;
    if (LOWORD(wp) == IDCANCEL) {
        EndDialog(dlg, IDCANCEL);
        return TRUE;
    }
    if (LOWORD(wp) != IDOK) return FALSE;
    auto check = [dlg](int id) { return IsDlgButtonChecked(dlg, id) == BST_CHECKED; };
    auto fresh = x;
    auto number = [dlg](int id, int lo, int hi, int& value) {
        BOOL ok = FALSE;
        value = static_cast<int>(GetDlgItemInt(dlg, id, &ok, FALSE));
        if (ok && value >= lo && value <= hi) return true;
        MessageBeep(MB_ICONWARNING);
        SetFocus(GetDlgItem(dlg, id));
        SendDlgItemMessageW(dlg, id, EM_SETSEL, 0, -1);
        return false;
    };
    if (!number(104, 20, 80, fresh.split) || !number(128, 50, 200, fresh.speed) || !number(129, 0, 150, fresh.spring) ||
        !number(130, 0, 100, fresh.fade) || !number(142, 0, 365, fresh.foldDays))
        return TRUE;
    fresh.snapEdges = check(101);
    fresh.remember = check(102);
    fresh.recent = check(111);
    fresh.magnify = check(121);
    fresh.dynamicAccent = check(122);
    fresh.badges = check(123);
    fresh.batterySaver = check(124);
    fresh.aliases = ReadText(dlg, 113);
    if (!ValidAliases(fresh.aliases)) {
        MessageBoxW(dlg, UiEnglish() ? L"Use alias=search text on each line." : L"请按“别名=搜索内容”逐行填写。",
                    L"TaskbarPopup", MB_ICONWARNING);
        return TRUE;
    }
    std::swap(x, fresh);
    if (!SaveEnhancements(SettingsFile())) {
        std::swap(x, fresh);
        MessageBoxW(dlg, UiEnglish() ? L"Could not save settings." : L"保存设置失败。", L"TaskbarPopup", MB_ICONWARNING);
        return TRUE;
    }
    if (x.recent != fresh.recent) Apps_Invalidate();
    if (x.remember != fresh.remember) WindowMemory_Reset();
    EndDialog(dlg, IDOK);
    return TRUE;
}

INT_PTR CALLBACK RuleProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        auto& rule = *reinterpret_cast<TrayRule*>(lp);
        SetWindowLongPtrW(dlg, DWLP_USER, lp);
        English(dlg, L"Tray icon",
                {{201, L"Display name"},
                 {203, L"Group"},
                 {205, L"Never fold this icon"},
                 {206, L"Notify on icon or tooltip changes"},
                 {207, L"Leave blank for the original name or no group."}});
        SendDlgItemMessageW(dlg, 202, EM_SETLIMITTEXT, 48, 0);
        SendDlgItemMessageW(dlg, 204, CB_LIMITTEXT, 24, 0);
        std::set<std::wstring> known;
        for (const auto& item : g_settings.extra.rules)
            if (!item.group.empty() && known.insert(item.group).second)
                SendDlgItemMessageW(dlg, 204, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.group.c_str()));
        SetDlgItemTextW(dlg, 202, rule.label.c_str());
        SetDlgItemTextW(dlg, 204, rule.group.c_str());
        CheckDlgButton(dlg, 205, rule.keep);
        CheckDlgButton(dlg, 206, rule.notify);
        return TRUE;
    }
    if (msg != WM_COMMAND) return FALSE;
    if (LOWORD(wp) == IDCANCEL) {
        EndDialog(dlg, IDCANCEL);
        return TRUE;
    }
    if (LOWORD(wp) != IDOK) return FALSE;
    auto& rule = *reinterpret_cast<TrayRule*>(GetWindowLongPtrW(dlg, DWLP_USER));
    rule.label = ReadText(dlg, 202);
    rule.group = ReadText(dlg, 204);
    rule.keep = IsDlgButtonChecked(dlg, 205) == BST_CHECKED;
    rule.notify = IsDlgButtonChecked(dlg, 206) == BST_CHECKED;
    EndDialog(dlg, IDOK);
    return TRUE;
}

INT_PTR CALLBACK MonitorProc(HWND dlg, UINT msg, WPARAM wp, LPARAM) {
    if (msg == WM_INITDIALOG) {
        English(dlg, L"Performance", {{302, L"Copy diagnostics"}, {IDOK, L"Close"}});
        SetTimer(dlg, 1, 1000, nullptr);
    }
    if (msg == WM_INITDIALOG || msg == WM_TIMER) {
        SetDlgItemTextW(dlg, 301, PerformanceText().c_str());
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(wp) == 302) {
        if (!CopyDiagnosticSummary(dlg)) MessageBeep(MB_ICONWARNING);
        return TRUE;
    }
    if (msg == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
        KillTimer(dlg, 1);
        EndDialog(dlg, IDOK);
        return TRUE;
    }
    return FALSE;
}
}  // namespace

bool ParseEnhancements(const std::wstring& data, Enhancements& result) {
    if (data.empty() || data.size() >= 24575 || data.back() != L'|') return false;
    Enhancements x;
    std::wistringstream in(data);
    int version = 0, flags = 0;
    if (!(in >> version >> flags >> x.split >> x.speed >> x.spring >> x.fade >> x.foldDays) || version != 1 ||
        in.get() != L'|') return false;
    x.snapEdges = (flags & 1) != 0;
    x.remember = (flags & 2) != 0;
    x.recent = (flags & 4) != 0;
    x.magnify = (flags & 8) != 0;
    x.dynamicAccent = (flags & 16) != 0;
    x.badges = (flags & 32) != 0;
    x.batterySaver = (flags & 64) != 0;
    x.split = std::clamp(x.split, 20, 80);
    x.speed = std::clamp(x.speed, 50, 200);
    x.spring = std::clamp(x.spring, 0, 150);
    x.fade = std::clamp(x.fade, 0, 100);
    x.foldDays = std::clamp(x.foldDays, 0, 365);
    std::wstring key, label, group, mode;
    if (!std::getline(in, key, L'|')) return false;
    x.aliases = Decode(key);
    if (!ValidAliases(x.aliases)) return false;
    while (std::getline(in, key, L'|')) {
        if (!std::getline(in, label, L'|') || !std::getline(in, group, L'|') || !std::getline(in, mode, L'|') ||
            mode.size() != 2 || mode.find_first_not_of(L"01") != mode.npos) return false;
        TrayRule rule{Decode(key), Decode(label), Decode(group), mode[0] == L'1', mode[1] == L'1'};
        if (rule.key.empty() || rule.label.size() > 48 || rule.group.size() > 24) return false;
        x.rules.push_back(std::move(rule));
    }
    result = std::move(x);
    return true;
}

bool SaveEnhancements(const std::wstring& path) {
    SettingsFileGuard guard;
    EnsureUnicodeIni();
    const auto& x = g_settings.extra;
    const int flags = static_cast<int>(x.snapEdges) | (x.remember << 1) | (x.recent << 2) | (x.magnify << 3) |
                      (x.dynamicAccent << 4) | (x.badges << 5) | (x.batterySaver << 6);
    std::wostringstream out;
    out << 1 << L' ' << flags << L' ' << x.split << L' ' << x.speed << L' ' << x.spring << L' ' << x.fade << L' '
        << x.foldDays << L'|' << Encode(x.aliases) << L'|';
    for (const auto& rule : x.rules)
        out << Encode(rule.key) << L'|' << Encode(rule.label) << L'|' << Encode(rule.group) << L'|' << rule.keep
            << rule.notify << L'|';
    const auto data = out.str();
    return data.size() < 24575 && WritePrivateProfileStringW(L"General", L"Enhancements", data.c_str(), path.c_str());
}

bool Tray_Edit(HWND owner, const TrayEntry& entry) {
    // 拖动分组会调整规则顺序，设置页快照中的下标可能已指向另一图标。
    const auto entries = Tray_Entries();
    auto current = std::find_if(entries.begin(), entries.end(), [&](const TrayEntry& row) {
        return !row.offline && Tray_SameIcon(row.app, entry.app);
    });
    if (current == entries.end()) return false;
    TrayRule rule;
    if (current->rule >= 0) rule = g_settings.extra.rules[current->rule];
    if (DialogBoxParamW(g_instance, MAKEINTRESOURCEW(602), owner, RuleProc, reinterpret_cast<LPARAM>(&rule)) != IDOK)
        return false;
    if (!Tray_SaveRule(entry, rule)) {
        MessageBeep(MB_ICONWARNING);
        return false;
    }
    return true;
}

void ShowEnhancements(HWND owner) {
    if (DialogBoxParamW(g_instance, MAKEINTRESOURCEW(601), owner, OptionsProc, 0) == IDOK) {
        ApplySettings();
        SettingsDialog_SettingsChanged();
    }
}

void ShowPerformance(HWND owner) { DialogBoxParamW(g_instance, MAKEINTRESOURCEW(603), owner, MonitorProc, 0); }

bool SavingPower() {
    if (!g_settings.extra.batterySaver) return false;
    static ULONGLONG next = 0;
    static bool battery = false;
    if (GetTickCount64() >= next) {
        SYSTEM_POWER_STATUS power{};
        battery = GetSystemPowerStatus(&power) && power.ACLineStatus == 0 && power.BatteryFlag != 128;
        next = GetTickCount64() + 3000;
    }
    return battery;
}

UINT CaptureInterval(unsigned still, bool foreground) {
    if (SavingPower()) return still < 3 ? 100 : 1200;
    if (!still) return 16;
    if (still < 6) return 40;
    if (still < 15) return 100;
    return foreground ? 400 : 800;
}
}  // namespace app
