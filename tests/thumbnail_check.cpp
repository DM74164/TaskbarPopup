#include "checks.h"
#include "../src/thumbnail.cpp"

void CheckThumbnailDpi(Checks& checks) {
    using namespace app;
    for (float scale : {1.0f, 1.5f, 2.0f}) {
        for (ThumbPlace place : {kThumbAbove, kThumbLeft, kThumbRight}) {
            Gallery gallery;
            gallery.place = place;
            gallery.scale = scale;
            gallery.bounds = {-2560, -160, 0, 1280};
            gallery.at = place == kThumbAbove ? POINT{-80, 1210}
                         : place == kThumbLeft ? POINT{-60, 1180}
                                               : POINT{-2400, 1180};
            RECT area = AvailableArea(gallery);
            for (int count : {2, 6, 15}) {
                const Grid grid = MakeGrid(count, {Width(area), Height(area)}, scale, place != kThumbAbove);
                const SIZE size = grid.FrameSize();
                const POINT at = FramePosition(place, gallery.at, area, size);
                const RECT frame{at.x, at.y, at.x + size.cx, at.y + size.cy};
                checks.Expect(grid.imageH > 0 && frame.left >= gallery.bounds.left &&
                                  frame.top >= gallery.bounds.top && frame.right <= gallery.bounds.right &&
                                  frame.bottom <= gallery.bounds.bottom,
                              "a scaled thumbnail gallery stays inside the trigger monitor with a negative origin");
                checks.Expect(place == kThumbAbove ? frame.bottom <= gallery.at.y
                              : place == kThumbLeft ? frame.right <= gallery.at.x : frame.left >= gallery.at.x,
                              "the thumbnail gallery stays on the inside edge of the triggering tile");
            }
        }
    }
    const RECT tiny{100, 200, 140, 230};
    const POINT clamped = FramePosition(kThumbAbove, {120, 210}, tiny, {300, 200});
    checks.Expect(clamped.x == tiny.left && clamped.y == tiny.top,
                  "FramePosition clamps oversized frames cleanly without inverted clamp bounds");
}
