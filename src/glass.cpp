// 液态玻璃材质。
//
// 弹出前先截下弹窗后面的屏幕内容，模糊一遍并提高饱和度。再用圆角矩形的有向距离场
// 算出每个像素离边缘多远：靠近边缘的一圈像凸透镜一样把背景往里折射（红绿蓝三个通道的折射量略有不同，
// 带出一点色散），再叠上淡淡的着色、顶部的光泽、沿边缘的高光，外面画一圈柔和的阴影。
//
// 这些只和面板形状有关的量在 Prepare 里一次算好；动画的每一帧只需要按位移去背景里取色，
// 面板滑动时背景保持不动，像一块真的玻璃在上面移动。
// Win11 原版照系统的亚克力：平的，模糊得更厉害，浓浓的系统灰色着色（上面的字看得清），
// 一点点颗粒，一圈 1 像素的细边框。
#include "common.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <thread>

namespace app {
namespace {

inline float Clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

// 圆角矩形的有向距离（内部为负），(x, y) 相对于矩形中心，hx/hy 是去掉圆角后的半宽半高。
// nx/ny 返回指向外侧的单位法线
float RoundRectDistance(float x, float y, float hx, float hy, float r, float& nx, float& ny) {
    float sx = x < 0 ? -1.0f : 1.0f, sy = y < 0 ? -1.0f : 1.0f;
    float qx = std::fabs(x) - hx, qy = std::fabs(y) - hy;
    if (qx > 0 && qy > 0) {
        float len = std::sqrt(qx * qx + qy * qy);
        nx = sx * qx / len;
        ny = sy * qy / len;
        return len - r;
    }
    if (qx > qy) {
        nx = sx;
        ny = 0;
        return qx - r;
    }
    nx = 0;
    ny = sy;
    return qy - r;
}

float RoundRectDistance(float x, float y, float hx, float hy, float r) {
    float nx, ny;
    return RoundRectDistance(x, y, hx, hy, r, nx, ny);
}

// 横向盒式模糊一行，越界取边缘像素
void BoxBlurRow(const DWORD* src, DWORD* dst, int n, int r) {
    const int window = 2 * r + 1, inv = (65536 + window / 2) / window;  // 除法换成乘法（四舍五入，白的不会越模糊越灰）
    int sb = 0, sg = 0, sr = 0;
    for (int i = -r; i <= r; ++i) {
        DWORD p = src[std::clamp(i, 0, n - 1)];
        sb += p & 0xFF;
        sg += (p >> 8) & 0xFF;
        sr += (p >> 16) & 0xFF;
    }
    for (int i = 0; i < n; ++i) {
        dst[i] = 0xFF000000 | (((sr * inv + 0x8000) >> 16) << 16) | (((sg * inv + 0x8000) >> 16) << 8) | ((sb * inv + 0x8000) >> 16);
        DWORD add = src[std::min(i + r + 1, n - 1)], sub = src[std::max(i - r, 0)];
        sb += static_cast<int>(add & 0xFF) - static_cast<int>(sub & 0xFF);
        sg += static_cast<int>((add >> 8) & 0xFF) - static_cast<int>((sub >> 8) & 0xFF);
        sr += static_cast<int>((add >> 16) & 0xFF) - static_cast<int>((sub >> 16) & 0xFF);
    }
}

// 纵向盒式模糊整张图：每列一组累加和，一行一行往下推，按内存顺序访问
void BoxBlurColumns(const DWORD* src, DWORD* dst, int w, int h, int r, std::vector<int>& sums) {
    const int window = 2 * r + 1, inv = (65536 + window / 2) / window;
    sums.assign(static_cast<size_t>(w) * 3, 0);
    int* s = sums.data();
    auto row = [&](int y) { return src + static_cast<size_t>(std::clamp(y, 0, h - 1)) * w; };
    for (int i = -r; i <= r; ++i) {
        const DWORD* p = row(i);
        for (int x = 0; x < w; ++x) {
            s[3 * x] += p[x] & 0xFF;
            s[3 * x + 1] += (p[x] >> 8) & 0xFF;
            s[3 * x + 2] += (p[x] >> 16) & 0xFF;
        }
    }
    for (int y = 0; y < h; ++y) {
        DWORD* out = dst + static_cast<size_t>(y) * w;
        const DWORD* add = row(y + r + 1);
        const DWORD* sub = row(y - r);
        for (int x = 0; x < w; ++x) {
            int* c = s + 3 * x;
            out[x] = 0xFF000000 | (((c[2] * inv + 0x8000) >> 16) << 16) | (((c[1] * inv + 0x8000) >> 16) << 8) |
                     ((c[0] * inv + 0x8000) >> 16);
            c[0] += static_cast<int>(add[x] & 0xFF) - static_cast<int>(sub[x] & 0xFF);
            c[1] += static_cast<int>((add[x] >> 8) & 0xFF) - static_cast<int>((sub[x] >> 8) & 0xFF);
            c[2] += static_cast<int>((add[x] >> 16) & 0xFF) - static_cast<int>((sub[x] >> 16) & 0xFF);
        }
    }
}

// 横竖各做三遍盒式模糊，效果接近高斯模糊
void Blur(std::vector<DWORD>& px, int w, int h, int r) {
    std::vector<DWORD> tmp(px.size());
    std::vector<int> sums;
    for (int pass = 0; pass < 3; ++pass) {
        for (int y = 0; y < h; ++y) BoxBlurRow(&px[static_cast<size_t>(y) * w], &tmp[static_cast<size_t>(y) * w], w, r);
        BoxBlurColumns(tmp.data(), px.data(), w, h, r, sums);
    }
}

// 缩小一半：每 2×2 个像素取平均，奇数边上的取边缘像素
std::vector<DWORD> HalfSize(const std::vector<DWORD>& px, int w, int h, int hw, int hh) {
    std::vector<DWORD> out(static_cast<size_t>(hw) * hh);
    for (int y = 0; y < hh; ++y) {
        const DWORD* r0 = &px[static_cast<size_t>(2 * y) * w];
        const DWORD* r1 = &px[static_cast<size_t>(std::min(2 * y + 1, h - 1)) * w];
        DWORD* o = &out[static_cast<size_t>(y) * hw];
        for (int x = 0; x < hw; ++x) {
            int x0 = 2 * x, x1 = std::min(2 * x + 1, w - 1);
            DWORD a = r0[x0], b = r0[x1], c = r1[x0], d = r1[x1];
            DWORD lo = ((a & 0xFF00FF) + (b & 0xFF00FF) + (c & 0xFF00FF) + (d & 0xFF00FF) + 0x020002) >> 2;
            DWORD mid = ((a & 0xFF00) + (b & 0xFF00) + (c & 0xFF00) + (d & 0xFF00) + 0x200) >> 2;
            o[x] = 0xFF000000 | (lo & 0xFF00FF) | (mid & 0xFF00);
        }
    }
    return out;
}

// 放大回 w×h：双线性插值，半尺寸图的像素中心在原图的 2x+0.5 处
void DoubleSize(const std::vector<DWORD>& half, int hw, int hh, std::vector<DWORD>& out, int w, int h) {
    out.resize(static_cast<size_t>(w) * h);
    // 每个坐标在半尺寸图里的两个邻居：i1 近（权重 3/4），i0 远（权重 1/4）
    auto taps = [](int n, int hn, std::vector<int>& i0, std::vector<int>& i1) {
        i0.resize(n);
        i1.resize(n);
        for (int i = 0; i < n; ++i) {
            int k = std::min(i / 2, hn - 1);
            i1[i] = k;
            i0[i] = i % 2 == 0 ? std::max(k - 1, 0) : std::min(k + 1, hn - 1);
        }
    };
    std::vector<int> x0, x1, y0, y1;
    taps(w, hw, x0, x1);
    taps(h, hh, y0, y1);
    for (int y = 0; y < h; ++y) {
        const DWORD* ra = &half[static_cast<size_t>(y0[y]) * hw];  // 远的一行
        const DWORD* rb = &half[static_cast<size_t>(y1[y]) * hw];  // 近的一行
        DWORD* o = &out[static_cast<size_t>(y) * w];
        for (int x = 0; x < w; ++x) {
            // 四个点的权重：近的 3×3，横向远的 1×3，纵向远的 3×1，对角 1×1，合计 16
            DWORD p00 = rb[x1[x]], p01 = rb[x0[x]], p10 = ra[x1[x]], p11 = ra[x0[x]];
            DWORD lo = (9 * (p00 & 0xFF00FF) + 3 * (p01 & 0xFF00FF) + 3 * (p10 & 0xFF00FF) + (p11 & 0xFF00FF) + 0x080008) >> 4;
            DWORD mid = (9 * (p00 & 0xFF00) + 3 * (p01 & 0xFF00) + 3 * (p10 & 0xFF00) + (p11 & 0xFF00) + 0x800) >> 4;
            o[x] = 0xFF000000 | (lo & 0xFF00FF) | (mid & 0xFF00);
        }
    }
}

// 提高饱和度，背景透过玻璃显得更鲜亮（amount 按 1/256 的定点数算）
void Saturate(std::vector<DWORD>& px, float amount) {
    const int k = static_cast<int>(std::lround(amount * 256));
    for (DWORD& p : px) {
        int b = p & 0xFF, g = (p >> 8) & 0xFF, r = (p >> 16) & 0xFF;
        int l = (77 * r + 150 * g + 29 * b) >> 8;
        auto adj = [&](int c) { return static_cast<DWORD>(std::clamp(l + (((c - l) * k) >> 8), 0, 255)); };
        p = 0xFF000000 | (adj(r) << 16) | (adj(g) << 8) | adj(b);
    }
}

// 在 w×h 的图上双线性取一个通道；x、y 是连续坐标（像素中心在 .5），越界取边缘
float SampleChannel(const std::vector<DWORD>& px, int w, int h, float x, float y, int shift) {
    float fx = std::clamp(x - 0.5f, 0.0f, static_cast<float>(w - 1));
    float fy = std::clamp(y - 0.5f, 0.0f, static_cast<float>(h - 1));
    int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
    int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    float tx = fx - x0, ty = fy - y0;
    const DWORD* r0 = &px[static_cast<size_t>(y0) * w];
    const DWORD* r1 = &px[static_cast<size_t>(y1) * w];
    float a = static_cast<float>((r0[x0] >> shift) & 0xFF), b = static_cast<float>((r0[x1] >> shift) & 0xFF);
    float c = static_cast<float>((r1[x0] >> shift) & 0xFF), d = static_cast<float>((r1[x1] >> shift) & 0xFF);
    float top = a + (b - a) * tx, bottom = c + (d - c) * tx;
    return top + (bottom - top) * ty;
}

// 截图的范围：多截一圈，模糊和边缘折射取样都不会碰到截图的边；不超出窗口所在的屏幕
RECT ShotArea(const RECT& window, float scale) {
    int pad = static_cast<int>(std::lround(28 * scale));
    RECT area = {window.left - pad, window.top - pad, window.right + pad, window.bottom + pad};
    MONITORINFO mi = {sizeof(mi)};
    if (GetMonitorInfoW(MonitorFromRect(&window, MONITOR_DEFAULTTONEAREST), &mi)) IntersectRect(&area, &area, &mi.rcMonitor);
    return area;
}

// 原图 → 背景：缩小一半再模糊、提高饱和度，再放大回来（模糊得很厉害，看不出区别，快好几倍）
void Process(GlassShot& out, float scale, int style) {
    int hw = (out.w + 1) / 2, hh = (out.h + 1) / 2;
    std::vector<DWORD> half = HalfSize(out.raw, out.w, out.h, hw, hh);
    float radius = style == kGlassWin11 ? 9.0f : 4.5f;
    Blur(half, hw, hh, std::max(1, static_cast<int>(std::lround(radius * scale))));
    Saturate(half, style == kGlassWin11 ? 1.2f : 1.38f);
    DoubleSize(half, hw, hh, out.blur, out.w, out.h);
}

}  // namespace

void DrawLiquidRim(Gdiplus::Graphics& g, Gdiplus::GraphicsPath& path, const Gdiplus::RectF& r,
                   float scale, bool light, const Gdiplus::Color& rim) {
    using namespace Gdiplus;
    // 左上、右下接住面板轮廓的反光，背光处的细轮廓让白底上也能分出层次。
    const float width = std::max(1.0f, 0.9f * scale);
    Pen outline(Color(light ? 19 : 28, 16, 25, 50), width * 1.8f);
    g.DrawPath(&outline, &path);
    PointF start(r.X - 1, r.Y - 1), end(r.GetRight() + 1, r.GetBottom() + 1);
    LinearGradientBrush reflection(start, end, rim, rim);
    const BYTE alpha = rim.GetA();
    const Color glints[] = {rim, Color(alpha / 2, 255, 255, 255), Color(alpha / 7, 255, 255, 255),
                            Color(alpha * 3 / 4, 255, 255, 255)};
    const REAL stops[] = {0, 0.22f, 0.65f, 1};
    reflection.SetInterpolationColors(glints, stops, ARRAYSIZE(stops));
    Pen edge(&reflection, width);
    g.DrawPath(&edge, &path);
}

// 调节条上的白色滑块，沿着拖动方向略长。保持原有中心点和两端的可拖范围。
void DrawLiquidThumb(Gdiplus::Graphics& g, float cx, float cy, float scale, bool hot, bool vertical) {
    using namespace Gdiplus;
    const float along = (hot ? 11.0f : 10.0f) * scale, across = (hot ? 8.5f : 7.5f) * scale;
    const float rx = vertical ? across : along, ry = vertical ? along : across;
    RectF r(cx - rx, cy - ry, 2 * rx, 2 * ry);
    GraphicsPath path;
    AddRoundRect(path, r, across);
    GraphicsState state = g.Save();
    g.TranslateTransform(0, 1.2f * scale);
    SolidBrush shadow(Color(48, 8, 17, 35));
    g.FillPath(&shadow, &path);
    g.Restore(state);
    LinearGradientBrush face(PointF(0, r.Y - 1), PointF(0, r.GetBottom() + 1),
                             Color(255, 255, 255, 255), Color(238, 241, 246, 255));
    g.FillPath(&face, &path);
    DrawLiquidRim(g, path, r, scale, true, Color(235, 255, 255, 255));
}

bool Glass::Shoot(const RECT& window, float scale, int style, GlassShot& out, const GlassSnapshot* same, bool includeLayered) {
    RECT area = ShotArea(window, scale);
    out.area = area;
    out.w = std::max(0L, area.right - area.left);
    out.h = std::max(0L, area.bottom - area.top);
    out.raw.clear();
    out.blur.clear();
    if (out.w <= 0 || out.h <= 0) {
        out.w = out.h = 0;
        return same == nullptr;
    }
    if (!CaptureScreen(area, out.raw, includeLayered)) {
        if (same) return false;
        out.raw.assign(static_cast<size_t>(out.w) * out.h, 0xFF202024);
    }
    if (same && same->pixels && EqualRect(&same->area, &area) && same->pixels->size() == out.raw.size() &&
        memcmp(same->pixels->data(), out.raw.data(), out.raw.size() * sizeof(DWORD)) == 0)
        return false;
    Process(out, scale, style);
    return true;
}

void Glass::Capture(const RECT& window, float scale) {
    GlassShot shot;
    Shoot(window, scale, m_style, shot);
    Adopt(std::move(shot), scale);
}

void Glass::Extend(const RECT& window) {
    GlassShot shot;
    shot.area = ShotArea(window, m_scale);
    RECT inside;
    if (m_raw && IntersectRect(&inside, &shot.area, &m_area) && EqualRect(&inside, &shot.area)) return;
    shot.w = std::max(0L, shot.area.right - shot.area.left);
    shot.h = std::max(0L, shot.area.bottom - shot.area.top);
    if (shot.w <= 0 || shot.h <= 0) return;
    if (!CaptureScreen(shot.area, shot.raw)) shot.raw.assign(static_cast<size_t>(shot.w) * shot.h, 0xFF202024);
    RECT old;
    if (m_raw && IntersectRect(&old, &shot.area, &m_area)) {
        for (LONG y = old.top; y < old.bottom; ++y)
            memcpy(&shot.raw[static_cast<size_t>(y - shot.area.top) * shot.w + (old.left - shot.area.left)],
                   m_raw->data() + static_cast<size_t>(y - m_area.top) * m_w + (old.left - m_area.left),
                   static_cast<size_t>(old.right - old.left) * sizeof(DWORD));
    }
    Process(shot, m_scale, m_style);
    Adopt(std::move(shot), m_scale);
}

void Glass::Adopt(GlassShot&& shot, float scale) {
    m_scale = scale;
    m_area = shot.area;
    m_w = shot.w;
    m_h = shot.h;
    m_raw = shot.raw.empty() ? nullptr : std::make_shared<std::vector<DWORD>>(std::move(shot.raw));
    m_blur.swap(shot.blur);
    ++m_version;
}

struct GlassCapture::Job {
    HWND window = nullptr;
    UINT message = 0;
    GlassSnapshot previous;
    Result result{};
    bool includeLayered = true;
    std::atomic<bool> ready{false};
};

void CALLBACK GlassCapture::Run(PTP_CALLBACK_INSTANCE, void* context) {
    std::unique_ptr<std::shared_ptr<Job>> request(static_cast<std::shared_ptr<Job>*>(context));
    Job& job = **request;
    Result& result = job.result;
    result.changed = Glass::Shoot(result.window, result.scale, result.style, result.shot, &job.previous, job.includeLayered);
    result.capturedPixels = result.shot.raw.size();
    job.previous = {};
    if (!result.changed) result.shot = {};
    job.ready.store(true, std::memory_order_release);
    PostMessageW(job.window, job.message, 0, 0);
}

bool GlassCapture::Start(HWND window, UINT message, UINT generation, RECT area, float scale, const Glass& glass, bool compare,
                         bool includeLayered) {
    if (!window || m_job) return false;
    auto job = std::make_shared<Job>();
    job->window = window;
    job->message = message;
    job->includeLayered = includeLayered;
    if (compare) job->previous = glass.Snapshot();
    job->result = {generation, area, scale, glass.Style()};
    auto* request = new std::shared_ptr<Job>(job);
    if (!TrySubmitThreadpoolCallback(Run, request, nullptr)) {
        delete request;
        return false;
    }
    m_job = std::move(job);
    return true;
}

std::optional<GlassCapture::Result> GlassCapture::Take() {
    if (!m_job || !m_job->ready.load(std::memory_order_acquire)) return std::nullopt;
    auto job = std::move(m_job);
    return std::move(job->result);
}

void Glass::Prepare(int width, int height, const Gdiplus::RectF& panel, float radius) {
    if (width <= 0 || height <= 0 || !(panel.Width > 0 && panel.Height > 0 && m_scale > 0)) {
        m_texW = m_texH = 0;
        m_texels.clear();
        return;
    }
    if (!m_texels.empty() && width == m_texW && height == m_texH && radius == m_texRadius && m_scale == m_texScale &&
        m_style == m_texStyle && panel.Equals(m_texPanel))
        return;
    m_texScale = m_scale;
    m_texStyle = m_style;
    m_texW = width;
    m_texH = height;
    m_texPanel = panel;
    m_texRadius = radius;
    m_texels.assign(static_cast<size_t>(m_texW) * m_texH, Texel{});

    const float s = m_scale;
    const bool liquid = m_style == kGlassLiquid;
    // 窄侧栏两边的弯曲区域不相交。小圆角也保留一圈连续的折射。
    const float bevel = std::min(20 * s, 0.40f * std::min(panel.Width, panel.Height));
    const float rimWidth = std::max(1.0f, 1.12f * s);
    const float border = std::max(1.0f, std::round(s));  // Win11 原版的边框宽度
    const float shadowSigma = (liquid ? 9.0f : 11.0f) * s, shadowDy = (liquid ? 4.5f : 6.0f) * s;
    const float lx = -0.60f, ly = -0.80f;

    const float cx = panel.X + panel.Width / 2, cy = panel.Y + panel.Height / 2;
    const float hx = panel.Width / 2 - radius, hy = panel.Height / 2 - radius;
    const float shadowReach = 3 * shadowSigma + shadowDy;
    const float twoSigma2 = 2 * shadowSigma * shadowSigma;

    for (int y = 0; y < m_texH; ++y) {
        Texel* row = &m_texels[static_cast<size_t>(y) * m_texW];
        float py = y + 0.5f;
        const float v = Clamp01((py - panel.Y) / panel.Height);
        const float wash = (1 - v) * (1 - v);
        for (int x = 0; x < m_texW; ++x) {
            float px = x + 0.5f;
            float nx, ny;
            float d = RoundRectDistance(px - cx, py - cy, hx, hy, radius, nx, ny);
            float cover = Clamp01(0.5f - d);

            float shadow = 0;
            if (cover < 1) {
                float ds = RoundRectDistance(px - cx, py - cy - shadowDy, hx, hy, radius);
                if (ds < shadowReach) {
                    float q = std::max(0.0f, ds + 2 * s);
                    shadow = std::exp(-q * q / twoSigma2);  // 深浅色玻璃的阴影浓淡不同，Render 时再乘
                    if (liquid) {
                        // 贴边阴影提供白底上的轮廓，外侧的投影更轻，避免在窗口边界截出横线。
                        const float contact = Clamp01(1 - d / (4.0f * s));
                        shadow = 0.66f * shadow + 0.34f * contact * contact;
                    }
                    if (shadow < 0.008f) shadow = 0;
                }
            }
            Texel& t = row[x];
            t.cover = static_cast<BYTE>(std::lround(cover * 255));
            t.shadow = static_cast<BYTE>(std::lround(shadow * 255));
            if (!t.cover) continue;

            float depth = std::max(0.0f, -d);
            if (m_style == kGlassWin11) {  // 平的，最外面一圈细边框（深色时亮一点，浅色时暗一点，Render 时再分）
                t.light = static_cast<BYTE>(std::lround(Clamp01(border + 0.5f - depth) * 255));
                continue;
            }
            // 一层很淡的斜向反光。面板中央不做色散或额外的背景采样。
            const float u = Clamp01((px - panel.X) / panel.Width);
            t.gloss = static_cast<BYTE>(std::lround(wash * (1.0f - 0.5f * u) * 255));
            if (depth >= bevel) continue;

            // 外缘向内折射，内侧再轻微反向拉伸，位移和斜率都在接入平面时归零。
            const float z = depth / bevel, k = 1 - z;
            const float disp = bevel * (1.85f - 5.0f * z) * k * k;
            t.dx = -nx * disp;
            t.dy = -ny * disp;
            t.bevel = 1;

            // 左上主光与右下反射在圆角处汇聚。亮线、内侧暗带和回光分开，浅色背景上也能看见厚度。
            const float ndl = nx * lx + ny * ly;
            const float facing = std::max(0.0f, ndl), away = std::max(0.0f, -ndl);
            const float rim = Clamp01(rimWidth + 0.5f - depth);
            const float spec = facing * facing + 0.80f * away * away;
            const float highlight = 0.12f + spec * (0.42f + 0.75f * std::abs(u + v - 1));
            const float shoulder = Clamp01(1 - std::abs(depth / s - 2.8f) * 0.35f);
            const float bounce = 8 * z * k * k * k;
            const float light = Clamp01(highlight * rim + 0.22f * k * k * facing +
                                        0.16f * bounce * away * away);
            t.light = static_cast<BYTE>(std::lround(light * 255));
            t.shade = static_cast<BYTE>(std::lround((0.060f + 0.065f * away) * shoulder * shoulder * 255));
        }
    }
}

DWORD Glass::Fetch(int x, int y) const {
    if (m_blur.empty()) return 0xFF202024;
    x = std::clamp(x, 0, m_w - 1);
    y = std::clamp(y, 0, m_h - 1);
    return m_blur[static_cast<size_t>(y) * m_w + x];
}

// 边缘一圈：三个通道按略有不同的位移各取一次，带出色散
void Glass::SampleBevel(float x, float y, const Texel& t, float rgb[3]) const {
    if (m_blur.empty()) {
        rgb[0] = rgb[1] = rgb[2] = 32;
        return;
    }
    rgb[0] = SampleChannel(m_blur, m_w, m_h, x + t.dx * 0.96f, y + t.dy * 0.96f, 16);
    rgb[1] = SampleChannel(m_blur, m_w, m_h, x + t.dx, y + t.dy, 8);
    rgb[2] = SampleChannel(m_blur, m_w, m_h, x + t.dx * 1.04f, y + t.dy * 1.04f, 0);
}

void Glass::Render(DWORD* pixels, POINT origin, int slide, int slideX) const {
    if (!pixels || m_texels.empty()) return;
    // 大画布按行分段复用线程池。小画布直接画，避免排队比计算还慢。
    constexpr int kMaxWorkers = 4;
    static const int workers = std::clamp(static_cast<int>(std::thread::hardware_concurrency()), 1, kMaxWorkers);
    const int height = m_texH;
    if (workers == 1 || height < workers || static_cast<long long>(m_texW) * height < 200000) {
        RenderRows(pixels, origin, slide, slideX, 0, height);
        return;
    }

    struct Rows {
        const Glass* glass;
        DWORD* pixels;
        POINT origin;
        int slide, slideX, first, end;
    };
    std::array<Rows, kMaxWorkers - 1> rows{};
    std::array<PTP_WORK, kMaxWorkers - 1> tasks{};
    for (int i = 1; i < workers; ++i) {
        auto& part = rows[i - 1];
        part = {this, pixels, origin, slide, slideX, height * i / workers, height * (i + 1) / workers};
        auto& task = tasks[i - 1];
        task = CreateThreadpoolWork([](PTP_CALLBACK_INSTANCE, void* context, PTP_WORK) {
            const auto& work = *static_cast<const Rows*>(context);
            work.glass->RenderRows(work.pixels, work.origin, work.slide, work.slideX, work.first, work.end);
        }, &part, nullptr);
        if (task) SubmitThreadpoolWork(task);
        else RenderRows(pixels, origin, slide, slideX, part.first, part.end);
    }
    RenderRows(pixels, origin, slide, slideX, 0, height / workers);
    for (PTP_WORK task : tasks) {
        if (!task) continue;
        WaitForThreadpoolWorkCallbacks(task, FALSE);
        CloseThreadpoolWork(task);
    }
}

Glass::Tint Glass::TintNow() const {
    const bool win11 = m_style == kGlassWin11;
    Tint t;
    // Win11 原版用系统亚克力的灰：深色 #202020，浅色 #F3F3F3，着色浓，背景只透出一点
    t.luma = win11 ? (m_light ? 243.0f : 32.0f) : (m_light ? 252.0f : 16.0f);
    t.rgb[0] = t.rgb[1] = t.luma;
    t.rgb[2] = win11 ? t.luma : (m_light ? 255.0f : 20.0f);
    if (m_customTint) {  // 自己选的底色（m_light 已经按它的深浅定了）
        t.rgb[0] = GetRValue(m_tint);
        t.rgb[1] = GetGValue(m_tint);
        t.rgb[2] = GetBValue(m_tint);
        t.luma = ColorLuma(m_tint);
    }
    t.alpha = win11 ? (m_light ? 0.9f : 0.93f) : (m_light ? 0.36f : 0.38f);
    // 液态玻璃的透明度：默认（60%）时 k = 1；更透明时着色变淡，下面看得清文字的保底也跟着放松
    t.guard = 1;
    if (m_style == kGlassLiquid) {
        float k = (100 - std::clamp(m_transparency, 0, 100)) / static_cast<float>(100 - kDefaultGlassTransparency);
        t.alpha = std::min(0.94f, t.alpha * k);
        t.guard = std::min(1.0f, k);
    }
    // 深浅和背景不搭（浅色玻璃压在深色背景上，或者反过来）时着色加浓，保证上面的文字看得清。Win11 原版要求更严
    t.bound = win11 ? (m_light ? 0.82f * 255 : 0.2f * 255) : (m_light ? 0.72f * 255 : 0.30f * 255);
    // 自己选的底色本身就越过了这条线（比如偏亮的深色）：线跟着往外挪一点，不然下面的公式算反了
    if (m_customTint) t.bound = m_light ? std::min(t.bound, t.luma - 20) : std::max(t.bound, t.luma + 20);
    return t;
}

float Glass::BaseLuma(const Gdiplus::RectF& rect, POINT origin) const {
    Tint t = TintNow();
    if (m_blur.empty() || rect.Width <= 0 || rect.Height <= 0) return t.luma;
    const int offX = origin.x - m_area.left, offY = origin.y - m_area.top;
    float step = std::max(2.0f, std::max(rect.Width, rect.Height) / 24);
    double sum = 0;
    int n = 0;
    for (float y = rect.Y + step / 2; y < rect.Y + rect.Height; y += step) {
        for (float x = rect.X + step / 2; x < rect.X + rect.Width; x += step) {
            DWORD p = Fetch(static_cast<int>(x) + offX, static_cast<int>(y) + offY);
            float c[3] = {static_cast<float>((p >> 16) & 0xFF), static_cast<float>((p >> 8) & 0xFF),
                          static_cast<float>(p & 0xFF)};
            for (int k = 0; k < 3; ++k) c[k] += (t.rgb[k] - c[k]) * t.alpha;
            sum += 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
            ++n;
        }
    }
    return n ? static_cast<float>(sum / n) : t.luma;
}

// 面板静止时窗口里 (tx, ty) 这个像素的字和主题反过来了多少、离反过来的地方多近（SetFlip 那两张表双线性取样）
void Glass::FlipAt(int tx, int ty, float& flip, float& nearby) const {
    float fx = (tx + 0.5f) / m_flipCell - 0.5f, fy = (ty + 0.5f) / m_flipCell - 0.5f;
    fx = std::clamp(fx, 0.0f, static_cast<float>(m_flipW - 1));
    fy = std::clamp(fy, 0.0f, static_cast<float>(m_flipH - 1));
    int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
    int x1 = std::min(x0 + 1, m_flipW - 1), y1 = std::min(y0 + 1, m_flipH - 1);
    float ax = fx - x0, ay = fy - y0;
    auto sample = [&](const std::vector<float>& grid) {
        const float* r0 = &grid[static_cast<size_t>(y0) * m_flipW];
        const float* r1 = &grid[static_cast<size_t>(y1) * m_flipW];
        float top = r0[x0] + (r0[x1] - r0[x0]) * ax, bottom = r1[x0] + (r1[x1] - r1[x0]) * ax;
        return top + (bottom - top) * ay;
    };
    flip = sample(m_flip);
    nearby = sample(m_near);
}

void Glass::RenderRows(DWORD* pixels, POINT origin, int slide, int slideX, int rowBegin, int rowEnd) const {
    const int w = m_texW, h = m_texH;
    const bool win11 = m_style == kGlassWin11;
    const Tint tn = TintNow();
    const float* tint = tn.rgb;
    const float tintL = tn.luma, tintAlpha = tn.alpha, guard = tn.guard, bound = tn.bound;
    const float shadowAlpha = win11 ? (m_light ? 0.16f : 0.3f) : (m_light ? 0.22f : 0.32f);
    // Win11 原版的边框：深色时叠白，浅色时叠黑
    const float borderTo = m_light ? 0.0f : 255.0f, borderAlpha = (m_light ? 0.1f : 0.12f) / 255.0f;
    const float sheen = (m_light ? 0.115f : 0.055f) / 255.0f;
    const bool lightSettings = m_settingsSurface && m_light && !win11 && !m_customTint;
    // 字和主题反过来的地方（见 SetFlip）：浅色主题上的白字，下面压到不比 flipBound 亮（往默认的深色着色推）；
    // 深色主题上的深色字，下面提到不比它暗（往默认的浅色着色推）。两种字在这两条线上都差不多清楚（对比度 5 左右），
    // 比主题自己的保底松，玻璃少变点样；挨着反过来的地方，照主题的保底也放松到这么多（looseBound），
    // 免得一边压得很暗、一边提得很亮
    const bool flips = !m_flip.empty() && m_flipW > 0 && m_flipH > 0;
    const float flipTo[3] = {m_light ? 16.0f : 252.0f, m_light ? 16.0f : 252.0f, m_light ? 20.0f : 255.0f};
    const float flipL = m_light ? 16.5f : 252.3f, flipBound = m_light ? 110.0f : 140.0f;
    float looseBound = m_light ? 140.0f : 110.0f;
    if (m_customTint) looseBound = m_light ? std::min(looseBound, tintL - 20) : std::max(looseBound, tintL + 20);
    // 照主题的保底不能比原来更严
    looseBound = m_light ? std::min(looseBound, bound) : std::max(looseBound, bound);
    // 窗口像素 → 背景截图里的坐标
    const int offX = origin.x - m_area.left, offY = origin.y - m_area.top;

    for (int y = rowBegin; y < rowEnd; ++y) {
        DWORD* row = pixels + static_cast<size_t>(y) * w;
        int ty = y - slide;  // 面板往下挪了 slide 行，材质跟着挪，背景不动
        if (ty < 0 || ty >= h) {
            std::fill(row, row + w, 0);
            continue;
        }
        const Texel* tex = &m_texels[static_cast<size_t>(ty) * w];
        for (int x = 0; x < w; ++x) {
            int tx = x - slideX;  // 面板往右挪了 slideX 列
            if (tx < 0 || tx >= w) {
                row[x] = 0;
                continue;
            }
            const Texel& t = tex[tx];
            if (!t.cover) {
                row[x] = static_cast<DWORD>(t.shadow * shadowAlpha + 0.5f) << 24;
                continue;
            }
            float c[3];
            if (t.bevel) {
                SampleBevel(static_cast<float>(x + offX) + 0.5f, static_cast<float>(y + offY) + 0.5f, t, c);
            } else {
                DWORD p = Fetch(x + offX, y + offY);
                c[0] = static_cast<float>((p >> 16) & 0xFF);
                c[1] = static_cast<float>((p >> 8) & 0xFF);
                c[2] = static_cast<float>(p & 0xFF);
            }
            float lum = 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
            float flip = 0, nearby = 0;
            if (flips) FlipAt(tx, ty, flip, nearby);
            float b = nearby > 0 ? bound + (looseBound - bound) * nearby : bound;
            float ta = tintAlpha, lift = 0;
            if (lightSettings) {
                // 深色背景上同时提亮三个通道，少叠白色，保留色差。亮背景只需一层薄薄的白色。
                const float darkness = 1 - lum / 255.0f;
                ta = 0.25f + 0.24f * darkness;
                lift = 56.0f * darkness;
            } else if (m_light ? lum < b : lum > b) {
                ta = std::min(0.94f, std::max(ta, (b - lum) / (tintL - lum) * guard));
            }
            float light = std::min(1.0f, t.light / 255.0f + t.gloss * sheen), cover = t.cover / 255.0f;
            const float shade = t.shade / 255.0f;
            float a = cover + t.shadow * shadowAlpha / 255.0f * (1 - cover);
            const DWORD alphaByte = std::min<DWORD>(255, static_cast<DWORD>(a * 255 + 0.5f));
            DWORD out = alphaByte << 24;
            float grain = 0;
            if (win11) {  // 亚克力上一点点颗粒：按面板上的位置固定，滑动时跟着面板走
                unsigned n = static_cast<unsigned>(tx) * 374761393u + static_cast<unsigned>(ty) * 668265263u;
                n = (n ^ (n >> 13)) * 1274126177u;
                grain = static_cast<float>(static_cast<int>((n ^ (n >> 16)) & 255u) - 128) * (2.5f / 128);
                light = 0;
            }
            float alt[3] = {};
            if (flip > 0.001f) {  // 照反过来的字算一遍：先照常着色，再往另一边推到看得清
                for (int k = 0; k < 3; ++k) alt[k] = c[k] + (tint[k] - c[k]) * tintAlpha;
                float lumB = 0.299f * alt[0] + 0.587f * alt[1] + 0.114f * alt[2];
                if (m_light ? lumB > flipBound : lumB < flipBound) {
                    float g = std::min(0.94f, (flipBound - lumB) / (flipL - lumB) * guard);
                    for (int k = 0; k < 3; ++k) alt[k] += (flipTo[k] - alt[k]) * g;
                }
            }
            for (int k = 0; k < 3; ++k) {
                float col = c[k] + (tint[k] - c[k]) * ta + lift;
                if (flip > 0.001f) col += (alt[k] - col) * flip;
                col += (255 - col) * light - col * shade;
                if (win11) col += (borderTo - col) * (t.light * borderAlpha) + grain;
                col = std::clamp(col, 0.0f, 255.0f);
                const DWORD channel = std::min<DWORD>(alphaByte, static_cast<DWORD>(col * cover + 0.5f));
                out |= channel << (16 - 8 * k);
            }
            row[x] = out;
        }
    }
}

}  // namespace app
