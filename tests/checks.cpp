#include "checks.h"

#include <string_view>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const std::string_view name = argv[1];
    Checks checks;
    if (name == "tray-icons") {
        CheckTrayIcons(checks);
    } else if (name == "glass-live") {
        CheckGlassLive(checks);
    } else if (name == "tray-cursor") {
        CheckTrayCursor(checks);
    } else if (name == "tray-legacy-settings") {
        CheckTrayLegacySettings(checks);
    } else if (name == "tray-drag") {
        CheckTrayHide(checks);
    } else if (name == "tray-animation") {
        CheckTrayAnimation(checks);
    } else if (name == "settings-pages") {
        CheckSettingsPages(checks);
    } else if (name == "settings-transfer") {
        CheckSettingsTransfer(checks);
    } else if (name == "desktop-restore") {
        CheckDesktopRestore(checks);
    } else if (name == "host-settings") {
        CheckPanelHostSettings(checks);
        CheckTaskbarMotion(checks);
    } else if (name == "panel-status") {
        CheckPanelStatusPolling(checks);
    } else if (name == "ime") {
        CheckImeContext(checks);
        CheckPanelIme(checks);
    } else if (name == "edge-filter") {
        CheckEdgeFilter(checks);
    } else if (name == "popup-dismiss") {
        CheckPopupMouseHook(checks);
        CheckPopupDismiss(checks);
    } else if (name == "diagnostic-summary") {
        CheckDiagnosticSummary(checks);
    } else if (name == "fullscreen") {
        CheckFullscreen(checks);
    } else if (name == "win-key") {
        CheckWinKey(checks);
        CheckStartMonitor(checks);
    } else if (name == "mixed-dpi") {
        CheckTrayMenuDpi(checks);
        CheckThumbnailDpi(checks);
    } else if (name == "elevation") {
        CheckElevation(checks);
    } else if (name == "float-windows") {
        CheckFloatWindows(checks);
    } else if (name == "brightness") {
        CheckBrightness(checks);
    } else if (name == "smart-search") {
        CheckSmartSearch(checks);
    } else if (name == "window-management") {
        CheckWindowManagement(checks);
    } else if (name == "tray-management") {
        CheckTrayManagement(checks);
    } else if (name == "enhancements") {
        CheckEnhancements(checks);
    } else if (name == "panel-stress") {
        CheckPanelStress(checks);
    } else if (name == "recovery") {
        CheckRecovery(checks);
    } else {
        return 2;
    }
    return checks.failures ? 1 : 0;
}
