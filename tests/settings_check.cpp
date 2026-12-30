#include "checks.h"
#include "../src/settings_dialog.cpp"

#include <filesystem>
#include <fstream>

void SetTrayFixture(std::vector<app::TrayApp> apps);

void CheckSettingsPages(Checks& checks) {
    using namespace app;
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token{};
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) {
        checks.Expect(false, "start GDI+ for settings geometry");
        return;
    }
    s_fontFamily = std::make_unique<Gdiplus::FontFamily>(L"Microsoft YaHei UI");
    if (!s_fontFamily->IsAvailable()) s_fontFamily.reset(Gdiplus::FontFamily::GenericSansSerif()->Clone());
    g_settings = Settings{};
    s_v = s_initial = ValuesFromSettings();
    s_v.seg[kSegTheme] = kThemeLight;
    s_v.seg[kSegStyle] = kGlassWin11;
    ApplyLook();
    checks.Expect(!Liquid() && Colors().card.GetValue() == kLight.card.GetValue(), "acrylic keeps its original card color");
    s_baseValid = s_contentValid = true;
    s_v.seg[kSegStyle] = kGlassLiquid;
    ApplyLook();
    checks.Expect(Liquid() && !s_baseValid && !s_contentValid && Colors().card.GetA() < kLight.card.GetA() &&
                      Colors().subtle.GetA() >= kLight.subtle.GetA(),
                  "switching to light liquid glass refreshes both layers, thinning the cards while keeping labels strong");
    s_v.seg[kSegTheme] = kThemeDark;
    ApplyLook();
    checks.Expect(Colors().card.GetValue() == kDark.card.GetValue(), "dark settings keep a separate glass palette");
    s_v.seg[kSegTheme] = kThemeLight;
    ApplyLook();
    s_v.seg[kSegEdge] = kEdgeAll;
    s_v.on[kPerScreen] = s_v.on[kAutoHide] = s_v.on[kKeepFloats] = true;
    s_trayEntries.resize(9);
    for (size_t i = 0; i < s_trayEntries.size(); ++i) {
        s_trayEntries[i].key = std::to_wstring(i);
        const wchar_t* names[] = {L"QQ", L"QQ", L"OneDrive", L"WeChat", L"Windows Security", L"Microsoft Teams"};
        s_trayEntries[i].app.name = names[i % ARRAYSIZE(names)];
        if (i <= 1) s_trayEntries[i].app.ordinal = static_cast<int>(i + 1);
    }
    s_trayEntries[2].hidden = true;
    s_trayEntries[4].pinned = true;
    s_trayEntries[5].offline = s_trayEntries[5].hidden = true;
    std::fill(std::begin(s_v.hold), std::end(s_v.hold), true);
    for (int i = 0; i < 19; ++i) {
        std::wstring exe = L"an-application-with-a-long-notification-icon-name-" + std::to_wstring(i) + L".exe";
        s_v.exclude.push_back(exe);
    }
    auto visible = [](Kind kind, int index) { return FindItem({kind, index, {}}) != nullptr; };
    struct Display { float scale; int w, h; };
    for (bool english : {false, true}) {
        SetUiEnglish(english);
        for (Display display : {Display{1, 1920, 1040}, Display{1.5f, 1366, 728}, Display{2, 800, 550}}) {
            int hotkeyVisits[kHotkeyCount]{};
            for (int page = 0; page < kPageCount; ++page) {
                s_page = page;
                for (int section = 0; section < std::max(1, static_cast<int>(kSections[page].size())); ++section) {
                    s_section[page] = section;
                    FitSettings(display.scale, display.w, display.h);
                    if (page == kPageTray || page == kPageLook || (page == kPageTaskbar && section == 0) ||
                        (page == kPageMini && section == 1)) {
                        Bitmap image(s_width, s_height, PixelFormat32bppPARGB);
                        Graphics graphics(&image);
                        DrawContent(graphics);
                        checks.Expect(graphics.GetLastStatus() == Ok, "render liquid settings controls offscreen");
                    }
                    checks.Expect(s_width <= display.w && s_height <= display.h && s_panel.Width > s_panel.Height,
                                  "Chinese and English settings fit the work area in landscape proportions");
                    for (const Item& it : s_items) {
                        checks.Expect(it.rect.Width > 0 && it.rect.Height > 0 && s_panel.Contains(it.rect),
                                      "every visible control has an on-panel hit target");
                        if (it.kind == kHotkeyRow) {
                            ++hotkeyVisits[it.index];
                            checks.Expect(visible(kSliderRow, kPopupHoldMs + it.index), "each hold hotkey keeps its own duration");
                        }
                        if (it.kind == kSection) {
                            const RectF& r = it.rect;
                            checks.Expect(HitTest(static_cast<int>(r.X + r.Width / 2), static_cast<int>(r.Y + r.Height / 2)) == it,
                                          "subpage tabs are clickable at each DPI");
                        }
                    }
                    if (page == kPageTray && section == 0)
                        checks.Expect(visible(kTrayPin, 0) && !visible(kTrayPin, 2) && visible(kTrayToggle, 2) &&
                                      visible(kAppPage, 1) && visible(kToggleRow, kTrayPinnedOnly) &&
                                      visible(kSliderRow, kTrayColumns), "tray manager has pin, restore, page and filter controls");
                    if (page == kPageTray && section == 1)
                        checks.Expect(visible(kTrayPin, 4) && !visible(kTrayToggle, 0), "pinned tab filters by icon identity");
                    if (page == kPageTray && section == 2)
                        checks.Expect(visible(kTrayToggle, 2) && !visible(kTrayToggle, 4), "hidden tab offers individual restore");
                    if (page == kPageMini && section == 1)
                        checks.Expect(visible(kToggleRow, kGroupWindows) && visible(kSliderRow, kPreviewDelay) &&
                                      visible(kToggleRow, kRankByUsage) && visible(kClearUsage, 0),
                                      "window and search preferences are accessible");
                    if (page == kPageControls) {
                        const auto toggleRows = std::count_if(s_items.begin(), s_items.end(), [](const Item& item) {
                            return item.kind == kToggleRow;
                        });
                        checks.Expect(toggleRows == 2 && visible(kToggleRow, kVolumeCapsule) &&
                                          visible(kToggleRow, kBrightCapsule) && visible(kToggleChip, kClockDate) &&
                                          visible(kSegment, kSegTray * kSegStride) && !visible(kSection, 0),
                                      "the compact controls page keeps styles and clock contents without module visibility toggles");
                    }
                }
            }
            for (int count : hotkeyVisits) checks.Expect(count == 1, "all nine hotkeys appear on exactly one subpage");
        }
    }
    SetPage(kPageHotkeys, 0);
    BuildLayout();
    Activate({kSection, 1, {}});
    BuildLayout();
    checks.Expect(visible(kHotkeyRow, kHotkeyLeft) && !visible(kHotkeyRow, kHotkeySettings), "click selects individual bars");
    OnKey(VK_NEXT);
    BuildLayout();
    checks.Expect(visible(kHotkeyRow, kHotkeyMove) && s_focus == Item{kSection, 2, {}}, "Page Down moves focus with the subpage");
    SetPage(kPageMini);
    SetPage(kPageHotkeys);
    checks.Expect(s_section[kPageHotkeys] == 2, "returning to a category remembers its subpage");
    SetPage(kPageTaskbar, 1);
    BuildLayout();
    Activate({kAppPage, 1, {}});
    BuildLayout();
    checks.Expect(visible(kChip, kAppsPerPage) && !visible(kChip, 0) && visible(kAddChip, 0),
                  "the app list keeps stable indices and the add button on later pages");
    s_v.exclude.resize(1);
    BuildLayout();
    checks.Expect(s_appListPage == 0 && visible(kChip, 0) && !visible(kAppPage, 1), "a shortened list clamps to a valid page");
    FitSettings(2, 800, 550);
    const RECT work{-800, 100, 0, 650};
    const POINT pos = PositionInWorkArea({-40, 600}, work);
    checks.Expect(pos.x >= work.left && pos.y >= work.top && pos.x + s_width == work.right && pos.y + s_height == work.bottom,
                  "resizing near the edge of a secondary monitor keeps the entire settings window reachable");
    g_settings.modules[kSideLeft].volume = false;
    g_settings.modules[kSideRight].clock = false;
    g_settings.modules[kSideLeft].volumeCapsule = false;
    g_settings.modules[kSideRight].volumeCapsule = true;
    s_v = s_initial = ValuesFromSettings();
    ShowSide(kSideLeft);
    checks.Expect(!s_v.on[kVolumeCapsule], "the left bar keeps its own capsule style");
    ShowSide(kSideRight);
    checks.Expect(s_v.on[kVolumeCapsule], "the right bar keeps its own capsule style");
    g_settings.modules[kSideLeft].volume = true;
    const PopupLook preview = DraftLook();
    checks.Expect(preview.modules[kSideLeft].volume && !preview.modules[kSideRight].clock,
                  "settings previews use current module visibility after F2 editing");
    namespace fs = std::filesystem;
    const auto data = fs::temp_directory_path() / (L"TaskbarPopup-tray-focus-" + std::to_wstring(GetCurrentProcessId()) +
                                                  L"-" + std::to_wstring(GetTickCount64()));
    if (fs::create_directory(data) && SetEnvironmentVariableW(L"APPDATA", data.c_str())) {
        g_settings = Settings{};
        SaveSettings();
        TrayApp a, b;
        a.exe = L"C:\\Test\\A.exe";
        a.iconId = {sizeof(NOTIFYICONIDENTIFIER), nullptr, 0, {1}};
        a.name = L"A";
        b = a;
        b.name = L"B";
        b.exe = L"C:\\Test\\B.exe";
        b.iconId.guidItem.Data1++;
        SetTrayFixture({a, b});
        SetPage(kPageTray, 0);
        BuildLayout();
        s_focus = Item{kTrayPin, 1, {}};
        s_showFocus = true;
        OnKey(VK_SPACE);
        BuildLayout();
        checks.Expect(s_trayEntries.front().app.name == b.name && s_trayEntries.front().pinned &&
                      s_focus == Item{kTrayPin, 0, {}}, "keyboard focus follows the newly pinned icon");
        OnKey(VK_SPACE);
        BuildLayout();
        checks.Expect(g_settings.trayOrder.empty(), "second press toggles the same app");

        std::vector<TrayApp> icons(kAppsPerPage + 1, a);
        for (int i = 0; i <= kAppsPerPage; ++i) icons[i].iconId.guidItem.Data1 += i;
        SetTrayFixture(icons);
        RefreshTrayEntries();
        s_trayListPage = 1;
        BuildLayout();
        s_focus = {kTrayPin, kAppsPerPage, {}};
        OnKey(VK_SPACE);
        BuildLayout();
        checks.Expect(s_trayListPage == 0 && s_focus == Item{kTrayPin, 0, {}} &&
                      Tray_SameIcon(s_trayEntries[0].app, icons.back()), "pin follows the icon across pages");
        OnKey(VK_SPACE);
        BuildLayout();
        checks.Expect(s_trayListPage == 1 && s_focus == Item{kTrayPin, kAppsPerPage, {}} &&
                      g_settings.trayOrder.empty(), "unpin returns to the original icon and page");
        OnKey(VK_SPACE);
        SetPage(kPageTray, 1);
        BuildLayout();
        s_focus = {kTrayPin, 0, {}};
        OnKey(VK_SPACE);
        BuildLayout();
        checks.Expect(s_focus == Item{kSection, 1, {}} && FindItem(s_focus),
                      "focus returns to the tab when an icon leaves the pinned list");
        SetTrayFixture({});
        fs::remove(SettingsFile());
        fs::remove(SettingsDir());
        fs::remove(data);
    } else checks.Expect(false, "unable to create scratch dir");
    s_fontFamily.reset();
    Gdiplus::GdiplusShutdown(token);
}

