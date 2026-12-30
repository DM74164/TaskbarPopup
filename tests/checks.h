#pragma once

#include <cstdio>

struct Checks {
    int failures = 0;
    void Expect(bool ok, const char* description) {
        if (ok) return;
        std::fprintf(stderr, "FAIL %s\n", description);
        ++failures;
    }
};

void CheckTrayIcons(Checks& checks);
void CheckRecovery(Checks& checks);
void CheckGlassLive(Checks& checks);
void CheckTrayCursor(Checks& checks);
void CheckTrayLegacySettings(Checks& checks);
void CheckTrayDrag(Checks& checks);
void CheckTrayAnimation(Checks& checks);
void CheckSettingsPages(Checks& checks);
void CheckSettingsTransfer(Checks& checks);
void CheckTrayHide(Checks& checks);
void CheckFullscreen(Checks& checks);
void CheckDesktopRestore(Checks& checks);
void CheckPanelHostSettings(Checks& checks);
void CheckPanelStatusPolling(Checks& checks);
void CheckTaskbarMotion(Checks& checks);
void CheckImeContext(Checks& checks);
void CheckPanelIme(Checks& checks);
void CheckEdgeFilter(Checks& checks);
void CheckPopupDismiss(Checks& checks);
void CheckPopupMouseHook(Checks& checks);
void CheckDiagnosticSummary(Checks& checks);
void CheckWinKey(Checks& checks);
void CheckStartMonitor(Checks& checks);
void CheckTrayMenuDpi(Checks& checks);
void CheckThumbnailDpi(Checks& checks);
void CheckElevation(Checks& checks);
void CheckFloatWindows(Checks& checks);
void CheckBrightness(Checks& checks);
void CheckSmartSearch(Checks& checks);
void CheckWindowManagement(Checks& checks);
void CheckTrayManagement(Checks& checks);
void CheckEnhancements(Checks& checks);
void CheckPanelStress(Checks& checks);
