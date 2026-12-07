#include "checks.h"
#include "../src/common.h"

namespace {

const HWND kTaskbar = reinterpret_cast<HWND>(0x8901);
const HWND kOverlay = reinterpret_cast<HWND>(0x8902);
bool systemAnimations = true;
std::vector<std::pair<HWND, int>> visibility;

BOOL WINAPI RecordVisibility(HWND hwnd, int command) {
    visibility.emplace_back(hwnd, command);
    return TRUE;
}

BOOL WINAPI AnimWindowExists(HWND hwnd) { return hwnd == kTaskbar || hwnd == kOverlay; }
bool FixtureAnimations() { return systemAnimations; }

}  // namespace

#define ShowWindow RecordVisibility
#define ShowWindowAsync RecordVisibility
#define IsWindow AnimWindowExists
#define AnimationsOn FixtureAnimations
#include "../src/taskbar_anim.cpp"
#undef AnimationsOn
#undef IsWindow
#undef ShowWindowAsync
#undef ShowWindow

void CheckTaskbarMotion(Checks& checks) {
    using namespace app;
    t_generation = s_generation;
    s_slides.push_back(std::make_unique<Slide>());
    Slide& slide = *s_slides.back();
    slide.taskbar = kTaskbar;
    slide.overlay = kOverlay;
    slide.moving = true;
    slide.to = 0;

    systemAnimations = false;
    checks.Expect(!Step() && !slide.moving && slide.pos == 0 &&
                      visibility == std::vector<std::pair<HWND, int>>{{kOverlay, SW_HIDE}, {kTaskbar, SW_SHOWNA}},
                  "disabling animations finishes an active taskbar slide at its target");
    visibility.clear();
    OnHide({kTaskbar, nullptr, {}, true, 0});
    OnShow(kTaskbar, 0);
    checks.Expect(visibility == std::vector<std::pair<HWND, int>>{{kOverlay, SW_HIDE}, {kTaskbar, SW_HIDE},
                                                                 {kOverlay, SW_HIDE}, {kTaskbar, SW_SHOWNA}},
                  "later hides and shows use the real taskbar directly");
    s_slides.clear();
}