void CheckSettingsTransfer(Checks& checks) {
    using namespace app;
    ModuleSet layout;
    checks.Expect(ParseModuleSetText(L"show=;free=640,48|windows:2.5,3,120,42", layout) && layout.free &&
                      layout.box[kModWindows].x == 2.5f && layout.freeScale == g_settings.iconSize,
                  "legacy free layouts still allow omitted scale and fractional coordinates");
    checks.Expect(ParseModuleSetText(L"show=;free=640,48,110|tray:0,0,1e30,20|windows:0,0,120,42", layout) &&
                      layout.freeScale == 110 && layout.box[kModTray].w == 0 && layout.box[kModWindows].w == 120,
                  "out-of-range layout boxes are ignored without discarding valid neighbors");
    namespace fs = std::filesystem;
    const fs::path data = fs::temp_directory_path() /
                          (L"TaskbarPopup-transfer-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                           std::to_wstring(GetTickCount64()));
    if (!fs::create_directory(data) || !SetEnvironmentVariableW(L"APPDATA", data.c_str())) {
        checks.Expect(false, "create an isolated settings directory");
        return;
    }
    const std::wstring active = SettingsFile();
    const fs::path backup = data / L"backup.ini";
    const fs::path oversized = data / L"oversized.ini";
    g_settings = Settings{};
    g_settings.autoHideOnFullscreen = false;
    g_settings.keepFloatsOnTop = false;
    g_settings.flashAlert = false;
    g_settings.checkUpdates = false;
    for (auto& modules : g_settings.modules) modules.media = false;
    g_settings.iconSize = 110;
    SaveSettings();
    const auto put = [](const wchar_t* section, const wchar_t* key, const wchar_t* value, const wchar_t* file) {
        return WritePrivateProfileStringW(section, key, value, file) != FALSE;
    };
    const auto get = [](const wchar_t* section, const wchar_t* key, const wchar_t* file) {
        return GetPrivateProfileIntW(section, key, 0, file);
    };
    checks.Expect(put(L"State", L"Marker", L"19", active.c_str()) && put(L"Look1", L"IconSize", L"115", active.c_str()),
                  "write a local state marker and an appearance preset");
    const std::wstring alias = SettingsDir() + L"\\.\\settings.ini";
    checks.Expect(!ExportSettings(alias) && get(L"State", L"Marker", active.c_str()) == 19,
                  "an alias of the active INI cannot overwrite the local profile during export");
    Hotkeys_Suspend(true);
    g_settings.iconSize = 120;
    checks.Expect(ImportSettings(active) && g_settings.iconSize == 110 && get(L"Look1", L"IconSize", active.c_str()) == 115,
                  "importing the active INI reloads it and leaves its presets intact");
    checks.Expect(ExportSettings(backup.wstring()) && get(L"General", L"IconSize", backup.c_str()) == 110 &&
                      get(L"Look1", L"IconSize", backup.c_str()) == 115 && get(L"State", L"Marker", backup.c_str()) == 0,
                  "the exported backup includes settings and presets");

    const HANDLE lock = CreateFileW(backup.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    checks.Expect(lock != INVALID_HANDLE_VALUE, "hold the existing backup open to make replacement fail");
    if (lock != INVALID_HANDLE_VALUE) {
        g_settings.iconSize = 120;
        checks.Expect(!ExportSettings(backup.wstring()), "report a failed replacement of a locked backup");
        CloseHandle(lock);
        checks.Expect(get(L"General", L"IconSize", backup.c_str()) == 110, "the original backup survives the failure");
    }

    std::wstring large = L"\xFEFF[General]\r\nIconSize=95\r\n[Look2]\r\n";
    for (int key = 0; key < 1024; ++key)
        large += L"Key" + std::to_wstring(key) + L"=" + std::wstring(70, L'x') + L"\r\n";
    {
        std::ofstream file(oversized, std::ios::binary);
        file.write(reinterpret_cast<const char*>(large.data()), large.size() * sizeof(wchar_t));
        checks.Expect(file.good(), "write a backup with an oversized appearance section");
    }
    const UINT oldSize = get(L"General", L"IconSize", active.c_str());
    checks.Expect(!ImportSettings(oversized.wstring()) && get(L"General", L"IconSize", active.c_str()) == oldSize &&
                      get(L"Look1", L"IconSize", active.c_str()) == 115,
                  "an oversized preset rejects the import without changing settings or presets");
    const auto invalid = data / L"invalid.ini";
    const auto reject = [&](const std::wstring& section) {
        const std::wstring text = L"\xFEFF[General]\r\n" + section + L"\r\n";
        std::ofstream file(invalid, std::ios::binary);
        file.write(reinterpret_cast<const char*>(text.data()), text.size() * sizeof(wchar_t));
        file.close();
        return file.good() && !ImportSettings(invalid.wstring()) &&
               get(L"General", L"IconSize", active.c_str()) == oldSize && get(L"Look1", L"IconSize", active.c_str()) == 115 &&
               get(L"State", L"Marker", active.c_str()) == 19 && g_settings.iconSize == 120;
    };
    checks.Expect(reject(L"DebugLog=1\r\nRunAsAdmin=1\r\nForeignKey=42"), "unrelated INI cannot reset user settings");
    checks.Expect(reject(L"IconSize=95\r\nEnhancements=2 0 50 100 0 40 1||"), "unsupported enhancement version");
    checks.Expect(reject(L"IconSize=95\r\nEnhancements=1 0 50 100 0 40 1||id|name|"), "incomplete tray rule");
    checks.Expect(reject(L"IconSize=95\r\nEnhancements=1 0 50 100 0 40 1|%3Dcalc|"), "empty search alias");
    checks.Expect(reject(L"IconSize=95\r\nTrayIconOrder=" + std::wstring(32767, L'x')), "oversized tray order");
    fs::remove(invalid);
    checks.Expect(put(L"Look1", L"IconGap", L"9", active.c_str()), "add an old preset key that's absent in the backup");
    checks.Expect(put(L"General", L"TrayFilter", L"1", backup.c_str()) &&
                      put(L"General", L"TrayApps", L"qq.exe", backup.c_str()),
                  "add old tray filter keys to the backup");
    g_settings.trayOrder = {L"+sample|R|1<"};
    g_settings.trayPinnedOnly = true;
    g_settings.trayColumns = 6;
    g_settings.groupWindows = false;
    g_settings.previewDelayMs = 1250;
    SaveSettings();
    for (const auto* key : {L"TrayIconOrder", L"TrayPinnedOnly", L"TrayColumns", L"GroupWindows", L"PreviewDelayMs"})
        checks.Expect(put(L"General", key, nullptr, backup.c_str()), "prepare a backup without new settings");
    checks.Expect(ImportSettings(backup.wstring()), "a valid backup can be imported");
    checks.Expect(g_settings.trayOrder.empty() && !g_settings.trayPinnedOnly && g_settings.trayColumns == 0 &&
                  g_settings.groupWindows && g_settings.previewDelayMs == 400,
                  "old backups revert to automatic tray layout, grouped windows and original preview timing");
    checks.Expect(g_settings.iconSize == 110 && get(L"State", L"Marker", active.c_str()) == 19,
                  "an import applies the saved settings and preserves local state");
    checks.Expect(get(L"Look1", L"IconSize", active.c_str()) == 115 && get(L"Look1", L"IconGap", active.c_str()) == 0,
                  "an import replaces the existing preset");
    wchar_t legacyFilter[32]{};
    checks.Expect(get(L"General", L"TrayFilter", active.c_str()) == 0 &&
                      GetPrivateProfileStringW(L"General", L"TrayApps", nullptr, legacyFilter, ARRAYSIZE(legacyFilter),
                                               active.c_str()) == 0,
                  "importing an old backup discards obsolete tray filter keys");
    g_settings.trayColumns = 5;
    checks.Expect(SaveLookPreset(2) == 2, "save a preset with a custom tray width");
    g_settings.trayColumns = 9;
    g_settings.trayPinnedOnly = true;
    ApplyLookPreset(2);
    checks.Expect(g_settings.trayColumns == 5 && g_settings.trayPinnedOnly,
                  "appearance presets restore tray columns independently of filtering");
    ApplyLookPreset(1);
    checks.Expect(g_settings.trayColumns == 5, "a legacy preset without tray columns preserves the current width");

    fs::remove(active);
    fs::remove(SettingsDir());
    fs::remove(backup);
    fs::remove(oversized);
    fs::remove(data);
}
