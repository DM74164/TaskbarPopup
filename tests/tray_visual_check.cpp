#include "checks.h"
#include "../src/common.h"

namespace {
double frameTime = 0;
BYTE frameAlpha = 0;
POINT framePosition{};
bool closed = false;
double TestClock() { return frameTime; }
BOOL WINAPI RecordFrame(HWND, HDC, const POINT* pos, const SIZE*, HDC, const POINT*, COLORREF, const BLENDFUNCTION* blend, DWORD) {
    frameAlpha = blend->SourceConstantAlpha;
    framePosition = *pos;
    return TRUE;
}
BOOL WINAPI CloseImage(HWND) {
    closed = true;
    return TRUE;
}
}  // namespace

#define NowMs TestClock
#define UpdateLayeredWindow RecordFrame
#define DestroyWindow CloseImage
#include "../src/tray_drag.cpp"
#undef DestroyWindow
#undef UpdateLayeredWindow
#undef NowMs

void CheckTrayAnimation(Checks& checks) {
    using namespace app;
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token{};
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) {
        checks.Expect(false, "start GDI+ for drag frames");
        return;
    }
    s_image.window = reinterpret_cast<HWND>(0x4811);
    s_image.pixels = 32;
    s_image.side = 72;
    std::vector<DWORD> pixels(s_image.side * s_image.side);
    s_image.bits = reinterpret_cast<BYTE*>(pixels.data());
    s_image.icon = std::make_shared<Gdiplus::Bitmap>(32, 32, PixelFormat32bppPARGB);
    {
        Gdiplus::Graphics g(s_image.icon.get());
        g.Clear(Gdiplus::Color(255, 64, 128, 192));
    }
    auto ink = [&] { return std::count_if(pixels.begin(), pixels.end(), [](DWORD p) { return p >> 24; }); };
    s_image.motion = true;
    TrayDrag_Move({-230, 450});
    checks.Expect(PaintFrame() && frameAlpha == 255 && framePosition.x == -266 && framePosition.y == 404,
                  "the full-opacity drag image follows the pointer on a secondary display");
    const auto still = pixels;
    frameTime = 47;
    PaintFrame();
    checks.Expect(pixels != still, "the moving icon rotates between frames");
    const auto shaking = pixels;
    const auto fullInk = ink();
    TrayDrag_End(true);
    checks.Expect(!closed && pixels == shaking && frameAlpha == 255, "dissolve starts at the exact last angle");
    frameTime += kDissolveMs / 2;
    PaintFrame();
    checks.Expect(frameAlpha >= 126 && frameAlpha <= 129 && ink() > 0 && ink() < fullInk,
                  "halfway through release the fragments spread, shrink and fade");
    frameTime += kDissolveMs;
    DragProc(s_image.window, WM_TIMER, kFrameTimer, 0);
    checks.Expect(closed, "the timer closes the image after the release animation");
    s_image.released = -1;
    s_image.motion = false;
    closed = false;
    PaintFrame();
    checks.Expect(pixels == still, "reduced motion draws a static drag image");
    TrayDrag_End(true);
    checks.Expect(closed, "reduced motion hides the released icon immediately");
    s_image = {};
    Gdiplus::GdiplusShutdown(token);
}
