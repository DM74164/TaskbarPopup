// 托盘图标的拖影可以跟出面板。鼠标捕获和键盘焦点一直留在原来的迷你栏。
#include "common.h"

#include <cmath>
#include <cstring>

namespace app {
namespace {
using namespace Gdiplus;

constexpr wchar_t kClass[] = L"TaskbarPopupTrayDrag";
constexpr double kDissolveMs = 220.0 * TP_ANIM_SCALE;
constexpr UINT_PTR kFrameTimer = 1;

struct DragImage {
    HWND window = nullptr;
    HDC dc = nullptr;
    HBITMAP surface = nullptr;
    HGDIOBJ oldBitmap = nullptr;
    BYTE* bits = nullptr;
    std::shared_ptr<Bitmap> icon;
    POINT at{};
    int pixels = 0, side = 0;
    double started = 0, released = -1;
    bool motion = false;
};
DragImage s_image;  // 一次只能拖动一个图标，由界面线程使用

// 原图绕中心轻摆。消散从松手时的角度起步，各小块向外散开并变淡。
void DrawDragImage(Graphics& g, Bitmap& icon, int pixels, float angle, float progress) {
    g.RotateTransform(angle);
    g.SetInterpolationMode(InterpolationModeBilinear);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    const float size = static_cast<float>(pixels), half = size / 2;
    if (progress <= 0) {
        g.DrawImage(&icon, RectF(-half, -half, size, size));
        return;
    }
    constexpr int grid = 4;
    const float spread = progress * (2 - progress);
    const float cell = size / grid, tile = cell * (1 - 0.55f * progress);
    const float sw = static_cast<float>(icon.GetWidth()) / grid, sh = static_cast<float>(icon.GetHeight()) / grid;
    for (int row = 0; row < grid; ++row) {
        for (int col = 0; col < grid; ++col) {
            const float x = (col + 0.5f) * cell - half, y = (row + 0.5f) * cell - half;
            RectF target(x * (1 + spread) - tile / 2, y * (1 + spread) - tile / 2 - cell * 0.45f * spread, tile, tile);
            g.DrawImage(&icon, target, col * sw, row * sh, sw, sh, UnitPixel);
        }
    }
}

bool PaintFrame() {
    auto& img = s_image;
    const double now = NowMs();
    const float p = img.released < 0 ? 0.0f : static_cast<float>(std::clamp((now - img.released) / kDissolveMs, 0.0, 1.0));
    if (p >= 1) return false;
    const double elapsed = (img.released < 0 ? now : img.released) - img.started;
    const float angle = img.motion ? static_cast<float>(5 * std::sin(elapsed * 0.033)) * (1 - p) : 0;
    std::memset(img.bits, 0, static_cast<size_t>(img.side) * img.side * 4);
    {
        Bitmap canvas(img.side, img.side, img.side * 4, PixelFormat32bppPARGB, img.bits);
        Graphics g(&canvas);
        g.TranslateTransform(img.side / 2.0f + angle * img.pixels / 120.0f, img.side / 2.0f);
        DrawDragImage(g, *img.icon, img.pixels, angle, p);
    }
    POINT pos{img.at.x - img.side / 2, img.at.y - img.side / 2 - img.pixels / 3}, src{};
    SIZE size{img.side, img.side};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, static_cast<BYTE>(std::lround(255 * (1 - p))), AC_SRC_ALPHA};
    return UpdateLayeredWindow(img.window, nullptr, &pos, &size, img.dc, &src, 0, &blend, ULW_ALPHA) != FALSE;
}

LRESULT CALLBACK DragProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_TIMER:
            if (wp == kFrameTimer && !PaintFrame()) DestroyWindow(hwnd);
            return 0;
        case WM_NCDESTROY:
            if (s_image.oldBitmap && s_image.oldBitmap != HGDI_ERROR) SelectObject(s_image.dc, s_image.oldBitmap);
            if (s_image.surface) DeleteObject(s_image.surface);
            if (s_image.dc) DeleteDC(s_image.dc);
            s_image = {};
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
}  // namespace

bool TrayDrag_Begin(HWND owner, POINT at, int pixels, std::shared_ptr<Gdiplus::Bitmap> icon) {
    TrayDrag_End(false);
    static const ATOM registered = [] {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DragProc;
        wc.hInstance = g_instance;
        wc.lpszClassName = kClass;
        return RegisterClassW(&wc);
    }();
    if (!registered) return false;
    auto& img = s_image;
    img.window = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                                 kClass, L"", WS_POPUP, at.x, at.y, 0, 0, owner, nullptr, g_instance, nullptr);
    if (!img.window) return false;
    img.pixels = std::clamp(pixels, 1, 512);
    img.side = img.pixels * 2 + 8;
    img.icon = std::move(icon);
    if (!img.icon) {  // 没读到图案时沿用格子里的占位图
        img.icon = std::make_shared<Gdiplus::Bitmap>(img.pixels, img.pixels, PixelFormat32bppPARGB);
        Gdiplus::Graphics g(img.icon.get());
        Gdiplus::SolidBrush brush(Gdiplus::Color(180, 150, 150, 150));
        g.FillRectangle(&brush, 0, 0, img.pixels, img.pixels);
    }
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), img.side, -img.side, 1, 32, BI_RGB};
    img.dc = CreateCompatibleDC(nullptr);
    void* bits = nullptr;
    img.surface = CreateDIBSection(img.dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    img.bits = static_cast<BYTE*>(bits);
    if (img.dc && img.surface) img.oldBitmap = SelectObject(img.dc, img.surface);
    img.at = at;
    img.started = NowMs();
    img.motion = kDissolveMs > 0 && AnimationsOn();
    if (!img.oldBitmap || img.oldBitmap == HGDI_ERROR || !img.bits || !PaintFrame()) {
        TrayDrag_End(false);
        return false;
    }
    ShowWindow(img.window, SW_SHOWNOACTIVATE);
    if (img.motion) img.motion = SetTimer(img.window, kFrameTimer, 16, nullptr) != 0;
    return true;
}

void TrayDrag_Move(POINT at) {
    if (!s_image.window || s_image.released >= 0) return;
    s_image.at = at;
    // 开着动画时下一帧一起更新位置；关着时复用已经画好的拖影。
    if (!s_image.motion)
        SetWindowPos(s_image.window, nullptr, at.x - s_image.side / 2, at.y - s_image.side / 2 - s_image.pixels / 3,
                     0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void TrayDrag_End(bool dissolve) {
    if (!s_image.window) return;
    if (dissolve && s_image.motion) {
        s_image.released = NowMs();
        if (PaintFrame()) return;
    }
    DestroyWindow(s_image.window);
}
}  // namespace app
