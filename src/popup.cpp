// 迷你任务栏：液态玻璃质感的分层窗口，从屏幕底部中央弹上来。
// 未打开的固定应用按任务栏顺序排在前面，所有已打开的窗口跟在后面。
// 单击切换窗口（再点当前窗口则最小化）或启动应用，Shift+单击再开一个，中键关闭窗口，
// 右键弹出和系统任务栏差不多的菜单（开始按钮上是 Win+X 菜单），方向键 + 回车选择，Esc 或点到别处收起。直接打字筛选窗口和应用（也搜开始菜单里的所有应用）。
// 鼠标停在窗口图标上时在上方显示它的实时缩略图。
// 下面一行是音量和亮度调节条：拖动或在上面滚滚轮调节，点喇叭静音（可以在设置里分别关掉，或者竖着放在图标那一行）。
// 这一行最右边是 Wi-Fi 和蓝牙开关：点一下开关，右键弹出系统自己的网络列表、蓝牙设备列表（也可以在设置里关掉）。
// 时钟左边是系统托盘“隐藏的图标”里的程序（可以在设置里关掉、选两行小图标还是一行大图标），左键右键和在托盘里点一样，
// 右键时迷你任务栏留着。两行小图标是 2×2 一页，鼠标停在上面按左右方向键或者滚滚轮翻页；一行大图标放不下时同样滚着看。
// 任务栏藏着时短按 Win：迷你任务栏只留一行格子贴着屏幕底边弹上来，弹完再打开开始菜单，开始菜单关了一起收起。
// 时钟前面还有正在播放的媒体（封面，点了弹出上一首 / 播放暂停 / 下一首）、输入法的中英文（点一下切换）和电量，
// 都可以在设置里关掉。
// 任务栏藏着时，在设置指定的屏幕边上停一下可弹出迷你任务栏。有窗口列表的栏可以打字筛选，
// 没有点击或输入的话，鼠标移开就收起。
// 拖面板的边（不贴着屏幕的那几条）像拖窗口边框一样改变大小，双击边恢复原来的大小。
// 材质有液态玻璃和 Win11 原版（平的亚克力，细边框，高亮块是平的，字更清楚），圆角大小在设置里调。
#include "common.h"

#include <imm.h>

#include <cfloat>
#include <climits>
#include <cmath>
#include <cwchar>
#include <iomanip>
#include <optional>
#include <sstream>
#include <unordered_map>
#include <utility>

using namespace Gdiplus;

namespace app {
namespace {

constexpr wchar_t kClassName[] = L"TaskbarPopupMini";
constexpr UINT_PTR kTimerClock = 2;
constexpr UINT_PTR kTimerIme = 13;
constexpr UINT_PTR kTimerThumb = 3;  // 缩略图延迟出现 / 消失
constexpr UINT kThumbHideMs = 260;   // 给鼠标留出从图标移到缩略图的时间
constexpr size_t kMaxAppMatches = 12;
constexpr UINT WM_APP_FRAME = WM_APP + 20;  // 动画的下一帧
constexpr UINT_PTR kTimerRefocus = 4;  // 刚弹出就失去了前台：稍等一下再抢回来
constexpr UINT kRefocusDelayMs = 100;
constexpr double kRefocusMs = 500;     // 弹出后多久之内失去前台算“刚弹出”
constexpr double kShowMs = 320.0 * TP_ANIM_SCALE;
constexpr double kStartShowMs = 180.0 * TP_ANIM_SCALE;  // 任务栏藏着时短按 Win：弹得快一点，
constexpr double kStartAt = 0.7;                        // 到位（这时已经冲过头一点）就打开开始菜单
constexpr double kHideMs = 170.0 * TP_ANIM_SCALE;
constexpr double kPillMs = 160.0 * TP_ANIM_SCALE;
constexpr UINT_PTR kTimerPreview = 5;  // 预览：松开滑块后过一会儿收起
constexpr UINT kPreviewHideMs = 1200;
constexpr UINT_PTR kTimerTray = 6;     // 每隔一会儿在后台重新读一遍托盘图标，弹出时直接用
constexpr UINT kTrayRefreshMs = 15000;
constexpr UINT_PTR kTimerStart = 7;    // 开始菜单开着时：看它关了没有
constexpr UINT kStartWatchMs = 100;
constexpr DWORD kStartWaitMs = 2000;   // 补发 Win 以后等开始菜单出来的时间
constexpr int kMaxTrayRow = 8;         // 一行大图标时托盘图标最多同时显示几个，再多用滚轮或左右方向键滚着看
constexpr double kFlipMs = 180.0 * TP_ANIM_SCALE;  // 托盘图标翻页
constexpr UINT_PTR kTimerTrayMenu = 8;  // 右键了托盘图标：看系统托盘弹出的菜单关了没有
constexpr UINT kTrayWatchMs = 100;
constexpr DWORD kTrayIdleMs = 400;      // 点完以后等程序的菜单出来的时间
constexpr DWORD kTrayBusyMaxMs = 5000;  // 在系统托盘里找、点最多等这么久
constexpr DWORD kTrayDragHoldMs = 200;
constexpr UINT_PTR kTimerEdge = 9;      // 鼠标停在屏幕边上弹出：看鼠标在不在边上
constexpr UINT kEdgeWatchMs = 80;
constexpr DWORD kEdgeDwellMs = 350;     // 在边上停这么久才弹
constexpr UINT_PTR kTimerHoverLeave = 10;  // 鼠标停在边上弹出的：看鼠标走开了没有
constexpr UINT kHoverWatchMs = 100;
constexpr double kMediaMs = 240.0 * TP_ANIM_SCALE;  // 点封面弹出 / 收起媒体按钮
constexpr UINT_PTR kTimerMediaClose = 11;           // 鼠标离开封面一会儿后收起媒体按钮
constexpr UINT kMediaCloseMs = 600;
constexpr UINT_PTR kTimerLive = 12;               // 定时刷新玻璃后面的背景（和设置窗口一样实时变）
constexpr UINT WM_APP_SHOT = WM_APP + 21;         // 后台截好背景了
constexpr double kExcludeSettleMs = 50;           // 打开“截图时排除本窗口”以后等这么久再截
constexpr int kStillTicks = 12;                   // 静止时取样间隔逐步变长
constexpr DWORD kHoverLeaveMs = 600;    // 走开这么久就收起

enum class Anim { None, Showing, Hiding };

// 玻璃上的配色：深色玻璃配白字，浅色玻璃配深色字
struct Palette {
    Color text, subtle, separator, pillTop, pillBottom, pillRim, running, accent, textShadow;
    Color track, thumb, thumbRim;  // 调节条的槽、滑块、滑块描边
};

const Palette kDark = {Color(240, 255, 255, 255), Color(165, 255, 255, 255), Color(55, 255, 255, 255),
                       Color(62, 255, 255, 255),  Color(22, 255, 255, 255),  Color(120, 255, 255, 255),
                       Color(190, 255, 255, 255), Color(255, 96, 205, 255),  Color(90, 0, 0, 0),
                       Color(80, 255, 255, 255),  Color(255, 58, 58, 62),    Color(80, 255, 255, 255)};
const Palette kLight = {Color(235, 18, 18, 22), Color(165, 18, 18, 22),    Color(45, 0, 0, 0),
                        Color(34, 0, 0, 0),     Color(16, 0, 0, 0),        Color(230, 255, 255, 255),
                        Color(150, 20, 20, 24), Color(255, 0, 95, 184),    Color(120, 255, 255, 255),
                        Color(55, 0, 0, 0),     Color(255, 255, 255, 255), Color(50, 0, 0, 0)};
// Win11 原版：底色浓，字不透明、不加阴影，次要的字也深一些
const Palette kWin11Dark = {Color(255, 255, 255, 255), Color(205, 255, 255, 255), Color(45, 255, 255, 255),
                            Color(28, 255, 255, 255),  Color(14, 255, 255, 255),  Color(60, 255, 255, 255),
                            Color(200, 255, 255, 255), Color(255, 96, 205, 255),  Color(0, 0, 0, 0),
                            Color(90, 255, 255, 255),  Color(255, 69, 69, 69),    Color(70, 255, 255, 255)};
const Palette kWin11Light = {Color(255, 26, 26, 26),   Color(195, 26, 26, 26),    Color(40, 0, 0, 0),
                             Color(26, 0, 0, 0),       Color(10, 0, 0, 0),        Color(200, 255, 255, 255),
                             Color(150, 26, 26, 26),   Color(255, 0, 95, 184),    Color(0, 0, 0, 0),
                             Color(70, 0, 0, 0),       Color(255, 255, 255, 255), Color(45, 0, 0, 0)};

// 一个格子：打开的窗口、同一应用的窗口堆叠，或者没有打开窗口的固定应用。
struct Tile {
    std::wstring title;
    std::shared_ptr<Bitmap> icon;
    HWND hwnd = nullptr;  // 没运行的固定应用为 nullptr
    bool active = false;
    // 属于某个固定应用时才有
    std::wstring launch;
    std::wstring pinName;
    std::shared_ptr<Bitmap> pinIcon;
    std::wstring search;  // 打字筛选时比较的小写文字：标题、应用名、程序文件名
    int pinOrder = -1;    // 在系统固定列表中的顺序，关掉最后一个窗口时用来归位
    std::wstring appKey;
    std::vector<HWND> windows;  // 堆叠才有，按窗口顺序保存；hwnd 指向代表窗口
    int score = 0;
    bool local = false;
    mutable std::vector<SearchIndex> searchIndex;

    const std::wstring& UsageKey() const { return launch.empty() ? appKey : launch; }

    bool ContainsWindow(HWND h) const {
        return hwnd == h || std::find(windows.begin(), windows.end(), h) != windows.end();
    }
};

// 以下尺寸都是物理像素，按目标显示器的缩放比例计算
struct Layout {
    float margin, pad, tile, gap, titleH, sep, clockW, emptyW, radius, rowGap, sliderH, minPanelW;
    float panelW, panelH, itemsX, itemsW, tilesX, clockX, tileY, sliderY;
    float trayX, trayW, cellW, cellH;  // 托盘：堆叠时 2×2 一组的小格子，横排时一行和窗口格子一样高
    float bottomGap;                   // 面板底边离屏幕底边（或者露着的任务栏）多远
    float panelX, panelY;              // 面板在窗口里的位置
    float radioW, radioH, radioGap;    // Wi-Fi 和蓝牙按钮的大小、间隔
    // 竖排（弹在屏幕左右两边）时：一列格子的左边、各段的顶边。这时 itemsW、trayW 是竖着的长度，
    // 窗口在面板里侧多留 bubbleW 宽，放显示标题的小牌子
    float colX, itemsY, tilesY, trayY, clockY, clockH, bubbleW;
    // 时钟前面的几样：媒体（封面）、输入法、电量，这次没有的长度为 0。横排时 X 是左边、W 是宽，竖排时 Y 是顶边、H 是高
    float mediaX, mediaW, imeX, imeW, battX, battW;
    float mediaY, mediaH, imeY, imeH, battY, battH;
    // 横排、有调节条那一行时，媒体占格子和调节条两行（调节条让出这一列），Wi-Fi 蓝牙放得下就放到媒体另一边
    // （窗口格子不在的那一边）的下面
    bool mediaTall, radiosOther;
    // 各模块（Module）沿排列方向的起点和长度（放大缩小以后的），这次没有的长度为 0
    float modPos[kModuleCount], modLen[kModuleCount];
    // 各模块的大小（倍数）和它的中线（横排是 y，竖排是 x）。除了开始按钮和窗口格子，模块里的东西都按原大小排，
    // 画的时候放大 modK 倍再挪 modT：画出来的位置 = 原来的位置 × modK + modT，见 ModToActual
    float modK[kModuleCount], modC[kModuleCount];
    PointF modT[kModuleCount];
    // 自由布局时放模块的那块区域的左上角（面板里去掉边距、横排时再去掉标题那一行）
    float freeX, freeY;
    // 窗口格子（和开始按钮）放大缩小以后的边长、间隔；它们直接按这个排，不用放大。tilesLen：格子实际占的长度
    // （格子那一段比它长时格子在中间）
    float wTile, wGap, tilesLen;
    // 横排：图标那一行的中线（y）和高；竖排：那一列的中线（x）和宽。最大的模块有多大，这一行（列）就多高（宽）
    float rowC, rowH;
    // 要画的分隔线：在这些位置前面半个间隔处，长度跟着两边大的那个模块
    float sepAt[kModuleCount], sepK[kModuleCount];
    int sepCount;
    float topGap;  // 横排、不显示标题行时面板上方给显示名字的小牌子留的地方
};

// 调节条：0 是音量，1 是亮度。三种样子：横排时在下面那一行横着；侧边时在最下面竖着（细槽加圆片）；
// 横排时设成竖着的放在图标那一行，是一根和格子一样高的胖竖条（pill），从下往上填满，图标在底下
struct Slider {
    RectF icon;      // 图标（喇叭可以点）：横着时在左边，竖着时在下边
    float a0, a1;    // 槽的两端：a0 是 0%，a1 是 100%（横着是 x，竖着是 y，下边是 0%）
    float c;         // 槽的中线（横着是 y，竖着是 x）
    bool vertical = false;
    bool pill = false;     // 放在图标那一行的单独模块（按模块原大小排，画的时候和模块一起放大缩小）
    bool capsule = false;  // 胶囊样式（不是细槽加圆滑块），见 MakeCapsule
    RectF box;             // 胶囊整根的位置
};

// 鼠标下的调节条部件
enum Control { kNone, kVolumeIcon, kVolumeTrack, kBrightIcon, kBrightTrack };

int SliderOf(int control) { return control == kVolumeIcon || control == kVolumeTrack ? 0 : 1; }

// 两条迷你任务栏：0 = 主的（弹在设置的那条边上；底部和侧边一起时是底部那条），1 = 另一条（底部和侧边一起时侧边那条，
// 或者快捷键单独呼出的另一条边上的）。下面这些 s_ 变量都是“现在载入的那一条”的，换着用时整个换（见 InPanel），
// 只有 s_cur、s_panelHwnd 和标了“两条共用”的几个不换
int s_cur = 0;
constexpr int kPanelSlots[] = {0, 1, 2};
HWND s_panelHwnd[kPopupPanelCount] = {};
HWND s_statusTimerWindow = nullptr;  // 所有打开的栏共用一次系统状态轮询

HWND s_hwnd = nullptr;
bool s_multiBar = false;   // 这次弹出时设了多条边（开始按钮、窗口格子才能放到另一条上）
int s_placed = kEdgeBottom;  // 打开时的整组位置，独立呼出其它边时沿用
UINT s_frameSeq = 0;       // 上一帧画完时的 s_vblankSeq（两条一起放动画时一次屏幕刷新只等一次）
std::vector<Tile> s_items;     // 现在显示的格子（打字筛选后的）
std::vector<Tile> s_allItems;  // 每个窗口单独保留，筛选和关窗口后再从这里生成堆叠
std::wstring s_filter;         // 打的字
bool s_appsPending = false;    // 当前面板有等待交互结束的搜索结果
float s_lockedItemsW = 0;      // 筛选期间格子区宽度不变（面板不跟着变窄变宽）；0 = 没锁
float s_tileGrow = 1;          // 格子那段有空时格子放大补位的倍数，见 FitTiles
float s_holderRoom = 0;        // 拖过长度时给媒体多留的长度（拖的长度不算媒体），见 FitTiles
bool s_keyNav = false;         // 最近是用键盘选的（选中项也显示缩略图）
bool s_menuOpen = false;
POINT s_lastMouse = {INT_MIN, INT_MIN};  // 上一次 WM_MOUSEMOVE 的位置：窗口出现、移动时系统会补发一条位置没变的
std::vector<HWND> s_thumbWant;  // 当前格子请求预览的窗口，按组内顺序排列
int s_thumbIdx = -1;
HWND s_prevForeground = nullptr;
HWND s_keepPrevForeground = nullptr;  // 换到下一块屏幕重新弹出：收起时前台换了，还用原来的
RECT s_bounds = {};  // 弹窗摆放的范围：任务栏露着时是工作区，藏起来时是整块屏幕
int s_trayRowMax = 2;  // 沿栏的方向最多显示几列（竖排时是行数），堆叠时每列两个
float s_scale = 1.0f;
float s_monitorScale = 1.0f;
bool s_dpiPending = false;
Layout s_L = {};
int s_width = 0, s_height = 0;
POINT s_pos = {};   // 窗口在屏幕上的位置
int s_first = 0;    // 横向滚动：第一个可见的格子序号
int s_visible = 0;  // 一屏能放下几个
int s_hover = -1;   // 鼠标下的格子：-1 无，0 开始按钮，i+1 第 i 个格子
int s_sel = 0;      // 选中的格子（键盘焦点），编号同上
bool s_open = false;
bool s_preview = false;      // 设置窗口里调大小时的预览：不抢前台、鼠标点不到，过一会儿自己收起
int s_previewPercent = 100;  // 预览用的大小，百分比
int s_previewAlign = kAlignSystem;  // 预览用的对齐，见 PopupAlign
int s_previewEdge = kEdgeBottom;    // 预览用的边，见 PopupEdge
PopupLook s_previewLook;            // 预览用的外观，见 Popup_PreviewLook
PopupLook s_look;                   // 这次的外观（弹出时按设置或预览定下来）
int s_edge = kEdgeBottom;           // 这次弹在哪条边（弹出时按设置定下来）
int s_align = kAlignSystem;         // 这次在底边时怎么对齐（弹出时按设置定下来）
int s_offset = 500;                 // 自定义位置时面板中心在边上的千分之几处
double s_shownAt = 0;      // 这次弹出的时间
ULONGLONG s_shownTick = 0;  // 和鼠标点击消息的时间比较

struct PanelMetrics {
    double started = -1;
    double firstFrameMs = -1;
    double elapsedMs = -1;
    ULONGLONG pixels = 0;
    unsigned captures = 0;
    int edge = kEdgeBottom;
} s_metrics;
double s_lastSearchMs = -1;  // 只记最近一次按键筛选的处理时间，不记内容。各栏共用。

const wchar_t* PanelName(int edge) {
    static const wchar_t* const names[] = {L"底栏", L"左栏", L"右栏"};
    return names[ModuleSideOf(edge)];
}

void NotePanel(const wchar_t* activity) {
    if (!s_preview) DiagnosticNote(std::wstring(PanelName(s_edge)) + L" " + activity);
}

void FinishPanelMetrics(const wchar_t* reason) {
    if (s_preview || s_metrics.started < 0 || s_metrics.elapsedMs >= 0) return;
    s_metrics.elapsedMs = NowMs() - s_metrics.started;
    NotePanel(reason);
    Log(L"%ls采样：首帧 %.1f 毫秒，打开 %.1f 毫秒，后台截图 %u 次、%llu 像素",
        PanelName(s_metrics.edge), s_metrics.firstFrameMs, s_metrics.elapsedMs, s_metrics.captures, s_metrics.pixels);
}

// 编辑模式使用一份草稿，三条栏同时打开时共用撤销历史。
struct EditLayout {
    ModuleSet modules[kSideCount];
    std::wstring saved[kSideCount];
    SideBarPlacement bars[kSideCount];
    std::vector<ScreenPlace> screens = g_settings.screens;
    int scale = g_settings.popupScale;
    int iconGap = g_settings.iconGap;
    int trayStyle = g_settings.trayStyle;

    EditLayout() {
        std::copy_n(g_settings.modules, kSideCount, modules);
        std::copy_n(g_settings.savedLayout, kSideCount, saved);
        bars[kSideBottom] = {g_settings.popupAlign, g_settings.popupOffset, g_settings.popupLength};
        std::copy_n(g_settings.sideBar, kSideCount - 1, bars + kSideLeft);
    }

    void Commit() const {
        std::copy_n(modules, kSideCount, g_settings.modules);
        std::copy_n(saved, kSideCount, g_settings.savedLayout);
        g_settings.popupAlign = bars[kSideBottom].align;
        g_settings.popupOffset = bars[kSideBottom].offset;
        g_settings.popupLength = bars[kSideBottom].length;
        for (int side = kSideLeft; side < kSideCount; ++side) {
            SideBarPlacement& bar = g_settings.sideBar[side - kSideLeft];
            bar.align = bars[side].align;
            bar.offset = bars[side].offset;
            bar.length = bars[side].length;
        }
        g_settings.screens = screens;
        g_settings.popupScale = scale;
        g_settings.iconGap = iconGap;
        g_settings.trayStyle = trayStyle;
    }
};

struct EditSession {
    EditLayout draft;
    std::optional<EditLayout> beforeAction;
    int actionPanel = -1;
    std::vector<EditLayout> undo;
};
std::optional<EditSession> s_editSession;
bool s_ignoreLeftUp = false;  // 拖动取消后，松开左键不触发普通点击

bool s_editing = false;
enum ResizeEdge { kResizeLeft = 1, kResizeTop = 2, kResizeRight = 4, kResizeBottom = 8 };
int s_resize = 0;          // 正在拖的边（ResizeEdge 组合），0 = 没在拖
int s_resizeFrom = 100;    // 开始拖时的大小（百分比）和长度（千分之几）
int s_resizeLenFrom = 0;
float s_resizeDist = 1;    // 开始拖时鼠标离固定的那条屏幕边多远（改大小用）
float s_resizeLen = 0;     // 开始拖时面板的长度，像素（改长度用）
POINT s_resizeAt = {};     // 开始拖时鼠标在屏幕上的位置
bool s_resizePinned = false;  // 开始拖时自定义位置的面板顶着屏幕的一头（另一头不跟着动）
// 自由布局里居中（或自定义位置）时拖改长度的边：只动拖的那一头，另一头钉在屏幕上这里（窗口的边，没钉：LONG_MIN）
LONG s_resizeFixed = LONG_MIN;
bool s_resizeFixedLow = false;  // 钉住的是左（上）头
float s_resizeExtra = 0;        // 窗口比自由布局区域长出来的像素（边距）
DWORD s_edgeClickAt = 0;   // 上一次在边上（或者挪面板的地方）按下的时间和位置：双击恢复
POINT s_edgeClickPt = {};
// 编辑模式里鼠标下、正在拖的东西：模块（Module）、调节条、Wi-Fi 蓝牙按钮，或者边、别的地方（挪面板）、
// 模块角上改大小的圆点（kPartHandle + 模块）。kPartLevels：下面那一行（侧边时最下面那块）的调节条
enum EditPart {
    kPartNone = -1, kPartLevels = kModuleCount, kPartRadios, kPartScaleEdge, kPartLengthEdge, kPartPanel,
    kPartGap,  // 两个窗口格子之间的缝：拖它改图标间距
    kPartHandle = 100
};
bool IsHandlePart(int part) { return part >= kPartHandle && part < kPartHandle + kFreeItems; }
int s_editHover = kPartNone;
int s_hoverModule = -1;        // 鼠标下的模块（窗口格子那一段也算），它角上显示改大小的圆点
int s_scaleModule = -1;        // 正在拖圆点改大小的模块（自由布局时也可以是调节条那一行、Wi-Fi 蓝牙）
int s_hoverGap = -1;           // 鼠标下的格子之间的缝（缝前面那个格子的序号）
int s_gapDrag = -1;            // 正在拖着改图标间距的缝
int s_gapFromValue = 0;        // 开始拖缝时的图标间距
POINT s_gapAt = {};            // 开始拖缝时鼠标在屏幕上的位置
bool s_wheelGap = false;       // 刚在缝上用滚轮改了间距：鼠标离开之前标题上显示间距
int s_scaleFromPercent = 100;  // 开始拖时设置里的大小
float s_scaleFromK = 1;        // 开始拖时画着的大小（倍数）
PointF s_scaleAnchor, s_scaleDiag;  // 开始拖时模块对角（不动的那个角）和到圆点的那条对角线（屏幕坐标）
int s_wheelScaled = -1;        // 刚用滚轮改了大小的模块：鼠标离开它之前标题上显示大小
enum class DropState { None, Ready, Duplicate, NoRoom };
int s_moveModule = kPartNone;  // 正在拖着换位置的模块
bool s_moveOut = false;        // 鼠标已经在原栏外
int s_movePeer = -1;
DropState s_dropTarget = DropState::None;  // 另一栏拖过来的模块能否放下
bool s_movePanel = false;      // 正在拖面板挪位置
POINT s_moveAt = {};           // 开始拖时鼠标在屏幕上的位置
POINT s_moveCur = {};          // 拖模块时鼠标现在在屏幕上的位置（拖着的模块跟着它画）
float s_moveStartPos = 0;      // 开始拖时那个模块沿排列方向的起点
POINT s_movePress = {};        // 按下鼠标的地方（按顺序排时挪出几像素才换成自由布局）
// 自由布局里拖模块：开始拖时它的框、松开会落在哪（w 为 0：没地方放）、对齐到的参考线（区域里的位置，-1 没有）
FreeBox s_moveBox0, s_moveLand;
RectF s_dropMarks[2];  // 音量和亮度一起拖时，目标栏可能有两个落点
bool s_hideAlone = false;  // 这次收起不带上另一条（快捷键只收这一条）
float s_guideX = -1, s_guideY = -1;
bool s_moveNoRoom = false;  // 想放的地方叠到了别的上面，又没有别的空位（只能回原处）
// 自由布局里拖圆点改框的长宽：开始拖时的框和鼠标位置
FreeBox s_scaleBox0;
POINT s_scaleAt = {};
// 自由布局里拖边改区域大小：开始拖时的区域大小和各个框
struct FreeSnap {
    float w = 0, h = 0;
    FreeBox box[kFreeItems];
};
FreeSnap s_freeFrom;
bool s_wheelPanel = false;  // 刚在面板空白处用滚轮改了大小：鼠标离开之前标题上显示大小
int s_editWheelRest = 0;    // Ctrl+滚轮和普通滚轮分别积累高精度滚轮的余量
std::wstring s_editNote;    // 标题上的临时消息，鼠标挪到别的东西上就不显示了
// 编辑模式里换了顺序、显示隐藏了模块：各模块从原来画的地方滑到新位置。s_modFrom 是开始滑时还差的那段
PointF s_modFrom[kModuleCount];
double s_modStart = 0;
constexpr double kModuleSlideMs = 200.0 * TP_ANIM_SCALE;
// 模块变大小（拖圆点、滚轮、恢复、刚显示出来）：从 s_scaleFrom 慢慢变到设置里的大小，别的模块跟着让开
float s_scaleFrom[kModuleCount] = {1, 1, 1, 1, 1, 1, 1, 1, 1};
double s_scaleStart = -1e9;
constexpr double kModuleScaleMs = 220.0 * TP_ANIM_SCALE;
// 图标间距变了（拖缝、滚轮、双击恢复）：从 s_gapFrom 像素慢慢变到设置里的
float s_gapFrom = 0;
double s_gapStart = -1e9;
POINT s_moveFromPos = {};      // 开始拖面板时窗口的位置、对齐和自定义位置
int s_moveFromAlign = kAlignSystem, s_moveFromOffset = 500;
// 编辑模式里正拖着东西：边、面板、模块、改大小的圆点、格子之间的缝
bool EditDragging() { return s_resize || s_movePanel || s_moveModule != kPartNone || s_scaleModule >= 0 || s_gapDrag >= 0; }
EditLayout* EditingLayout() { return s_editing && s_editSession ? &s_editSession->draft : nullptr; }
int LayoutScale() {
    const auto* draft = EditingLayout();
    return draft ? draft->scale : g_settings.popupScale;
}
bool s_refocused = false;  // 这次弹出后已经抢回过一次前台
Anim s_anim = Anim::None;
double s_animStart = 0;
float s_lastSlide = 0;  // 最近一帧的位置和透明度：弹出到一半就收起时从这里接着走
BYTE s_lastAlpha = 255;
float s_hideFromSlide = 0;
BYTE s_hideFromAlpha = 255;
bool s_framePosted = false;
std::unique_ptr<FontFamily> s_fontFamily;  // 两条共用

// 音量和亮度
bool s_sliderOn[2] = {true, true};  // 这次弹出显不显示音量、亮度调节条（弹出时按设置定下来）
bool s_sliderPill[2] = {};          // 胶囊样式：横排时单独放在图标那一行，侧边时在最下面那块里
Slider s_sliders[2];
HMONITOR s_monitor = nullptr;  // 弹窗所在的屏幕，亮度调的是它
HMONITOR s_forceMonitor = nullptr;  // 不为空：这次弹在这块屏幕上（快捷键“在下一块屏幕弹出”）
bool s_hasVolume = false;      // 有没有可用的播放设备
float s_volume = 0;
bool s_muted = false;
int s_brightness = -1;  // 0~100；-1 = 这块屏不支持；-2 = 还在读
std::vector<std::pair<HMONITOR, int>> s_knownBrightness;  // 读到过的亮度，下次弹出时先显示它（两条共用）
bool s_brightnessEdited = false;  // 这次弹出后调过亮度：之后才到的查询结果是旧值，不用
int s_hoverControl = kNone;
int s_drag = kNone;  // 正在拖的槽
int s_wheelRest = 0;  // 触控板、高精度滚轮一次只给零点几格，攒够一格再动

// 托盘里隐藏的图标（弹出时按设置定下来）
std::vector<TrayApp> s_tray;
int s_trayFirst = 0;           // 一行大图标放不下时：第一个显示的是第几个
int s_trayStyle = kTrayStacked;
int s_hoverTray = -1;          // 鼠标下的托盘格子
bool s_overTray = false;       // 鼠标在托盘图标那块上（堆叠时没放图标的空格也算）
int s_trayPage = 0;            // 堆叠时显示第几页（一页 2×2 四个）
int s_flipFrom = -1;           // 翻页动画：从哪一页滑走，-1 = 没在翻
int s_flipDir = 1;
double s_flipStart = 0;
bool s_trayMode = false;       // 右键了托盘图标：系统托盘里程序自己的菜单开着（或者正在弹），迷你任务栏不收起
DWORD s_trayModeAt = 0;
DWORD s_trayIdleAt = 0;        // 点完了、看不到菜单的时间；0 = 还在点或者菜单开着
int s_trayHot = -1;            // 右键的那一格，菜单开着时一直亮着
bool s_trayRefocused = false;  // 菜单关了以后已经试过把前台拿回来
enum class IconPressPhase { Pressed, Dragging, Cancelled };
struct IconPress {
    int index = -1;
    POINT origin{};
    DWORD time = 0;
    int distance = 0;
    IconPressPhase phase = IconPressPhase::Pressed;
    bool outside = false;
    bool hasDragImage = false;
    HWND window = nullptr;
    int target = -1;
    int zone = -1;
    HMONITOR destination = nullptr;
    std::wstring launch{};  // 没有窗口的应用按启动目标识别，避免异步排序后点到别的应用

    bool IsTile() const { return window || !launch.empty(); }
    bool SameTile() const {
        if (index < 0 || index >= static_cast<int>(s_items.size())) return false;
        const Tile& item = s_items[index];
        return window ? item.hwnd == window : !item.hwnd && item.launch == launch;
    }
};
IconPress s_iconPress;

// Wi-Fi 和蓝牙开关（弹出时按设置定下来；这台电脑上没有的不显示）
int s_radioCount = 0;              // 这次显示几个按钮
int s_radioIds[kRadioCount] = {};  // 第 k 个按钮是哪个开关（RadioId）
RectF s_radioRects[kRadioCount];
RadioInfo s_radio[kRadioCount];    // 最近读到的样子
int s_hoverRadio = -1;             // 鼠标下的按钮（第几个）
int s_radioFailed = 0;             // 切换失败的开关（1 << RadioId）：鼠标离开那个按钮之前标题一直说失败了
int s_radioPolls = 0;              // 弹出以后为了等 Wi-Fi 连上网络又读了几遍

// 媒体按钮、输入法、电量。媒体按钮的编号就是 MediaCommand
enum Extra { kExtraNone = -1, kExtraIme = 3, kExtraBattery, kExtraCover };
bool s_showMedia = false;  // 这次弹出有没有这几样（弹出时定下来）
bool s_showIme = false;
bool s_showBattery = false;
bool s_mediaOpen = false;  // 点了封面，上一首、播放 / 暂停、下一首弹出来了（每次弹出都先收着，只有封面）
float s_mediaFrom = 0;     // 弹出 / 收起动画开始时的进度
double s_mediaStart = 0;
bool s_mediaLeaving = false;  // 按钮弹出着、鼠标离开了封面：等 kTimerMediaClose 收起
MediaInfo s_media;
ImeInfo s_ime;
BatteryInfo s_battery;
std::wstring s_clockPainted;  // 上次内容图层实际显示的时钟文字
std::shared_ptr<Bitmap> s_coverFrom;  // 缩好的封面是从哪张来的
std::unique_ptr<Bitmap> s_coverScaled;  // 按这次的缩放缩好的封面，画的时候不用再缩
float s_drawK = 1;  // 正在画的模块放大了几倍（封面按画出来的大小缩，免得再放大一次变糊）
int s_hoverExtra = kExtraNone;

// 鼠标停在屏幕边上弹出
DWORD s_edgeSince = 0;     // 鼠标从什么时候起停在边上，0 = 不在
bool s_edgeArmed = true;   // 弹过一次以后要先离开那条边才会再弹
bool s_hoverOpen = false;  // 鼠标停在边上弹出后还没操作过，鼠标走开就收起
DWORD s_hoverAwayAt = 0;   // 鼠标走开的时间，0 = 还在上面

// 任务栏藏着时短按 Win：迷你任务栏弹完再打开开始菜单，开始菜单开着时它一直在
bool s_compact = false;       // 这次弹出只有一行格子、贴着屏幕底边，给开始菜单让地方
bool s_startPending = false;  // 弹出动画放完就打开开始菜单
bool s_followStart = false;   // 多屏时先打开开始菜单，等系统选定显示器
bool s_startMode = false;     // 开始菜单打开了（或者正在打开），迷你任务栏跟着它收起
bool s_startSeen = false;     // 开始菜单到过前台
std::wstring s_startTyped;    // 开始菜单出来之前打的字（回车记成 \r），出来以后补发给它
DWORD s_startAt = 0;          // 补发 Win 的时间
double s_startClosedAt = -1e9;  // 开始菜单开着时点到迷你任务栏上（开始菜单自己关了）的时间

// 玻璃和画布
Glass s_glass;
std::vector<DWORD> s_base;  // 静止时的阴影 + 玻璃，悬停、时钟等重绘直接复用
bool s_baseValid = false;
HDC s_canvasDC = nullptr;
HBITMAP s_canvas = nullptr;
HGDIOBJ s_canvasOld = nullptr;
DWORD* s_bits = nullptr;
int s_canvasW = 0, s_canvasH = 0;

// 高亮块：从一个格子滑到另一个格子
int s_pillIndex = -1;
PointF s_pillAt, s_pillFrom, s_pillTo;  // 高亮块左上角（自由布局时开始按钮和窗口格子不一定在一行，两个方向都滑）
double s_pillStart = 0;

float Px(float dip) { return dip * s_scale; }

// 显示器的缩放比例再乘上设置里的迷你任务栏大小
float ScaleForDpi(float monitorScale) {
    return monitorScale * (s_preview ? s_previewPercent : LayoutScale()) / 100.0f;
}

float PopupScale(HMONITOR monitor) { return ScaleForDpi(MonitorScale(monitor)); }

bool Win11Style() { return s_glass.Style() == kGlassWin11; }

// ---- 液态玻璃上字的深浅跟着底下变 ----
// 标题行、每个模块、每个窗口格子、每根调节条各算一块，看它底下的玻璃（只着色、不加保底）有多亮：和主题的深浅
// 明显相反就换成另一套配色（亮的地方深色字，暗的地方白字），玻璃的保底也照新的字色往另一边推（Glass::SetFlip）
struct ToneRegion {
    RectF rect;  // 窗口里的位置（面板静止时）
    bool light;  // 用浅色玻璃那套配色（深色字）
};
std::vector<ToneRegion> s_tones;  // 空的 = 都照主题（Win11 原版、还没算）
unsigned s_toneVersion = 0;       // 算的时候玻璃的 Version()
RECT s_toneAt = {};               // 算的时候窗口的位置和大小（挪了面板、背景没重新截时也要重新算）
float s_toneCell = 0;
bool s_toneGridLight = false;
int s_toneLight = -1;             // 正在画的这块：-1 = 照主题，0 = 深色配色，1 = 浅色配色（两条共用，只在画的时候设）

// 正在画的这块用不用浅色玻璃那套配色
bool ToneLight() { return s_toneLight >= 0 ? s_toneLight != 0 : s_glass.Light(); }

// rect 这块用哪套配色：和它重叠最多的那块；都不重叠时离它中心最近的那块
int ToneAt(const RectF& r) {
    int best = -1;
    float bestArea = 0, bestDist = 1e30f;
    PointF c(r.X + r.Width / 2, r.Y + r.Height / 2);
    for (size_t i = 0; i < s_tones.size(); ++i) {
        const RectF& t = s_tones[i].rect;
        RectF both;
        float area = RectF::Intersect(both, r, t) ? both.Width * both.Height : 0;
        if (area > bestArea) {
            bestArea = area;
            best = static_cast<int>(i);
        } else if (bestArea <= 0) {
            float dx = std::max({t.X - c.X, 0.0f, c.X - (t.X + t.Width)});
            float dy = std::max({t.Y - c.Y, 0.0f, c.Y - (t.Y + t.Height)});
            if (dx * dx + dy * dy < bestDist) {
                bestDist = dx * dx + dy * dy;
                best = static_cast<int>(i);
            }
        }
    }
    return best < 0 ? -1 : s_tones[best].light ? 1 : 0;
}

// 在这一段里画的东西用 rect 那块的配色（light 给 -1 = 照主题）
struct Tone {
    int saved;
    explicit Tone(int light) : saved(s_toneLight) { s_toneLight = light; }
    explicit Tone(const RectF& r) : saved(s_toneLight) { s_toneLight = ToneAt(r); }
    ~Tone() { s_toneLight = saved; }
    Tone(const Tone&) = delete;
    Tone& operator=(const Tone&) = delete;
};

// 强调色：自己选的，或者系统的
Color LookAccent() {
    if (!s_look.customAccent) return SystemAccent(ToneLight());
    return Color(255, GetRValue(s_look.accent), GetGValue(s_look.accent), GetBValue(s_look.accent));
}

// 只在打开或图标到达时采样，避开透明背景和灰色图案。
void UpdateIconAccent() {
    if (!g_settings.extra.dynamicAccent || g_settings.customAccent) return;
    for (const auto& item : s_allItems) {
        if (!item.active || !item.icon) continue;
        auto& icon = *item.icon;
        const UINT w = icon.GetWidth(), h = icon.GetHeight();
        int best = 30;
        for (UINT y = 0; y < h; y += std::max(1u,h/10)) {
            for (UINT x = 0; x < w; x += std::max(1u,w/10)) {
                Color c;
                if (icon.GetPixel(x,y,&c) != Ok || c.GetA() < 160) continue;
                const int r = c.GetR(), g = c.GetG(), b = c.GetB();
                const int score = std::max({r,g,b}) - std::min({r,g,b});
                if (score <= best) continue;
                best = score;
                auto contrast = [](int v) { return s_look.light ? v * 3 / 4 : 55 + v * 200 / 255; };
                s_look.accent = RGB(contrast(r),contrast(g),contrast(b));
                s_look.customAccent = true;
            }
        }
        break;
    }
}

// 按值返回：一次画的东西里有几块配色不一样，不能共用一份
Palette Colors() {
    Palette pal;
    bool light = ToneLight();
    if (Win11Style()) pal = light ? kWin11Light : kWin11Dark;
    else pal = light ? kLight : kDark;
    pal.accent = LookAccent();
    return pal;
}

// 强调色底上的字、图标：浅的强调色上用深色，深的上用白色
Color OnAccent() {
    Color a = LookAccent();
    return ColorLuma(RGB(a.GetR(), a.GetG(), a.GetB())) > 150 ? Color(235, 0, 0, 0) : Color(255, 255, 255, 255);
}

// 圆角按实际边取，独立呼出和整组呼出用同一份。
int PopupRadius() { return s_edge == kEdgeBottom ? s_look.radius : s_look.sideBar[s_edge - kEdgeLeft].radius; }

// 横排、不显示标题行：名字显示在面板上方的小牌子里
bool BubbleTitle() { return s_edge == kEdgeBottom && !s_compact && !s_look.showTitle; }

// 弹在屏幕左右两边：竖着排，从侧边滑出来
bool Vertical() { return s_edge != kEdgeBottom; }
// 设置预览和 F2 编辑各用自己的草稿，平时读已保存的模块。
ModuleSet& Mods() {
    int side = ModuleSideOf(s_edge);
    if (s_preview) return s_look.modules[side];
    if (auto* draft = EditingLayout()) return draft->modules[side];
    return g_settings.modules[side];
}
// 这次按自由布局摆（开始菜单上那一行总是按顺序排）
bool FreeLayout() { return Mods().free && !s_compact; }

// 开始按钮、窗口格子能不能隐藏：底部和侧边一起弹出、又是自由布局时（放到另一条上）。别的时候总是显示
bool CanHideApps() { return s_multiBar && FreeLayout(); }
bool StartShown() { return !CanHideApps() || Mods().start; }
bool WindowsShown() { return !CanHideApps() || Mods().windows; }

// 自由布局的框按换成自由布局时的图标大小算（见 ModuleSet::freeScale），按顺序排时按现在的图标大小
int LayoutIconSize() { return FreeLayout() && Mods().freeScale > 0 ? Mods().freeScale : s_look.iconSize; }

// 格子里的图标画多大（格子边长的一半再乘这个）：自由布局里改图标大小只改图标，格子、面板不变
float GlyphK() { return FreeLayout() ? std::clamp(static_cast<float>(s_look.iconSize) / LayoutIconSize(), 0.5f, 1.9f) : 1.0f; }

// 读图标用的大小（像素）：格子边长的三分之二，图标大小、窗口格子调大了也清楚
int IconPx() {
    const ModuleSet& mods = Mods();
    float k = std::max(1.0f, mods.scale[kModWindows] / 100.0f);
    if (FreeLayout()) {  // 自由布局：窗口格子按框的粗细（不超过长度）定大小
        const FreeBox& b = mods.box[kModWindows];
        k = std::max(1.0f, std::min(b.w, b.h) / 48);
    }
    return static_cast<int>(std::lround(Px(32.0f * s_look.iconSize / 100 * k)));
}

// 面板贴着的那条屏幕边有多长（横排是宽，竖排是高）
float ScreenSide() { return static_cast<float>(Vertical() ? s_bounds.bottom - s_bounds.top : s_bounds.right - s_bounds.left); }

// 这一条的长度占屏幕边的千分之几，0 = 跟着内容。
int& PanelLength() {
    if (auto* draft = EditingLayout()) return draft->bars[ModuleSideOf(s_edge)].length;
    return Vertical() ? g_settings.sideBar[s_edge - kEdgeLeft].length : g_settings.popupLength;
}

// 编辑模式里拖出来的面板长度（像素，不算媒体，再加上给媒体留的），0 = 跟着内容
float CustomLength() {
    return PanelLength() > 0 ? ScreenSide() * PanelLength() / kMaxPopupLength + s_holderRoom : 0;
}

const wchar_t* const kWeekdays[7] = {L"周日", L"周一", L"周二", L"周三", L"周四", L"周五", L"周六"};

// 时钟的文字：第一行时间，下面是日期和星期（横排时写在同一行；竖排时面板窄，日期只写月和日，星期另起一行）
std::wstring ClockText(const SYSTEMTIME& st) {
    wchar_t text[128]{};
    wchar_t shortTime[128]{};
    const wchar_t* timeFormat = nullptr;
    if (!s_look.clockSeconds &&
        GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SSHORTTIME, shortTime, ARRAYSIZE(shortTime)))
        timeFormat = shortTime;
    const DWORD flags = s_look.clockSeconds || timeFormat ? 0 : TIME_NOSECONDS;
    if (!GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, flags, &st, timeFormat, text, ARRAYSIZE(text))) {
        if (s_look.clockSeconds) swprintf(text, ARRAYSIZE(text), L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
        else swprintf(text, ARRAYSIZE(text), L"%02d:%02d", st.wHour, st.wMinute);
    }
    std::wstring clock = text, below;
    if (s_look.clockDate) {
        if (!GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, Vertical() ? DATE_MONTHDAY : DATE_SHORTDATE, &st, nullptr, text,
                             ARRAYSIZE(text), nullptr)) {
            if (Vertical()) swprintf(text, ARRAYSIZE(text), L"%d/%d", st.wMonth, st.wDay);
            else swprintf(text, ARRAYSIZE(text), L"%d/%d/%d", st.wYear, st.wMonth, st.wDay);
        }
        below = text;
    }
    if (s_look.clockWeekday) below += (below.empty() ? L"" : Vertical() ? L"\n" : L" ") + std::wstring(Tr(kWeekdays[st.wDayOfWeek % 7]));
    return below.empty() ? clock : clock + L"\n" + below;
}

Font ClockFont() { return Font(s_fontFamily.get(), Px(11.5f), FontStyleRegular, UnitPixel); }

// 时钟那一块的大小：横排按最宽的一行（时间按 00:00 量，走字时宽度不变）定宽，竖排按行数定高
void ClockSize(float& w, float& h) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    st.wHour = 10;
    st.wMinute = st.wSecond = 0;
    std::wstring text = ClockText(st);
    int lines = 1 + static_cast<int>(std::count(text.begin(), text.end(), L'\n'));
    h = Px(14) * lines + Px(12);  // 两行时 40
    Bitmap bmp(1, 1, PixelFormat32bppPARGB);
    Graphics g(&bmp);
    g.SetTextRenderingHint(Win11Style() ? TextRenderingHintAntiAliasGridFit : TextRenderingHintAntiAlias);
    Font font = ClockFont();
    StringFormat format(StringFormatFlagsNoWrap);
    RectF measured;
    g.MeasureString(text.c_str(), -1, &font, PointF(0, 0), &format, &measured);
    st.wHour = 22;
    text = ClockText(st);
    RectF evening;
    g.MeasureString(text.c_str(), -1, &font, PointF(0, 0), &format, &evening);
    w = std::max(lines > 1 ? Px(72) : Px(56), std::max(measured.Width, evening.Width) + Px(12));
}

// 调节条：胶囊样式的横排时单独放在图标那一行（算模块），别的在下面那一行（横排）或最下面那块（侧边）
bool PillSlider(int i) { return s_sliderOn[i] && s_sliderPill[i] && !Vertical(); }
bool RowSlider(int i) { return s_sliderOn[i] && !PillSlider(i); }
int RowSliderCount() { return RowSlider(0) + RowSlider(1); }
constexpr float kPillW = 30, kPillGap = 8;  // 胶囊的粗细、两根挨着时的间隔

// 胶囊样式：整根是 box，图标在 0% 那头（竖着在下面、横着在左边），从那头往另一头填强调色
void MakeCapsule(Slider& sl, const RectF& box, bool vertical) {
    float t = vertical ? box.Width : box.Height;
    sl.box = box;
    sl.vertical = vertical;
    sl.capsule = true;
    sl.icon = vertical ? RectF(box.X, box.GetBottom() - t, t, t) : RectF(box.X, box.Y, t, t);
    sl.a0 = vertical ? box.GetBottom() : box.X;
    sl.a1 = vertical ? box.Y : box.GetRight();
    sl.c = vertical ? box.X + t / 2 : box.Y + t / 2;
}
// 竖着放在图标那一行的音量、亮度各是一个模块
bool PillModule(int m) { return m == kModVolume || m == kModBright; }
int PillModuleOf(int slider) { return slider == 0 ? kModVolume : kModBright; }

// 输入法、电量、时钟挨着放时中间不要分隔线
bool StatusModule(int m) { return m == kModIme || m == kModBattery || m == kModClock; }

// ---- 各模块的大小 ----

// 设置里的大小（倍数）；开始菜单上那一行都是原大小
float TargetK(int m) { return s_compact || FreeLayout() ? 1.0f : Mods().scale[m] / 100.0f; }

double ScaleT() { return AnimationsOn() ? (NowMs() - s_scaleStart) / kModuleScaleMs : 1.0; }
bool ModulesScaling() { return ScaleT() < 1; }

// 现在画成多大：变大小的动画中从 s_scaleFrom 变到设置里的（先快后慢）
float ModK(int m) {
    double t = ScaleT();
    if (t >= 1) return TargetK(m);
    float e = static_cast<float>(1 - std::pow(1 - std::max(0.0, t), 3.0));
    return s_scaleFrom[m] + (TargetK(m) - s_scaleFrom[m]) * e;
}

double GapT() { return AnimationsOn() ? (NowMs() - s_gapStart) / kModuleScaleMs : 1.0; }
bool GapChanging() { return GapT() < 1; }

// 现在画的图标间距（像素，按 100% 大小算）：变的时候从 s_gapFrom 变到设置里的
float GapNow() {
    float to = static_cast<float>(s_look.iconGap);
    double t = GapT();
    if (t >= 1) return to;
    float e = static_cast<float>(1 - std::pow(1 - std::max(0.0, t), 3.0));
    return s_gapFrom + (to - s_gapFrom) * e;
}

// 自由布局里的框变了（松开拖着的模块、改大小、换布局、刚显示出来）：从 s_boxFrom 慢慢变到设置里的
FreeBox s_boxFrom[kFreeItems];
double s_boxStart = -1e9;

double BoxT() { return AnimationsOn() ? (NowMs() - s_boxStart) / kModuleScaleMs : 1.0; }
bool BoxesChanging() { return BoxT() < 1; }

// 现在画的框
FreeBox BoxNow(int item) {
    const FreeBox& to = Mods().box[item];
    const FreeBox& from = s_boxFrom[item];
    double t = BoxT();
    if (t >= 1 || from.w <= 0 || to.w <= 0) return to;
    float e = static_cast<float>(1 - std::pow(1 - std::max(0.0, t), 3.0));
    auto mix = [e](float a, float b) { return a + (b - a) * e; };
    return {mix(from.x, to.x), mix(from.y, to.y), mix(from.w, to.w), mix(from.h, to.h)};
}

struct BoxSnap {
    FreeBox b[kFreeItems];
};

BoxSnap SnapBoxes() {
    BoxSnap snap;
    for (int i = 0; i < kFreeItems; ++i) snap.b[i] = BoxNow(i);
    return snap;
}

void AnimateBoxes(const BoxSnap& snap) {
    std::copy(snap.b, snap.b + kFreeItems, s_boxFrom);
    s_boxStart = NowMs();
}

// 记下各模块现在画着的大小，改了设置里的大小以后用 AnimateScales 从这里变过去
struct ScaleSnap {
    float k[kModuleCount];
};

ScaleSnap SnapScales() {
    ScaleSnap snap;
    for (int m = 0; m < kModuleCount; ++m) snap.k[m] = ModK(m);
    return snap;
}

void AnimateScales(const ScaleSnap& snap) {
    std::copy(snap.k, snap.k + kModuleCount, s_scaleFrom);
    s_scaleStart = NowMs();
}

// 改过哪个模块的大小（这时格子不再自动放大补位，大小都按设置的来）
bool CustomScales() {
    for (int m = 0; m < kModuleCount; ++m)
        if (Mods().scale[m] != 100) return true;
    return false;
}

// 大小跟着格子边长走的模块（格子自动放大补位时它们也跟着放大）
bool TileBased(int m) { return m == kModStart || m == kModWindows || m == kModTray || m == kModMedia || PillModule(m); }

// 按放大缩小以后的大小直接排的模块：开始按钮、窗口格子（TileRect 就是画出来的位置）；别的按原大小排、画的时候放大
bool LaidActual(int m) { return m == kModStart || m == kModWindows; }

// 看起来有多大（百分比）：格子自动放大补位时跟着格子走的模块也算上放大的
int VisualPercent(int m) { return static_cast<int>(std::lround(Mods().scale[m] * (TileBased(m) ? s_tileGrow : 1.0f))); }

// 模块按原大小时沿排列方向的长度，这次没有的为 0（窗口格子那一段是 itemsW，本来就是放大缩小以后的）
float BaseLen(const Layout& L, int m) {
    bool v = Vertical();
    switch (m) {
        case kModTray: return L.trayW;
        case kModMedia: return v ? L.mediaH : L.mediaW;
        case kModIme: return v ? L.imeH : L.imeW;
        case kModBattery: return v ? L.battH : L.battW;
        case kModClock: return v ? L.clockH : L.clockW;
        case kModVolume:
        case kModBright: return PillSlider(m == kModVolume ? 0 : 1) ? Px(kPillW) : 0;
        case kModStart: return L.tile;
        default: return L.itemsW;
    }
}

// 模块沿排列方向画出来的长度（放大缩小以后的），这次没有的为 0
float ModuleLen(const Layout& L, int m) { return m == kModWindows ? L.itemsW : BaseLen(L, m) * L.modK[m]; }

bool ModuleShown(int m) {
    if (m == kModWindows) return WindowsShown();
    if (m == kModStart && !StartShown()) return false;
    return ModuleLen(s_L, m) > 0;
}

// 模块里按原大小排的位置 → 画出来的位置：以模块起点和它的中线为原点放大 modK 倍（窗口格子本来就是画出来的位置）
PointF ModToActual(int m, const PointF& p) {
    if (LaidActual(m)) return p;
    float k = s_L.modK[m];
    const PointF& t = s_L.modT[m];
    return PointF(p.X * k + t.X, p.Y * k + t.Y);
}

// 反过来：鼠标在窗口里的位置 → 模块里按原大小排的位置（拿去和模块里的格子、按钮比）
PointF ModToBase(int m, REAL x, REAL y) {
    if (LaidActual(m)) return PointF(x, y);
    float k = std::max(0.01f, s_L.modK[m]);
    const PointF& t = s_L.modT[m];
    return PointF((x - t.X) / k, (y - t.Y) / k);
}

RectF ModRect(int m, const RectF& r) {
    PointF a = ModToActual(m, PointF(r.X, r.Y));
    float k = LaidActual(m) ? 1.0f : s_L.modK[m];
    return RectF(a.X, a.Y, r.Width * k, r.Height * k);
}

// 画模块之前：之后按原大小画的东西放大缩小到画出来的位置
void ScaleModule(Graphics& g, int m) {
    float k = s_L.modK[m];
    const PointF& t = s_L.modT[m];
    if (LaidActual(m) || (k == 1 && t.X == 0 && t.Y == 0)) return;
    g.TranslateTransform(t.X, t.Y);
    g.ScaleTransform(k, k);
}

// 编辑模式里模块画在离排好的位置多远：拖着的跟着鼠标走，别的从原来的地方滑过来（先快后慢）
PointF ModuleShift(int m) {
    if (m == s_moveModule) {
        float dx = static_cast<float>(s_moveCur.x - s_moveAt.x), dy = static_cast<float>(s_moveCur.y - s_moveAt.y);
        float along = m < kModuleCount ? s_moveStartPos - s_L.modPos[m] : 0;
        return Vertical() ? PointF(dx, dy + along) : PointF(dx + along, dy);
    }
    if (m >= kModuleCount) return PointF(0, 0);  // 调节条、Wi-Fi 蓝牙只在拖着时挪
    double t = AnimationsOn() ? (NowMs() - s_modStart) / kModuleSlideMs : 1;
    if (t >= 1) return PointF(0, 0);
    float k = static_cast<float>(std::pow(1 - std::max(0.0, t), 3.0));
    return PointF(s_modFrom[m].X * k, s_modFrom[m].Y * k);
}

bool ModulesSliding() { return AnimationsOn() && NowMs() - s_modStart < kModuleSlideMs; }

// 记下各模块现在画在屏幕上的哪里（沿排列方向，算上还没滑完的那段），重新排好以后用 SlideModules 从那里滑过去
struct ModuleSnap {
    PointF at[kModuleCount];
};

ModuleSnap SnapModules() {
    ModuleSnap snap;
    for (int m = 0; m < kModuleCount; ++m) {
        PointF shift = ModuleShift(m);
        float pos = s_L.modPos[m] + static_cast<float>(Vertical() ? s_pos.y : s_pos.x);
        snap.at[m] = Vertical() ? PointF(shift.X, pos + shift.Y) : PointF(pos + shift.X, shift.Y);
    }
    return snap;
}

void SlideModules(const ModuleSnap& snap) {
    for (int m = 0; m < kModuleCount; ++m) {
        float pos = s_L.modPos[m] + static_cast<float>(Vertical() ? s_pos.y : s_pos.x);
        s_modFrom[m] = Vertical() ? PointF(snap.at[m].X, snap.at[m].Y - pos) : PointF(snap.at[m].X - pos, snap.at[m].Y);
    }
    s_modStart = NowMs();
}

// 这次显示的模块按顺序排好，算出每个前面的间隔（第一个前面没有）。
// 输入法、电量、时钟挨着时没有间隔；两根竖着的调节条挨着时只隔一点、不画分隔线
int ModuleSequence(const Layout& L, int seq[kModuleCount], float sepBefore[kModuleCount]) {
    int count = 0;
    for (int m : Mods().order)
        if (m == kModWindows || ModuleLen(L, m) > 0) seq[count++] = m;
    for (int i = 0; i < count; ++i) {
        bool joined = i > 0 && StatusModule(seq[i - 1]) && StatusModule(seq[i]);
        bool pills = i > 0 && PillModule(seq[i - 1]) && PillModule(seq[i]);
        sepBefore[i] = i == 0 || joined ? 0 : pills ? Px(kPillGap) : L.sep;
    }
    return count;
}

// 从面板的一头起按顺序摆好各模块，记下要画的分隔线（挨着占两行的媒体的不画，它有自己的底）。返回最后一个的末端
float PlaceModules(Layout& L, float start) {
    int seq[kModuleCount];
    float sepBefore[kModuleCount];
    int count = ModuleSequence(L, seq, sepBefore);
    for (int m = 0; m < kModuleCount; ++m) L.modPos[m] = L.modLen[m] = 0;
    L.sepCount = 0;
    float at = start;
    for (int i = 0; i < count; ++i) {
        at += sepBefore[i];
        bool byMedia = L.mediaTall && (seq[i] == kModMedia || (i > 0 && seq[i - 1] == kModMedia));
        bool pills = i > 0 && PillModule(seq[i - 1]) && PillModule(seq[i]);
        if (sepBefore[i] > 0 && !byMedia && !pills) {
            // 分隔线跟着两边大的那个
            L.sepK[L.sepCount] = std::max(L.modK[seq[i - 1]], L.modK[seq[i]]);
            L.sepAt[L.sepCount++] = at;
        }
        L.modPos[seq[i]] = at;
        L.modLen[seq[i]] = ModuleLen(L, seq[i]);
        at += L.modLen[seq[i]];
    }
    // 以起点和中线为原点放大缩小
    for (int m = 0; m < kModuleCount; ++m) {
        float k = 1 - L.modK[m], pos = L.modPos[m] * k, c = L.modC[m] * k;
        L.modT[m] = Vertical() ? PointF(c, pos) : PointF(pos, c);
    }
    return at;
}

// 编辑模式里开着却暂时没有内容的托盘（没有隐藏的图标）也占个位置，好拖着排顺序
bool TrayHolder() { return s_editing && s_tray.empty() && Mods().tray && !s_compact; }

// 按顺序排（自由布局时也先这样按原大小排一遍，模块里的东西照这个画，再放大缩小到各自的框里）
void ComputeSequence() {
    Layout& L = s_L;
    bool vertical = Vertical();
    L.margin = Px(24);  // 给阴影留位置，也是面板离屏幕边的距离
    L.pad = s_compact ? Px(4) : Px(8);
    L.tile = Px(48.0f * LayoutIconSize() / 100 * s_tileGrow);
    L.gap = Px(GapNow());
    for (int m = 0; m < kModuleCount; ++m) L.modK[m] = FreeLayout() ? 1.0f : ModK(m);
    float kw = L.modK[kModWindows];  // 窗口格子的大小
    L.wTile = L.tile * kw;
    L.wGap = L.gap * kw;
    L.titleH = s_compact || vertical || !s_look.showTitle ? 0 : Px(24);  // 竖排时标题显示在面板旁边的小牌子上
    L.topGap = BubbleTitle() ? Px(40) : 0;
    L.sep = Px(9);
    L.clockW = L.clockH = 0;
    if (Mods().clock) ClockSize(L.clockW, L.clockH);
    L.emptyW = vertical ? Px(96) : Px(130);
    // Wi-Fi 和蓝牙按钮：横排时在调节条那一行的最右边（没有调节条时这一行只有它们，居中），竖排时在最下面一个个往下排
    L.radioW = Px(40);
    L.radioH = Px(28);
    L.radioGap = Px(6);
    float radiosW = s_radioCount > 0 ? s_radioCount * L.radioW + (s_radioCount - 1) * L.radioGap : 0;
    int rowSliders = RowSliderCount();
    bool row = rowSliders > 0 || (s_radioCount > 0 && !vertical);
    L.rowGap = row ? (vertical ? Px(4) : Px(2)) : 0;
    L.sliderH = row ? (vertical ? Px(128) : Px(34)) : 0;
    // 调节条要有地方拖（两根的、一根的）；没有调节条时标题也要放得下
    float rowNeed = rowSliders == 2 ? Px(380) : rowSliders == 1 ? Px(300) : Px(260);
    L.minPanelW = rowNeed;
    if (rowSliders > 0 && radiosW > 0) L.minPanelW += radiosW + Px(12);
    // 开始菜单模式：面板差不多贴着屏幕底边，和系统任务栏一样高，开始菜单才不会盖住它
    L.bottomGap = s_compact ? Px(4) : L.margin;
    L.bubbleW = vertical ? Px(280) : 0;

    // 自动时保持原有尺寸。指定列数是上限，小屏、短侧栏和自定义框仍要留出空间。
    // 竖排时“一行大图标”样式的格子竖着一个个往下排
    int trayCount = static_cast<int>(s_tray.size());
    s_trayRowMax = g_settings.trayColumns ? g_settings.trayColumns : s_trayStyle == kTrayRow ? kMaxTrayRow : 2;
    if (s_trayStyle == kTrayRow) {
        L.cellW = vertical ? L.tile : L.tile * 40 / 48;
        L.cellH = vertical ? L.tile * 40 / 48 : L.tile;
        L.trayW = std::min(trayCount, s_trayRowMax) * (vertical ? L.cellH : L.cellW);
    } else {
        L.cellW = L.cellH = L.tile / 2;
        if (g_settings.trayColumns) s_trayRowMax = std::min(s_trayRowMax, std::max(1, (trayCount + 1) / 2));
        L.trayW = trayCount > 0 ? s_trayRowMax * L.cellW : 0;
    }
    if (TrayHolder()) L.trayW = s_trayStyle == kTrayRow ? (vertical ? L.cellH : L.cellW) : L.tile;
    int n = static_cast<int>(s_items.size());
    // 媒体只有一张正方形的封面：和格子一样大，横排有调节条那一行时占两行
    L.mediaTall = s_showMedia && !vertical && L.sliderH > 0 && !FreeLayout();
    L.mediaW = !s_showMedia ? 0 : L.mediaTall ? L.tile + L.rowGap + L.sliderH : L.tile;
    L.mediaH = s_showMedia ? L.tile : 0;
    L.imeW = s_showIme ? Px(30) : 0;
    L.imeH = s_showIme ? Px(30) : 0;
    L.battW = s_showBattery ? Px(42) : 0;
    L.battH = s_showBattery ? Px(36) : 0;
    L.radiosOther = false;
    L.itemsW = 0;

    // 除了窗口格子那一段以外的长度：两头的边距、各模块（开始按钮也是）和它们之间的间隔
    int seq[kModuleCount];
    float sepBefore[kModuleCount];
    int count = ModuleSequence(L, seq, sepBefore);
    float fixed = 2 * L.pad;
    for (int i = 0; i < count; ++i) fixed += sepBefore[i] + ModuleLen(L, seq[i]);
    // 图标那一行（竖排时那一列）多高（宽）：最大的模块那么大。横排时占两行的媒体放大了也可能撑高这一行
    L.rowH = L.wTile;
    for (int i = 0; i < count; ++i) {
        int m = seq[i];
        if (m == kModWindows) continue;
        float need = L.tile * L.modK[m];
        if (m == kModMedia && L.mediaTall) need = L.mediaW * L.modK[m] - L.rowGap - L.sliderH;
        L.rowH = std::max(L.rowH, need);
    }

    if (!vertical && trayCount && g_settings.trayColumns && !FreeLayout()) {
        float len = ModuleLen(L, kModTray);
        float limit = CustomLength() > 0 ? CustomLength() : ScreenSide() * 0.85f;
        float space = limit - 2 * L.margin - (fixed - len) - L.wTile;
        s_trayRowMax = std::clamp(static_cast<int>(space / (L.cellW * L.modK[kModTray])), 1, s_trayRowMax);
        L.trayW = std::min(trayCount, s_trayRowMax) * L.cellW;
        fixed += ModuleLen(L, kModTray) - len;
    }
    if (vertical) {
        // 从上到下：开始按钮、各模块（默认是格子、托盘图标、媒体、输入法、电量、时钟），最后是两根竖的调节条、Wi-Fi 和蓝牙按钮
        float radiosH = s_radioCount > 0 ? Px(8) + s_radioCount * L.radioH + (s_radioCount - 1) * L.radioGap : 0;
        // 面板最长多长：拖过长度就是那么长（不超过屏幕），否则是屏幕高的九成
        float custom = CustomLength(), screen = ScreenSide() - 2 * L.margin;
        float maxLen = custom > 0 ? std::min(custom, screen) : ScreenSide() * 0.9f - 2 * L.margin;
        // 不够长时至少留一个窗口格子：托盘图标少显示几个（多的滚着看），还不够就把调节条变短
        float trayLen = ModuleLen(L, kModTray);
        float room = maxLen - L.wTile - (fixed - trayLen + L.rowGap + L.sliderH + radiosH);
        if ((s_trayStyle == kTrayRow || g_settings.trayColumns) && trayCount > 0 && trayLen > room) {
            s_trayRowMax = std::clamp(static_cast<int>(room / (L.cellH * L.modK[kModTray])), 1, s_trayRowMax);
            L.trayW = std::min(trayCount, s_trayRowMax) * L.cellH;
            fixed += ModuleLen(L, kModTray) - trayLen;
            trayLen = ModuleLen(L, kModTray);
        }
        if (rowSliders > 0 && trayLen > room) L.sliderH = std::max(Px(72), L.sliderH - (trayLen - room));
        s_trayFirst = std::clamp(s_trayFirst, 0, std::max(0, trayCount - s_trayRowMax));
        float others = fixed + L.rowGap + L.sliderH + radiosH;
        float avail = std::max(L.wTile, maxLen - others);
        s_visible = std::min(n, std::max(1, static_cast<int>((avail + L.wGap) / (L.wTile + L.wGap))));
        if (s_lockedItemsW > 0 && custom <= 0)
            s_visible = std::min(n, std::max(1, static_cast<int>((s_lockedItemsW + L.wGap) / (L.wTile + L.wGap))));
        float tilesH = n == 0 ? L.emptyW * kw : s_visible * (L.wTile + L.wGap) - L.wGap;
        if (custom > 0) L.itemsW = std::max(avail, tilesH);  // 拖过长度：格子那段占满，格子在中间
        else L.itemsW = s_lockedItemsW > 0 ? s_lockedItemsW : tilesH;
        L.tilesLen = tilesH;
        L.panelW = 2 * L.pad + L.rowH;
        L.panelH = others + L.itemsW;
        L.panelX = s_edge == kEdgeLeft ? L.margin : L.bubbleW + L.margin;
        L.panelY = L.margin;
        // 那一列在面板正中，按原大小排的模块（一格宽）也在它中间
        L.rowC = L.panelX + L.pad + L.rowH / 2;
        L.colX = L.rowC - L.tile / 2;
        for (int m = 0; m < kModuleCount; ++m) L.modC[m] = L.rowC;
        float end = PlaceModules(L, L.panelY + L.pad);
        L.itemsY = L.modPos[kModWindows];
        L.tilesY = L.itemsY + (L.itemsW - tilesH) / 2;
        L.trayY = L.modPos[kModTray];
        L.mediaY = L.modPos[kModMedia];
        L.imeY = L.modPos[kModIme];
        L.battY = L.modPos[kModBattery];
        L.clockY = L.modPos[kModClock];
        L.sliderY = end + L.rowGap;
        // 音量在左半边，亮度在右半边（只有一根时在中间），图标在下面，往上拖变大
        float icon = Px(24), half = L.tile / 2, iconY = L.sliderY + L.sliderH - icon;
        auto make = [&](float cx) {
            Slider sl{RectF(cx - icon / 2, iconY, icon, icon), iconY - Px(10), L.sliderY + Px(10), cx};
            sl.vertical = true;
            return sl;
        };
        bool both = rowSliders == 2;
        s_sliders[0] = make(both ? L.colX + half / 2 : L.colX + half);
        s_sliders[1] = make(both ? L.colX + half + half / 2 : L.colX + half);
        for (int i = 0; i < 2; ++i) {  // 胶囊样式：两根时各占半边
            if (!s_sliderPill[i]) continue;
            float w = std::min(Px(kPillW), (both ? half : L.tile) - Px(4)), cx = s_sliders[i].c;
            MakeCapsule(s_sliders[i], RectF(cx - w / 2, L.sliderY, w, L.sliderH), true);
        }
        for (int k = 0; k < s_radioCount; ++k)
            s_radioRects[k] = RectF(L.colX + (L.tile - L.radioW) / 2, L.sliderY + L.sliderH + Px(8) + k * (L.radioH + L.radioGap),
                                    L.radioW, L.radioH);
        s_width = static_cast<int>(std::ceil(L.panelW + 2 * L.margin + L.bubbleW));
        s_height = static_cast<int>(std::ceil(L.panelH + 2 * L.margin));
        L.radius = std::min(Px(static_cast<float>(PopupRadius())), L.panelW / 2);
        return;
    }

    // 媒体占两行时，调节条放在媒体那一列有窗口格子的那一边（格子可以变长，让出地方），
    // Wi-Fi 蓝牙放得下就放在另一边的下面
    int mediaAt = -1, windowsAt = -1;
    for (int i = 0; i < count; ++i) {
        if (seq[i] == kModMedia) mediaAt = i;
        if (seq[i] == kModWindows) windowsAt = i;
    }
    bool windowsFirst = windowsAt < mediaAt;
    float mediaStart0 = 0, sepAfterMedia = 0;  // 格子那段长度为 0 时媒体的起点
    if (L.mediaTall) {
        float mediaLen = ModuleLen(L, kModMedia);
        mediaStart0 = L.pad;
        for (int i = 0; i < mediaAt; ++i) mediaStart0 += sepBefore[i] + ModuleLen(L, seq[i]);
        mediaStart0 += sepBefore[mediaAt];
        sepAfterMedia = mediaAt + 1 < count ? sepBefore[mediaAt + 1] : 0;
        float afterRoom = fixed - (mediaStart0 + mediaLen) - sepAfterMedia - L.pad;
        float beforeRoom = mediaStart0 - sepBefore[mediaAt] - L.pad;
        float otherRoom = windowsFirst ? afterRoom : beforeRoom;
        L.radiosOther = radiosW > 0 && radiosW + Px(4) <= otherRoom;
        float need = rowNeed + (radiosW > 0 && !L.radiosOther ? radiosW + Px(12) : 0);
        // 有格子那一边（格子长度为 0 时，从面板外沿到媒体那边的间隔）至少要这么长（外沿的边距不算，和以前一样）
        float side0 = windowsFirst ? mediaStart0 - sepBefore[mediaAt] : fixed - (mediaStart0 + mediaLen);
        L.minPanelW = fixed + std::max(0.0f, need - L.pad - side0);
    }

    float others = fixed;
    // 面板最长多长：拖过长度就是那么长（至少放得下一个格子和调节条，不超过屏幕），否则是屏幕宽的八成五
    float custom = CustomLength();
    float maxLen = ScreenSide() * 0.85f - 2 * L.margin;
    if (custom > 0) maxLen = std::max(std::max(L.minPanelW, others + L.wTile), std::min(custom, ScreenSide() - 2 * L.margin));
    float avail = maxLen - others;
    int maxFit = std::max(1, static_cast<int>((avail + L.wGap) / (L.wTile + L.wGap)));
    s_visible = std::min(n, maxFit);

    // 格子少的时候面板按最小宽度来，格子在中间那段里居中
    if (s_lockedItemsW > 0 && custom <= 0) {
        int fit = std::max(1, static_cast<int>((s_lockedItemsW + L.wGap) / (L.wTile + L.wGap)));
        s_visible = std::min(n, fit);
    }
    float tilesW = n == 0 ? L.emptyW * kw : s_visible * (L.wTile + L.wGap) - L.wGap;
    if (custom > 0) L.itemsW = std::max(avail, tilesW);  // 拖过长度：格子那段占满，格子在中间
    else L.itemsW = s_lockedItemsW > 0 ? s_lockedItemsW : std::max(tilesW, L.minPanelW - others);
    L.tilesLen = tilesW;
    L.panelW = others + L.itemsW;
    L.panelH = 2 * L.pad + L.titleH + L.rowH + L.rowGap + L.sliderH;
    L.panelX = L.margin;
    L.panelY = L.margin + L.topGap;
    // 图标那一行：按原大小排的模块（一格高）在它中间；占两行的媒体以两行的中线放大缩小
    float rowTop = L.panelY + L.pad + L.titleH;
    L.rowC = rowTop + L.rowH / 2;
    L.tileY = L.rowC - L.tile / 2;
    L.sliderY = rowTop + L.rowH + L.rowGap;
    for (int m = 0; m < kModuleCount; ++m) L.modC[m] = L.rowC;
    if (L.mediaTall) L.modC[kModMedia] = L.rowC + (L.rowGap + L.sliderH) / 2;
    PlaceModules(L, L.panelX + L.pad);
    L.itemsX = L.modPos[kModWindows];
    L.tilesX = L.itemsX + (L.itemsW - tilesW) / 2;
    L.trayX = L.modPos[kModTray];
    L.mediaX = L.modPos[kModMedia];
    L.imeX = L.modPos[kModIme];
    L.battX = L.modPos[kModBattery];
    L.clockX = L.modPos[kModClock];

    // 音量在左半边，亮度在右半边，Wi-Fi 和蓝牙按钮在最右边。媒体占两行时调节条只排在有格子的那一边，
    // Wi-Fi 蓝牙放得下就放在另一边（放不下就还是排在调节条后面）
    float panelLeft = L.panelX + L.pad + Px(2), panelRight = L.panelX + L.panelW - L.pad - Px(2);
    float left = panelLeft, right = panelRight;
    if (L.mediaTall) {
        float mediaLeft = L.mediaX - sepBefore[mediaAt] / 2 - Px(8);
        float mediaRight = L.mediaX + L.modLen[kModMedia] + (sepAfterMedia > 0 ? sepAfterMedia / 2 : 0) + Px(8);
        if (windowsFirst) right = mediaLeft;
        else left = mediaRight;
    }
    float cy = L.sliderY + L.sliderH / 2, icon = Px(30);
    float radioX = rowSliders > 0 ? right - radiosW : (left + right - radiosW) / 2;
    if (L.radiosOther) radioX = windowsFirst ? panelRight - radiosW : panelLeft;
    for (int k = 0; k < s_radioCount; ++k)
        s_radioRects[k] = RectF(radioX + k * (L.radioW + L.radioGap), cy - L.radioH / 2, L.radioW, L.radioH);
    if (radiosW > 0 && !L.radiosOther) right -= radiosW + Px(12);
    float mid = (left + right) / 2;
    auto make = [&](float x0, float x1) {
        return Slider{RectF(x0, cy - icon / 2, icon, icon), x0 + icon + Px(10), x1 - Px(10), cy};
    };
    // 两根都在这一行时各占一半，只有一根时占满
    if (rowSliders == 2) {
        s_sliders[0] = make(left, mid - Px(8));
        s_sliders[1] = make(mid + Px(8), right);
    } else {
        s_sliders[0] = s_sliders[1] = make(left, right);
    }
    // 竖着放在图标那一行的：和格子一样高的胖竖条（按原大小排，画的时候和模块一起放大缩小）
    for (int i = 0; i < 2; ++i) {
        if (!PillSlider(i)) continue;
        Slider& sl = s_sliders[i];
        MakeCapsule(sl, RectF(L.modPos[PillModuleOf(i)], L.tileY, Px(kPillW), L.tile), true);
        sl.pill = true;
    }

    s_width = static_cast<int>(std::ceil(L.panelW + 2 * L.margin));
    s_height = static_cast<int>(std::ceil(L.panelH + L.margin + L.topGap + L.bottomGap));
    L.radius = std::min(Px(static_cast<float>(PopupRadius())), L.panelH / 2);
}

void ApplyFreeLayout(Layout& L);

// 自由布局里托盘的框沿排列方向拉到了两倍粗以上
bool TrayBoxLong(const FreeBox& b, bool vertical) { return b.w > 0 && b.h > 0 && (vertical ? b.h >= 2 * b.w : b.w >= 2 * b.h); }

// 托盘图标这次怎么排：设置里的样式；设的是堆叠、自由布局里托盘的框又拉长了时，换成一行大图标。
// 编辑模式里改了托盘的框，设置跟着框的样子（SyncTrayStyle）；设置里换了样式，框跟着拉长或缩短（Popup_FitTrayBoxes）
int TrayStyleNow() {
    if (!FreeLayout()) return s_look.trayStyle;
    bool shaping = s_editing && s_scaleModule == kModTray;  // 正在拖托盘框的圆点：只看框的样子，缩短了马上换回堆叠
    if (s_look.trayStyle != kTrayStacked && !shaping) return s_look.trayStyle;
    return TrayBoxLong(Mods().box[kModTray], Vertical()) ? kTrayRow : kTrayStacked;
}

// 排好布局：按顺序排，自由布局时再把各样东西挪到它的框里
void ComputeLayout() {
    if (int style = TrayStyleNow(); style != s_trayStyle) {  // 换了样式：从第一页、第一个开始
        s_trayStyle = style;
        s_trayPage = s_trayFirst = 0;
        s_flipFrom = -1;
    }
    ComputeSequence();
    if (FreeLayout()) ApplyFreeLayout(s_L);
    const int count = static_cast<int>(s_tray.size());
    s_trayFirst = std::clamp(s_trayFirst, 0, std::max(0, count - s_trayRowMax));
    s_trayPage = std::clamp(s_trayPage, 0, std::max(0, count - 1) / (2 * s_trayRowMax));
}

// 排好布局。格子那段有空（关掉了一些模块，面板按调节条那行的最小长度来，或者拖过长度）时，格子按比例放大补上：
// 面板长度不变、格子都放得下，最多放大到图标大小 150%。筛选时格子大小不变；开始菜单上面那一行、改过模块大小时不放大。
// 媒体先不算：格子大小、拖过的长度都按没有媒体时来，媒体加在上面，面板跟着变长（放没放歌，原来的布局都一样大）。
// keepGrow：放大的倍数不重新算（模块变大小的动画中）
void FitTiles(bool keepGrow = false) {
    s_holderRoom = 0;
    if (FreeLayout()) {  // 自由布局：各样东西就在它的框里，格子不放大补位
        s_tileGrow = 1;
        ComputeLayout();
        return;
    }
    bool media = s_showMedia;
    auto length = [] { return Vertical() ? s_L.panelH : s_L.panelW; };
    // 拖过长度时把媒体占的长度加到长度上，格子那段和没有媒体时一样长
    auto addMediaRoom = [&](float others) {
        s_showMedia = media;
        ComputeLayout();
        if (!media || CustomLength() <= 0) return;
        s_holderRoom = std::max(0.0f, length() - s_L.itemsW - others);
        ComputeLayout();
    };
    if (s_lockedItemsW > 0 || keepGrow) {
        s_showMedia = false;
        ComputeLayout();
        addMediaRoom(length() - s_L.itemsW);
        return;
    }
    s_showMedia = false;
    s_tileGrow = 1;
    ComputeLayout();
    int n = static_cast<int>(s_items.size());
    float grow = 1, maxGrow = static_cast<float>(kMaxIconSize) / std::max(1, s_look.iconSize);
    // 1 到 hi 之间 fits() 还成立的最大倍数
    auto largest = [](float hi, auto fits) {
        float lo = 1;
        for (int i = 0; i < 8; ++i) {
            s_tileGrow = (lo + hi) / 2;
            ComputeLayout();
            if (fits()) lo = s_tileGrow;
            else hi = s_tileGrow;
        }
        return lo < 1.02f ? 1 : lo;
    };
    if (!s_compact && n > 0 && s_visible == n && maxGrow > 1 && !CustomScales()) {
        float base = length();
        grow = largest(maxGrow, [&] { return s_visible == n && length() <= base + 0.5f; });
    }
    s_tileGrow = grow;
    ComputeLayout();
    addMediaRoom(length() - s_L.itemsW);
    // 加上媒体后放大的格子放不下了（到了屏幕边）：缩到都放得下
    if (media && grow > 1 && s_visible < n) {
        s_tileGrow = largest(grow, [&] { return s_visible == n; });
        ComputeLayout();
    }
}

// 放不下屏幕（小屏幕、图标调得很大、竖排模块多）：整体按比例缩小到放得下
void FitScreen() {
    int sw = s_bounds.right - s_bounds.left, sh = s_bounds.bottom - s_bounds.top;
    for (int i = 0; i < 6 && sw > 0 && sh > 0 && (s_width > sw || s_height > sh); ++i) {
        float k = std::min(static_cast<float>(sw) / s_width, static_cast<float>(sh) / s_height) * 0.98f;
        s_scale *= k;
        s_lockedItemsW *= k;
        FitTiles();
    }
}

bool IsWindows11() {
    DWORD build = WindowsBuild();
    return !build || build >= 22000;  // 取不到版本时按 Win11 算
}

// 系统任务栏的图标是不是居中：Win11 看设置里的“任务栏对齐方式”（没改过是居中），Win10 一直靠左
bool SystemTaskbarCentered() {
    if (!IsWindows11()) return false;
    DWORD value = 1, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"TaskbarAl",
                     RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS)
        return true;
    return value != 0;
}

// 贴着底边（屏幕底边，或者露着的任务栏的上沿），按设置居中、靠左或靠右，靠边时面板离屏幕侧边和离底边一样远
// （窗口四周留的阴影位置）。竖排时贴着屏幕左边或右边，上下居中
int EffectiveAlign() {
    if (s_align != kAlignSystem) return s_align;
    return SystemTaskbarCentered() ? kAlignCenter : kAlignLeft;
}

// 自定义位置：面板中心在边上 s_offset 千分之几处，整个窗口不超出屏幕。from / to 是那条边的两头，size 是窗口的长度
int CustomPlace(LONG from, LONG to, int size) {
    int at = static_cast<int>(std::lround(from + (to - from) * static_cast<double>(s_offset) / kMaxPopupOffset - size / 2.0));
    return std::max<int>(from, std::min<int>(at, to - size));
}

void UpdatePlacement() {
    // 拖边改自由布局的长度时：钉住的那一头不动（不超出屏幕）
    auto pinned = [](LONG from, LONG to, int size, int at) {
        if (s_resizeFixed == LONG_MIN) return at;
        LONG p = s_resizeFixedLow ? s_resizeFixed : s_resizeFixed - size;
        return static_cast<int>(std::max<LONG>(from, std::min<LONG>(p, to - size)));
    };
    if (Vertical()) {
        int x = s_edge == kEdgeLeft ? s_bounds.left : s_bounds.right - s_width;
        int y = std::max<int>(s_bounds.top, s_bounds.top + (s_bounds.bottom - s_bounds.top - s_height) / 2);
        if (s_align == kAlignCustom && s_height < s_bounds.bottom - s_bounds.top) y = CustomPlace(s_bounds.top, s_bounds.bottom, s_height);
        y = pinned(s_bounds.top, s_bounds.bottom, s_height, y);
        s_pos = {x, y};
        s_baseValid = false;
        return;
    }
    int align = EffectiveAlign();
    int x = s_bounds.left + (s_bounds.right - s_bounds.left - s_width) / 2;
    if (align == kAlignLeft) x = s_bounds.left;
    else if (align == kAlignRight) x = s_bounds.right - s_width;
    else if (align == kAlignCustom && s_width < s_bounds.right - s_bounds.left) x = CustomPlace(s_bounds.left, s_bounds.right, s_width);
    if (align == kAlignCenter || align == kAlignCustom) x = pinned(s_bounds.left, s_bounds.right, s_width, x);
    s_pos = {x, s_bounds.bottom - s_height};
    s_baseValid = false;
}

float SlideDistance() { return Vertical() ? s_L.panelW + s_L.margin + Px(8) : s_L.panelH + s_L.bottomGap + Px(8); }

int ItemCount() { return static_cast<int>(s_items.size()); }

bool IsTileVisible(int index) {
    if (index == 0) return StartShown();
    int i = index - 1;
    return i >= s_first && i < s_first + s_visible;
}

// 格子画出来的位置（窗口格子和开始按钮按放大缩小以后的大小直接排）
RectF TileRect(int index) {
    const Layout& L = s_L;
    if (index == 0) {  // 开始按钮：自己是一个模块
        float t = L.tile * L.modK[kModStart], across = L.modC[kModStart] - t / 2, at = L.modPos[kModStart];
        return Vertical() ? RectF(across, at, t, t) : RectF(at, across, t, t);
    }
    int slot = index - 1 - s_first;
    float t = L.wTile, step = L.wTile + L.wGap, across = L.modC[kModWindows] - t / 2;
    if (Vertical()) return RectF(across, L.tilesY + slot * step, t, t);
    return RectF(L.tilesX + slot * step, across, t, t);
}

// 沿着格子排列方向的坐标：横排是 x，竖排是 y
float Along(const RectF& r) { return Vertical() ? r.Y : r.X; }

int HitTest(int x, int y) {
    for (int idx = 0; idx <= ItemCount(); ++idx) {
        if (!IsTileVisible(idx)) continue;
        RectF r = TileRect(idx);
        if (r.Contains(static_cast<REAL>(x), static_cast<REAL>(y))) return idx;
    }
    return -1;
}

int ControlAt(int x, int y) {
    REAL fx = static_cast<REAL>(x), fy = static_cast<REAL>(y);
    // 侧边时两根挨得近（图标调小时不到 24 像素），各自只算半边，不重叠
    float half = std::min(Px(12), s_L.tile / 4);
    for (int i = 0; i < 2; ++i) {
        if (!s_sliderOn[i]) continue;
        const Slider& sl = s_sliders[i];
        if (sl.capsule) {  // 胶囊：音量的图标那一格点了静音，别处都是槽（单独的模块按原大小比）
            PointF p = sl.pill ? ModToBase(PillModuleOf(i), fx, fy) : PointF(fx, fy);
            if (i == 0 && sl.icon.Contains(p)) return kVolumeIcon;
            if (sl.box.Contains(p)) return i == 0 ? kVolumeTrack : kBrightTrack;
            continue;
        }
        RectF icon = sl.icon;
        if (sl.vertical) icon = RectF(sl.c - half, sl.icon.Y, 2 * half, sl.icon.Height);
        if (icon.Contains(fx, fy)) return i == 0 ? kVolumeIcon : kBrightIcon;
        RectF track = sl.vertical ? RectF(sl.c - half, sl.a1 - Px(10), 2 * half, sl.a0 - sl.a1 + Px(20))
                                  : RectF(sl.a0 - Px(10), sl.c - Px(15), sl.a1 - sl.a0 + Px(20), Px(30));
        if (track.Contains(fx, fy)) return i == 0 ? kVolumeTrack : kBrightTrack;
    }
    return kNone;
}

// 鼠标下的 Wi-Fi / 蓝牙按钮（第几个），没有为 -1
int RadioAt(int x, int y) {
    for (int k = 0; k < s_radioCount; ++k)
        if (s_radioRects[k].Contains(static_cast<REAL>(x), static_cast<REAL>(y))) return k;
    return -1;
}

// ---- 媒体按钮、输入法、电量 ----

// 先冲过头一点再回弹，像液体一样有点弹性
double EaseOutBack(double t) {
    const double c1 = 1.1 * g_settings.extra.spring / 100, c3 = c1 + 1;
    double u = t - 1;
    return 1 + c3 * u * u * u + c1 * u * u;
}

// 媒体：平时只有封面；点了封面，上一首（kMediaPrevious）、播放 / 暂停（kMediaPlayPause）、下一首（kMediaNext）
// 从封面中间弹出来，盖在变暗的封面上，各占三分之一（竖排时也是左右排）。鼠标离开封面一会儿后收回去
struct MediaParts {
    RectF cover, button[3];
};

MediaParts MediaLayout() {
    const Layout& L = s_L;
    MediaParts m;
    float side = L.mediaTall ? L.tile + L.rowGap + L.sliderH : L.tile;
    m.cover = Vertical() ? RectF(L.colX, L.mediaY, side, side) : RectF(L.mediaX, L.tileY, side, side);
    for (int k = 0; k < 3; ++k) m.button[k] = RectF(m.cover.X + k * side / 3, m.cover.Y, side / 3, side);
    return m;
}

bool IsMediaPart(int extra) { return extra == kExtraCover || (extra >= kMediaPrevious && extra <= kMediaNext); }

// 按钮弹出的进度：0 只有封面，1 三个按钮都出来了（系统里关了动画效果时一下子到位）
float MediaOpenness() {
    float to = s_mediaOpen ? 1.0f : 0.0f;
    float span = std::fabs(to - s_mediaFrom);
    if (!AnimationsOn() || span <= 0) return to;
    double t = (NowMs() - s_mediaStart) / (kMediaMs * span);
    return t >= 1 ? to : static_cast<float>(s_mediaFrom + (to - s_mediaFrom) * std::max(0.0, t));
}

bool MediaAnimating() { return s_showMedia && MediaOpenness() != (s_mediaOpen ? 1.0f : 0.0f); }

void StopMediaLeave() {
    KillTimer(s_hwnd, kTimerMediaClose);
    s_mediaLeaving = false;
}

// 按钮弹出着时鼠标离开封面：过一会儿收起（一直在别处动也照样收），回来了就不收
void MediaHover(bool over) {
    if (!s_mediaOpen) return;
    if (over) {
        StopMediaLeave();
    } else if (!s_mediaLeaving) {
        SetTimer(s_hwnd, kTimerMediaClose, kMediaCloseMs, nullptr);
        s_mediaLeaving = true;
    }
}

RectF MediaRect(int k) { return MediaLayout().button[k]; }

RectF ExtraRect(int extra) {
    const Layout& L = s_L;
    bool v = Vertical();
    // 竖排时和原大小的面板一样宽（那一列在面板中间）
    float colLeft = L.colX - L.pad, colW = L.tile + 2 * L.pad;
    if (extra == kExtraIme) return v ? RectF(colLeft, L.imeY, colW, L.imeH) : RectF(L.imeX, L.tileY, L.imeW, L.tile);
    if (extra == kExtraBattery)
        return v ? RectF(colLeft, L.battY, colW, L.battH) : RectF(L.battX, L.tileY, L.battW, L.tile);
    if (extra == kExtraCover) return MediaLayout().cover;
    return MediaRect(extra);
}

bool ExtraShown(int extra) {
    if (extra == kExtraIme) return s_showIme;
    if (extra == kExtraBattery) return s_showBattery;
    if (extra >= kMediaPrevious && extra <= kMediaNext) return s_showMedia && s_mediaOpen;
    return s_showMedia && extra == kExtraCover;
}

// 媒体按钮、输入法、电量在哪个模块里
int ExtraModule(int extra) { return extra == kExtraIme ? kModIme : extra == kExtraBattery ? kModBattery : kModMedia; }

// 画出来的位置
RectF ExtraRectActual(int extra) { return ModRect(ExtraModule(extra), ExtraRect(extra)); }

// 鼠标下的媒体按钮、输入法或电量，没有为 kExtraNone
int ExtraAt(int x, int y) {
    for (int e : {static_cast<int>(kMediaPrevious), static_cast<int>(kMediaPlayPause), static_cast<int>(kMediaNext),
                  static_cast<int>(kExtraCover), static_cast<int>(kExtraIme), static_cast<int>(kExtraBattery)})
        if (ExtraShown(e) && ExtraRect(e).Contains(ModToBase(ExtraModule(e), static_cast<REAL>(x), static_cast<REAL>(y))))
            return e;
    return kExtraNone;
}

bool MediaEnabled(int k) {
    if (!s_media.present) return false;
    return k == kMediaPrevious ? s_media.canPrevious : k == kMediaNext ? s_media.canNext : s_media.canPlayPause;
}

std::wstring MediaText() {
    if (!s_media.present) return Tr(L"没有在播放的媒体");
    std::wstring text = s_media.title;
    if (!s_media.artist.empty()) text += (text.empty() ? L"" : L" – ") + s_media.artist;
    if (text.empty()) return Tr(s_media.playing ? L"正在播放" : L"已暂停");
    return s_media.playing ? text : TrF(L"已暂停：%ls", text.c_str());
}

std::wstring BatteryText() {
    const BatteryInfo& b = s_battery;
    if (b.percent < 0) return Tr(L"电量");
    if (b.charging) return TrF(L"电量 %d%%，正在充电", b.percent);
    if (b.plugged) return TrF(L"电量 %d%%，已接通电源", b.percent);
    if (b.secondsLeft > 0)
        return TrF(L"电量 %d%%，还能用 %d 小时 %d 分钟", b.percent, b.secondsLeft / 3600, b.secondsLeft / 60 % 60);
    return TrF(L"电量 %d%%", b.percent);
}

std::wstring ExtraText(int extra) {
    if (extra == kExtraIme) return s_ime.text;
    if (extra == kExtraBattery) return BatteryText();
    return MediaText();
}

// ---- 托盘图标 ----

int TrayCells() { return static_cast<int>(s_tray.size()); }

// 一行大图标时同时显示几个
int TrayRowVisible() { return std::min(TrayCells(), s_trayRowMax); }

int TrayPageSize() { return 2 * std::max(1, s_trayRowMax); }
int TrayPages() { return s_trayStyle == kTrayRow ? 1 : (TrayCells() + TrayPageSize() - 1) / TrayPageSize(); }

// 托盘图标多到要翻页（堆叠）或者滚动（一行大图标）
bool TrayScrolls() { return s_trayStyle == kTrayRow ? TrayCells() > s_trayRowMax : TrayPages() > 1; }

// 托盘图标那一段的左上角
PointF TrayOrigin() { return Vertical() ? PointF(s_L.colX, s_L.trayY) : PointF(s_L.trayX, s_L.tileY); }

RectF TrayGroupRect() {
    return RectF(TrayOrigin(), Vertical() ? SizeF(s_L.tile, s_L.trayW) : SizeF(s_L.trayW, s_L.tile));
}

// 堆叠时按阅读顺序排，一行大图标时从 s_trayFirst 个开始排。
RectF TrayCellRect(int i) {
    const Layout& L = s_L;
    PointF o = TrayOrigin();
    if (s_trayStyle == kTrayRow) {
        int k = i - s_trayFirst;
        return Vertical() ? RectF(o.X, o.Y + k * L.cellH, L.cellW, L.cellH) : RectF(o.X + k * L.cellW, o.Y, L.cellW, L.cellH);
    }
    int k = i % TrayPageSize(), columns = Vertical() ? 2 : s_trayRowMax;
    return RectF(o.X + (k % columns) * L.cellW, o.Y + (k / columns) * L.cellH, L.cellW, L.cellH);
}

bool TrayOnPage(int i) {
    if (s_trayStyle == kTrayRow) return i >= s_trayFirst && i < s_trayFirst + TrayRowVisible();
    return i / TrayPageSize() == s_trayPage;
}

int TrayAt(int x, int y) {
    PointF p = ModToBase(kModTray, static_cast<REAL>(x), static_cast<REAL>(y));
    for (int i = 0; i < TrayCells(); ++i)
        if (TrayOnPage(i) && TrayCellRect(i).Contains(p)) return i;
    return -1;
}

bool OverTray(int x, int y) {
    if (s_L.trayW <= 0) return false;
    PointF o = TrayOrigin();
    RectF area = Vertical() ? RectF(o.X, o.Y, s_L.tile, s_L.trayW) : RectF(o.X, o.Y, s_L.trayW, s_L.tile);
    return area.Contains(ModToBase(kModTray, static_cast<REAL>(x), static_cast<REAL>(y)));
}

// ---- 自由布局 ----
// 编辑模式里把模块拖到面板里随便哪儿以后，各样东西（模块、调节条那一行、Wi-Fi 蓝牙）就待在设置里存的框（FreeBox）里，
// 框从放模块的那块区域（面板去掉边距、横排时再去掉标题那一行）的左上角算，单位见 FreeUnit。
// 模块里的东西还是先按顺序、原大小排一遍（ComputeSequence），再整个放大缩小、挪到框的正中（不变形）；
// 开始按钮、窗口格子按框的粗细定大小，窗口格子再按长度定显示几个，一行大图标的托盘也按长度定显示几个；
// 竖着的音量、亮度条按框的宽定粗细、按高拉长；调节条那一行、Wi-Fi 蓝牙按框的长宽横着或竖着排满

constexpr float kMaxFreeThick = 480;  // 那块区域最厚多少：横排时的高、竖排时的宽
constexpr float kFreeGap = 6;         // 找空位时尽量和别的隔开这么多
constexpr int kMaxFreeTray = 32;      // 一行大图标的托盘框够长时最多同时显示几个

bool s_freePresent[kFreeItems];  // 这次有没有这一样（ApplyFreeLayout 里定）
// 媒体开着却没在放时，它那一段从区域里去掉：沿排列方向在 s_mediaCutAt 以后的都往前挪 s_mediaCut（单位见 FreeUnit）
float s_mediaCutAt = 0, s_mediaCut = 0;

// 框的一个单位是多少像素：100% 大小时的一像素，再乘换成自由布局时的图标大小（之后改图标大小框不变）
float FreeUnit() { return Px(LayoutIconSize() / 100.0f); }

// 框在窗口里画在哪
RectF FreeToActual(const FreeBox& b) {
    float u = FreeUnit(), x = b.x, y = b.y;
    if (s_mediaCut > 0) {
        float& p = Vertical() ? y : x;
        if (p >= s_mediaCutAt - 0.01f) p -= s_mediaCut;
    }
    return RectF(s_L.freeX + x * u, s_L.freeY + y * u, b.w * u, b.h * u);
}

RectF FreeRect(int item) { return FreeToActual(BoxNow(item)); }

bool FreePresentNow(const Layout& L, int item) {
    if (item == kFreeLevels) return RowSliderCount() > 0;
    if (item == kFreeRadios) return s_radioCount > 0;
    if (item == kModWindows) return WindowsShown();
    if (item == kModStart) return StartShown();
    return BaseLen(L, item) > 0;
}

// 模块里的东西按原大小排在哪（开始按钮、窗口格子不用）
RectF FreeBaseRect(const Layout& L, int m) {
    bool v = Vertical();
    switch (m) {
        case kModTray: {
            PointF o = TrayOrigin();
            return v ? RectF(o.X, o.Y, L.tile, L.trayW) : RectF(o.X, o.Y, L.trayW, L.tile);
        }
        case kModMedia: return MediaLayout().cover;
        // 输入法、电量、时钟竖排时画在比格子宽一点的地方（到面板的边距里），按格子那么宽算（中心一样）
        case kModIme: return v ? RectF(L.colX, L.imeY, L.tile, L.imeH) : ExtraRect(kExtraIme);
        case kModBattery: return v ? RectF(L.colX, L.battY, L.tile, L.battH) : ExtraRect(kExtraBattery);
        case kModClock: return v ? RectF(L.colX, L.clockY, L.tile, L.clockH) : RectF(L.clockX, L.tileY, L.clockW, L.tile);
        case kModVolume:
        case kModBright: return s_sliders[m == kModVolume ? 0 : 1].box;
        default: return RectF();
    }
}

// 一样东西原来（按顺序排、100% 大小）有多大，单位见 FreeUnit
SizeF NaturalSize(const Layout& L, int item) {
    float u = FreeUnit();
    bool v = Vertical();
    auto oriented = [&](float along, float across) { return v ? SizeF(across / u, along / u) : SizeF(along / u, across / u); };
    switch (item) {
        case kFreeLevels: return v ? oriented(Px(128), L.tile) : oriented(Px(RowSliderCount() == 2 ? 360.0f : 280.0f), Px(34));
        case kFreeRadios: {
            int n = std::max(1, s_radioCount);
            float along = n * (v ? L.radioH : L.radioW) + (n - 1) * L.radioGap;
            return oriented(along, v ? L.radioW : L.radioH);
        }
        case kModStart: return oriented(L.tile, L.tile);
        case kModWindows: {
            int n = ItemCount();
            return oriented(n == 0 ? L.emptyW : std::min(n, 6) * (L.tile + L.gap) - L.gap, L.tile);
        }
        case kModTray: {  // 按设置里的样式；一行大图标至少两倍长（不然又成了小图标堆叠，见 TrayStyleNow）
            if (s_look.trayStyle != kTrayRow) return oriented(L.tile, L.tile);
            float cell = L.tile * 40 / 48;  // 一行大图标的格子沿排列方向的长度（见 ComputeSequence）
            return oriented(std::max(2 * L.tile, std::clamp(TrayCells(), 1, kMaxTrayRow) * cell), L.tile);
        }
        case kModVolume:
        case kModBright: return SizeF(Px(kPillW) / u, L.tile / u);
        default: {
            RectF r = FreeBaseRect(L, item);
            return SizeF(r.Width / u, r.Height / u);
        }
    }
}

// 框最小多小：一般是原来的一半；开始按钮、窗口格子、托盘（一行大图标时也能缩回堆叠）半个格子见方；调节条那一行要放得下图标
SizeF MinBoxSize(const Layout& L, int item) {
    float u = FreeUnit();
    if (item == kModStart || item == kModWindows || item == kModTray) return SizeF(L.tile / 2 / u, L.tile / 2 / u);
    if (item == kFreeLevels) return SizeF(Px(RowSliderCount() == 2 ? 48.0f : 34.0f) / u, Px(34) / u);
    SizeF n = NaturalSize(L, item);
    float least = Px(14) / u;
    return SizeF(std::max(least, n.Width / 2), std::max(least, n.Height / 2));
}

// a 往外扩 pad 以后和 b 叠在一起（只挨着不算）
bool BoxesOverlap(const FreeBox& a, const FreeBox& b, float pad) {
    const float e = 0.01f;
    return a.x - pad < b.x + b.w - e && b.x < a.x + a.w + pad - e && a.y - pad < b.y + b.h - e && b.y < a.y + a.h + pad - e;
}

// 放在 box 会不会和别的（这次有的）叠在一起。self：它自己，不算
bool Collides(const ModuleSet& mods, const bool* present, const FreeBox& box, int self, float pad = 0) {
    for (int i = 0; i < kFreeItems; ++i)
        if (i != self && present[i] && mods.box[i].w > 0 && BoxesOverlap(box, mods.box[i], pad)) return true;
    return false;
}

bool Collides(const FreeBox& box, int self, float pad = 0) { return Collides(Mods(), s_freePresent, box, self, pad); }

bool InCanvas(const ModuleSet& mods, const FreeBox& b) {
    const float e = 0.01f;
    return b.x >= -e && b.y >= -e && b.x + b.w <= mods.freeW + e && b.y + b.h <= mods.freeH + e;
}

// 离 want 最近、在区域里、不和别的叠在一起的位置（差不多近时挑和别的隔开一点的）；没有返回 w 为 0 的。
// 最近的空位每个方向上要么就是想放的位置，要么贴着区域的边或者别的框的边，只要试这些
FreeBox FindSpot(const ModuleSet& mods, const bool* present, const FreeBox& want, int self) {
    std::vector<float> xs = {want.x, 0, mods.freeW - want.w}, ys = {want.y, 0, mods.freeH - want.h};
    for (int i = 0; i < kFreeItems; ++i) {
        const FreeBox& o = mods.box[i];
        if (i == self || !present[i] || o.w <= 0) continue;
        for (float g : {0.0f, kFreeGap}) {
            xs.insert(xs.end(), {o.x - want.w - g, o.x + o.w + g});
            ys.insert(ys.end(), {o.y - want.h - g, o.y + o.h + g});
        }
        xs.insert(xs.end(), {o.x, o.x + o.w - want.w});
        ys.insert(ys.end(), {o.y, o.y + o.h - want.h});
    }
    FreeBox best[2];
    float bestD[2] = {FLT_MAX, FLT_MAX};
    for (int pass = 0; pass < 2; ++pass) {
        float pad = pass == 0 ? kFreeGap - 0.05f : 0;
        for (float x : xs)
            for (float y : ys) {
                FreeBox b{x, y, want.w, want.h};
                float d = std::hypot(x - want.x, y - want.y);
                if (d < bestD[pass] && InCanvas(mods, b) && !Collides(mods, present, b, self, pad)) {
                    best[pass] = b;
                    bestD[pass] = d;
                }
            }
    }
    if (best[0].w > 0 && bestD[0] <= bestD[1] + 2 * kFreeGap) return best[0];
    return best[1];
}

FreeBox FindSpot(const FreeBox& want, int self) { return FindSpot(Mods(), s_freePresent, want, self); }

// 这次有的东西都要有个放得下的框：上次的框出了区域就挪回来（比区域还大就缩小），和别的叠在一起就挪到最近的空位
// （设置窗口里打开了一样东西、区域改小了以后会这样）。还没放过的（第一次有）按原来的大小找个空位：调节条那一行放左下角、
// Wi-Fi 蓝牙放右下角、别的放在最后面（横排的右头、竖排的下头），挑最近的空位；哪儿都放不下就把区域加长，放在最后
void PlaceMissing(const Layout& L) {
    ModuleSet& mods = Mods();
    bool v = Vertical();
    for (int item = 0; item < kFreeItems; ++item) {
        FreeBox& b = mods.box[item];
        if (!s_freePresent[item]) continue;
        if (b.w > 0) {
            float k = std::min({1.0f, mods.freeW / b.w, mods.freeH / b.h});
            b.w *= k;
            b.h *= k;
            b.x = std::clamp(b.x, 0.0f, mods.freeW - b.w);
            b.y = std::clamp(b.y, 0.0f, mods.freeH - b.h);
            if (Collides(b, item)) b = FindSpot(b, item);
            if (b.w > 0) continue;
        }
        SizeF n = NaturalSize(L, item);
        float thick = v ? mods.freeW : mods.freeH, need = v ? n.Width : n.Height;
        if (need > thick) {  // 比区域还厚：按比例缩到放得下
            n.Width *= thick / need;
            n.Height *= thick / need;
        }
        FreeBox want{0, 0, n.Width, n.Height};
        if (item == kFreeLevels) {
            want.y = mods.freeH - n.Height;
        } else if (item == kFreeRadios) {
            want.x = mods.freeW - n.Width;
            want.y = mods.freeH - n.Height;
        } else if (v) {
            want.x = (mods.freeW - n.Width) / 2;
            want.y = mods.freeH - n.Height;
        } else {
            want.x = mods.freeW - n.Width;
            want.y = (mods.freeH - n.Height) / 2;
        }
        FreeBox spot = FindSpot(want, item);
        if (spot.w <= 0) {
            if (v) {
                spot = {(mods.freeW - n.Width) / 2, mods.freeH + kFreeGap, n.Width, n.Height};
                mods.freeH += kFreeGap + n.Height;
            } else {
                spot = {mods.freeW + kFreeGap, (mods.freeH - n.Height) / 2, n.Width, n.Height};
                mods.freeW += kFreeGap + n.Width;
            }
        }
        mods.box[item] = spot;
    }
}

// 媒体开着却没在放：它那一段（连着它和前后东西之间多出来的空）不占地方，后面的往前挪、面板短一截；
// 放歌时它回到原来的框里，面板加长。只去掉沿排列方向没被别的东西占着的那段空当（两行时它上下有别的就不动）
void CutMediaRoom() {
    s_mediaCutAt = s_mediaCut = 0;
    const ModuleSet& mods = Mods();
    const FreeBox& m = mods.box[kModMedia];
    if (!mods.media || s_editing || s_freePresent[kModMedia] || m.w <= 0 || m.h <= 0) return;
    bool v = Vertical();
    float total = v ? mods.freeH : mods.freeW, a = v ? m.y : m.x, b = a + (v ? m.h : m.w);
    std::vector<std::pair<float, float>> spans;  // 别的东西沿排列方向占的段
    for (int i = 0; i < kFreeItems; ++i) {
        const FreeBox& o = mods.box[i];
        if (i == kModMedia || !s_freePresent[i] || o.w <= 0) continue;
        float at = v ? o.y : o.x;
        spans.push_back({at, at + (v ? o.h : o.w)});
    }
    if (spans.empty()) return;
    std::sort(spans.begin(), spans.end());
    // 没被别的占着、和媒体叠得最多的那段空当 [g0, g1]
    float best = 0.5f, g0 = 0, g1 = 0, reach = 0;
    auto consider = [&](float lo, float hi) {
        float overlap = std::min(hi, b) - std::max(lo, a);
        if (overlap > best) {
            best = overlap;
            g0 = lo;
            g1 = hi;
        }
    };
    for (const auto& [lo, hi] : spans) {
        if (lo > reach) consider(reach, lo);
        reach = std::max(reach, hi);
    }
    if (total > reach) consider(reach, total);
    if (g1 <= g0) return;
    float cut;
    if (g0 <= 0) cut = g1 - std::max(0.0f, a);             // 在最前面：前面留的空不变
    else if (g1 >= total) cut = std::min(b, total) - g0;  // 在最后面：后面留的空不变
    else cut = (g1 - g0) - std::max(0.0f, std::min(a - g0, g1 - b));  // 中间：前后两个空当留小的那个
    if (cut <= 0.5f) return;
    s_mediaCutAt = g1;
    s_mediaCut = cut;
}

// 按顺序排好以后（ComputeSequence），把各样东西挪到自由布局里它的框里
void ApplyFreeLayout(Layout& L) {
    bool v = Vertical();
    ModuleSet& mods = Mods();
    for (int i = 0; i < kFreeItems; ++i) s_freePresent[i] = FreePresentNow(L, i);
    PlaceMissing(L);
    CutMediaRoom();
    float u = FreeUnit();
    // 面板：那块区域加上四周的边距（横排时还有标题那一行）
    L.panelW = 2 * L.pad + (mods.freeW - (v ? 0 : s_mediaCut)) * u;
    L.panelH = 2 * L.pad + L.titleH + (mods.freeH - (v ? s_mediaCut : 0)) * u;
    L.panelX = v ? (s_edge == kEdgeLeft ? L.margin : L.bubbleW + L.margin) : L.margin;
    L.panelY = v ? L.margin : L.margin + L.topGap;
    L.freeX = L.panelX + L.pad;
    L.freeY = L.panelY + L.pad + L.titleH;
    L.sepCount = 0;
    L.rowH = v ? mods.freeW * u : mods.freeH * u;
    // 各模块沿排列方向的起点、长度和中线记成它的框（编辑模式、标题的小牌子用）
    for (int m = 0; m < kModuleCount; ++m) {
        L.modPos[m] = L.modLen[m] = 0;
        if (!s_freePresent[m]) continue;
        RectF B = FreeRect(m);
        L.modPos[m] = v ? B.Y : B.X;
        L.modLen[m] = v ? B.Height : B.Width;
        L.modC[m] = v ? B.X + B.Width / 2 : B.Y + B.Height / 2;
    }

    // 开始按钮：框里最大的正方形
    RectF B = FreeRect(kModStart);
    float t = std::max(1.0f, std::min(B.Width, B.Height));
    L.modK[kModStart] = t / L.tile;
    L.modPos[kModStart] = v ? B.Y + (B.Height - t) / 2 : B.X + (B.Width - t) / 2;
    L.modLen[kModStart] = t;

    // 窗口格子：框有多粗格子就多大（不超过框的长度），长度放得下几个就显示几个，在框里居中
    B = FreeRect(kModWindows);
    float along = v ? B.Height : B.Width, start = v ? B.Y : B.X;
    int n = ItemCount();
    t = std::max(1.0f, std::min(v ? B.Width : B.Height, along));
    L.modK[kModWindows] = t / L.tile;
    L.wTile = t;
    L.wGap = L.gap * t / L.tile;
    s_visible = n == 0 ? 0 : std::clamp(static_cast<int>((along + L.wGap) / (t + L.wGap) + 0.001f), 1, n);
    L.tilesLen = n == 0 ? along : s_visible * (t + L.wGap) - L.wGap;
    L.itemsW = along;
    (v ? L.itemsY : L.itemsX) = start;
    (v ? L.tilesY : L.tilesX) = start + (along - L.tilesLen) / 2;

    // 别的模块：整个放大缩小到框里最大、放在正中
    for (int m = 0; m < kModuleCount; ++m) {
        if (LaidActual(m) || !s_freePresent[m]) continue;
        B = FreeRect(m);
        if (m == kModTray && (s_trayStyle == kTrayRow || g_settings.trayColumns) && TrayCells() > 0) {
            float cell = v ? L.cellH : L.cellW, k = (v ? B.Width : B.Height) / L.tile;
            int fits = static_cast<int>((v ? B.Height : B.Width) / std::max(0.01f, cell * k) + 0.01f);
            int limit = g_settings.trayColumns ? g_settings.trayColumns : kMaxFreeTray;
            if (s_trayStyle == kTrayStacked) limit = std::min(limit, (TrayCells() + 1) / 2);
            s_trayRowMax = std::clamp(fits, 1, limit);
            L.trayW = std::min(TrayCells(), s_trayRowMax) * cell;
            s_trayFirst = std::clamp(s_trayFirst, 0, std::max(0, TrayCells() - s_trayRowMax));
        }
        if (PillModule(m)) {  // 胶囊样式的音量、亮度：框横着长就横着放，按框的窄边定粗细，长边拉满
            Slider& sl = s_sliders[m == kModVolume ? 0 : 1];
            bool across = B.Width > B.Height;
            float w = Px(kPillW), k = std::max(0.02f, std::min(B.Width, B.Height) / w);
            float len = (across ? B.Width : B.Height) / k, x = sl.box.X, y = sl.box.Y;
            MakeCapsule(sl, across ? RectF(x, y, len, w) : RectF(x, y, w, len), !across);
            L.modK[m] = k;
            L.modT[m] = PointF(B.X - x * k, B.Y - y * k);
            continue;
        }
        RectF base = FreeBaseRect(L, m);
        float k = std::max(0.02f, std::min(B.Width / std::max(0.5f, base.Width), B.Height / std::max(0.5f, base.Height)));
        L.modK[m] = k;
        L.modT[m] = PointF(B.X + (B.Width - base.Width * k) / 2 - base.X * k, B.Y + (B.Height - base.Height * k) / 2 - base.Y * k);
    }

    // 调节条那一行：框横着长就横着排（各占一段），竖着长就竖着排（各占一列，图标在下面）
    if (s_freePresent[kFreeLevels]) {
        B = FreeRect(kFreeLevels);
        int idx[2], cnt = 0;
        for (int i = 0; i < 2; ++i)
            if (RowSlider(i)) idx[cnt++] = i;
        for (int k = 0; k < cnt; ++k) {
            Slider& sl = s_sliders[idx[k]];
            bool capsule = s_sliderPill[idx[k]];  // 胶囊样式（侧边时才在这一行）：粗细不超过 kPillW
            if (B.Width >= B.Height) {
                float gap = Px(16), seg = (B.Width - (cnt - 1) * gap) / cnt, x0 = B.X + k * (seg + gap), x1 = x0 + seg;
                float cy = B.Y + B.Height / 2, icon = Px(30);
                sl = Slider{RectF(x0, cy - icon / 2, icon, icon), x0 + icon + Px(10), x1 - Px(10), cy};
                float thickness = std::min(B.Height, Px(kPillW));
                if (capsule) MakeCapsule(sl, RectF(x0, cy - thickness / 2, seg, thickness), false);
            } else {
                float icon = Px(24), cx = B.X + B.Width * (2 * k + 1) / (2 * cnt), iconY = B.GetBottom() - icon;
                sl = Slider{RectF(cx - icon / 2, iconY, icon, icon), iconY - Px(10), B.Y + Px(10), cx};
                sl.vertical = true;
                float thickness = std::max(1.0f, std::min(B.Width / cnt - Px(6), Px(kPillW)));
                if (capsule) MakeCapsule(sl, RectF(cx - thickness / 2, B.Y, thickness, B.Height), true);
            }
        }
    }
    // Wi-Fi 蓝牙：框横着长就排一行，竖着长就排一列，平分框的长度
    if (s_freePresent[kFreeRadios] && s_radioCount > 0) {
        B = FreeRect(kFreeRadios);
        bool row = B.Width >= B.Height;
        float each = ((row ? B.Width : B.Height) - (s_radioCount - 1) * L.radioGap) / s_radioCount;
        for (int k = 0; k < s_radioCount; ++k) {
            float at = k * (each + L.radioGap);
            s_radioRects[k] = row ? RectF(B.X + at, B.Y, each, B.Height) : RectF(B.X, B.Y + at, B.Width, each);
        }
    }

    if (v) {
        s_width = static_cast<int>(std::ceil(L.panelW + 2 * L.margin + L.bubbleW));
        s_height = static_cast<int>(std::ceil(L.panelH + 2 * L.margin));
    } else {
        s_width = static_cast<int>(std::ceil(L.panelW + 2 * L.margin));
        s_height = static_cast<int>(std::ceil(L.panelH + L.margin + L.topGap + L.bottomGap));
    }
    L.radius = std::min(Px(static_cast<float>(PopupRadius())), std::min(L.panelW, L.panelH) / 2);
}

// 鼠标所指的托盘格子的标题；堆叠又不止一页时带上第几页
std::wstring TrayTitle(int i) {
    std::wstring name = i >= 0 && i < TrayCells() ? s_tray[i].name : L"";
    if (i >= 0 && i < TrayCells()) {
        const auto& app = s_tray[i];
        if (!app.label.empty()) name = app.label;
        else if (!name.empty() && app.ordinal) name += L" (" + std::to_wstring(app.ordinal) + L")";
        if (!app.group.empty()) name = app.group + L" · " + name;
    }
    if (TrayPages() <= 1) return name;
    if (name.empty()) return TrF(L"第 %d/%d 页", s_trayPage + 1, TrayPages());
    return TrF(L"%ls（第 %d/%d 页）", name.c_str(), s_trayPage + 1, TrayPages());
}

double TrayFlipT() { return s_flipFrom < 0 || !AnimationsOn() ? 1.0 : std::min(1.0, (NowMs() - s_flipStart) / kFlipMs); }
bool TrayFlipping() { return TrayFlipT() < 1.0; }

void EnsureVisible(int index) {
    if (index <= 0) return;
    int i = index - 1;
    if (i < s_first) s_first = i;
    else if (i >= s_first + s_visible) s_first = i - s_visible + 1;
}

// ---- 高亮块 ----

// 跟着鼠标所指 / 键盘选中的格子走；刚出现时直接到位，之后在格子之间滑动
void SyncPill() {
    int shown = s_hover >= 0 ? s_hover : s_sel;
    if (shown < 0 || shown > ItemCount() || !IsTileVisible(shown) || s_editing) {  // 编辑模式里格子点不了，不显示
        s_pillIndex = -1;
        return;
    }
    RectF r = TileRect(shown);
    PointF at(r.X, r.Y);
    if (s_pillIndex < 0) {
        s_pillAt = s_pillFrom = s_pillTo = at;
    } else if (!at.Equals(s_pillTo)) {
        s_pillFrom = s_pillAt;
        s_pillTo = at;
        s_pillStart = NowMs();
    }
    s_pillIndex = shown;
}

bool PillMoving() { return s_pillIndex >= 0 && !s_pillAt.Equals(s_pillTo); }

void AdvancePill(double now) {
    if (!PillMoving()) return;
    double t = AnimationsOn() ? std::min(1.0, (now - s_pillStart) / kPillMs) : 1.0;
    double e = 1 - std::pow(1 - t, 3.0);
    auto mix = [&](float a, float b) { return static_cast<float>(a + (b - a) * e); };
    s_pillAt = t >= 1 ? s_pillTo : PointF(mix(s_pillFrom.X, s_pillTo.X), mix(s_pillFrom.Y, s_pillTo.Y));
}

// ---- 绘制 ----

void FillRound(Graphics& g, const RectF& r, float radius, const Color& c) {
    GraphicsPath p;
    AddRoundRect(p, r, radius);
    SolidBrush b(c);
    g.FillPath(&b, &p);
}

// 带一层淡阴影的文字，在花哨的背景上也看得清
void DrawLabel(Graphics& g, const wchar_t* text, const Font& font, const RectF& rect, const StringFormat& format,
               const Color& color) {
    if (!Win11Style()) {  // Win11 原版的底色浓，不用阴影
        RectF shadowRect = rect;
        shadowRect.Offset(0, std::max(1.0f, Px(1)));
        SolidBrush shadow(Colors().textShadow);
        g.DrawString(text, -1, &font, shadowRect, &format, &shadow);
    }
    SolidBrush brush(color);
    g.DrawString(text, -1, &font, rect, &format, &brush);
}

// 格子里各种底色块的圆角：跟着面板的圆角变（面板方一点，块也方一点）；Win11 原版和系统任务栏的按钮一样是 4
float PillRadius() { return Win11Style() ? Px(4) : std::clamp(s_L.radius * 0.65f, Px(4), Px(15)); }

// 高亮块：一颗小玻璃珠，上亮下暗，带一圈细亮边。Win11 原版是平的一块，和系统任务栏鼠标指着的按钮一样
void DrawPill(Graphics& g) {
    if (s_pillIndex < 0) return;
    const Palette& pal = Colors();
    RectF r = TileRect(s_pillIndex);
    r.X = s_pillAt.X;
    r.Y = s_pillAt.Y;
    r.Inflate(-0.5f, -0.5f);
    GraphicsPath path;
    AddRoundRect(path, r, PillRadius());
    if (Win11Style()) {
        bool light = ToneLight();
        SolidBrush fill(light ? Color(165, 255, 255, 255) : Color(24, 255, 255, 255));
        g.FillPath(&fill, &path);
        Pen rim(light ? Color(20, 0, 0, 0) : Color(14, 255, 255, 255), std::max(1.0f, Px(1)));
        g.DrawPath(&rim, &path);
        return;
    }
    PointF top(0, r.Y - 1), bottom(0, r.Y + r.Height + 1);
    const bool light = ToneLight();
    LinearGradientBrush fill(top, bottom, light ? Color(152, 255, 255, 255) : pal.pillTop,
                             light ? Color(60, 155, 178, 208) : pal.pillBottom);
    g.FillPath(&fill, &path);
    DrawLiquidRim(g, path, r, s_scale, light, pal.pillRim);
}

// 在任务栏上闪着（来了消息）的窗口用的橙色
Color UrgentColor(BYTE alpha = 255) { return ToneLight() ? Color(alpha, 235, 115, 0) : Color(alpha, 255, 150, 40); }

bool IsUrgentItem(int i) {
    const Tile& item = s_items[i];
    if (item.windows.empty()) return item.hwnd && Attention_IsUrgent(item.hwnd);
    return std::any_of(item.windows.begin(), item.windows.end(), Attention_IsUrgent);
}

// 别的屏幕上的窗口：格子右上角一个小圆，写着它在第几块屏幕（和设置里“屏幕 2”的编号一样）
void DrawScreenBadge(Graphics& g, const RectF& tile, HWND hwnd) {
    if (!hwnd || !g_settings.markScreens || GetSystemMetrics(SM_CMONITORS) < 2) return;
    HMONITOR m = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    int number = m == s_monitor ? 0 : MonitorNumber(m);
    if (number <= 0) return;
    bool light = ToneLight();
    float d = std::max(Px(14), tile.Width * 0.3f);
    RectF r(tile.X + tile.Width - d - Px(1), tile.Y + Px(1), d, d);
    FillRound(g, r, d / 2, light ? Color(235, 255, 255, 255) : Color(235, 48, 48, 54));
    GraphicsPath rim;
    AddRoundRect(rim, r, d / 2);
    Pen pen(light ? Color(40, 0, 0, 0) : Color(60, 255, 255, 255), std::max(1.0f, Px(1)));
    g.DrawPath(&pen, &rim);
    Font font(s_fontFamily.get(), d * 0.6f, FontStyleBold, UnitPixel);
    StringFormat format(StringFormatFlagsNoWrap);
    format.SetAlignment(StringAlignmentCenter);
    format.SetLineAlignment(StringAlignmentCenter);
    SolidBrush brush(Colors().text);
    std::wstring text = std::to_wstring(number);
    g.DrawString(text.c_str(), -1, &font, r, &format, &brush);
}

float s_lens = 0, s_lensAmount = 0;
double s_lensAt = 0;
bool UpdateLens(double now) {
    const bool enabled = g_settings.extra.magnify && !SavingPower() && !s_editing && !s_preview;
    const bool hover = enabled && s_hover > 0 && s_iconPress.index < 0;
    const float target = hover ? static_cast<float>(s_hover) : s_lens;
    const float amount = hover ? 1.0f : 0.0f;
    if (amount == s_lensAmount && target == s_lens) return false;
    if (!s_lensAmount) s_lens = target;
    const float t = enabled && AnimationsOn() ?
        static_cast<float>(1 - std::exp(-std::clamp(now - s_lensAt, 4.0, 22.0) / 48)) : 1.0f;
    s_lensAt = now;
    s_lens += (target - s_lens) * t;
    s_lensAmount += (amount - s_lensAmount) * t;
    if (std::abs(target - s_lens) < .01f) s_lens = target;
    if (std::abs(amount - s_lensAmount) < .01f) s_lensAmount = amount;
    return true;
}

void DrawTile(Graphics& g, int idx) {
    if (s_iconPress.window && s_iconPress.hasDragImage && s_iconPress.index + 1 == idx) return;
    const Palette& pal = Colors();
    RectF r = TileRect(idx);
    float cx = r.X + r.Width / 2, cy = r.Y + r.Height / 2;
    float glyph = GlyphK();
    if (idx == 0) {
        // Windows 标志（跟着格子大小变）
        float sq = r.Width / 6 * glyph, gap = r.Width / 24 * glyph;
        float x0 = cx - sq - gap / 2, y0 = cy - sq - gap / 2;
        SolidBrush b(pal.accent);
        g.FillRectangle(&b, x0, y0, sq, sq);
        g.FillRectangle(&b, x0 + sq + gap, y0, sq, sq);
        g.FillRectangle(&b, x0, y0 + sq + gap, sq, sq);
        g.FillRectangle(&b, x0 + sq + gap, y0 + sq + gap, sq, sq);
        return;
    }

    const Tile& item = s_items[idx - 1];
    bool urgent = IsUrgentItem(idx - 1);
    if (s_lensAmount > 0) {
        const float d = std::abs(idx - s_lens);
        glyph *= 1 + s_lensAmount * .48f * std::max(0.0f, 1 - d / 1.8f);
    }
    if (urgent) {  // 和系统任务栏上闪烁的按钮一样垫一块橙色的底
        RectF bg = r;
        bg.Inflate(-0.5f, -0.5f);
        FillRound(g, bg, PillRadius(), UrgentColor(ToneLight() ? 70 : 80));
    }
    float step = item.windows.empty() ? 0.0f : std::min(Px(4), r.Width * 0.10f);
    float is = std::max(1.0f, std::min(r.Width / 2 * glyph, r.Width - Px(2) - step));
    RectF iconRect(cx - is / 2, cy - is / 2, is, is);
    if (step > 0) {
        iconRect.Offset(-step / 2, step / 2);
        RectF back = iconRect;
        back.Offset(step, -step);
        float radius = std::min(Px(5), is / 4);
        FillRound(g, back, radius, pal.accent);
        FillRound(g, iconRect, radius, ToneLight() ? Color(255, 250, 250, 252) : Color(255, 43, 43, 49));
        float inset = std::min(Px(2), is / 8);
        iconRect.Inflate(-inset, -inset);
    }
    if (item.icon) g.DrawImage(item.icon.get(), iconRect);
    else if (item.launch.rfind(L"=", 0) == 0) {
        FillRound(g, iconRect, Px(4), pal.accent);
        SolidBrush mark(OnAccent());
        for (float offset : {-0.12f, 0.12f})
            g.FillRectangle(&mark, cx-is*.28f, cy+is*offset-is*.044f, is*.56f, is*.088f);
    } else {
        FillRound(g, iconRect, Px(4), pal.separator);
        if (!item.title.empty() && s_fontFamily) {
            Font font(s_fontFamily.get(), is * .56f, FontStyleRegular, UnitPixel);
            StringFormat center(StringFormatFlagsNoWrap);
            center.SetAlignment(StringAlignmentCenter);
            center.SetLineAlignment(StringAlignmentCenter);
            SolidBrush ink(pal.text);
            const int count = item.title.size() > 1 && IS_SURROGATE_PAIR(item.title[0], item.title[1]) ? 2 : 1;
            g.DrawString(item.title.c_str(), count, &font, iconRect, &center, &ink);
        }
    }
    if (urgent && g_settings.extra.badges) {
        const float d = std::max(4.0f, is * .33f);
        RectF mark(iconRect.GetRight() - d * .7f, iconRect.Y - d * .2f, d, d);
        FillRound(g, mark, d / 2, Color(255,224,55,65));
    }
    if (item.windows.empty()) DrawScreenBadge(g, r, item.hwnd);

    // 和 Win11 任务栏一样：当前窗口是一条长的强调色短线，其它打开的窗口是短点，没运行的固定应用没有。
    // 竖排时竖着画在靠屏幕边的那一侧
    float len = item.active || urgent ? Px(16) : Px(6);
    RectF bar(cx - len / 2, r.Y + r.Height - Px(6), len, Px(3));
    if (Vertical()) bar = RectF(s_edge == kEdgeLeft ? r.X + Px(3) : r.X + r.Width - Px(6), cy - len / 2, Px(3), len);
    if (urgent) FillRound(g, bar, Px(1.5f), UrgentColor());
    else if (item.active) FillRound(g, bar, Px(1.5f), pal.accent);
    else if (item.hwnd) {
        const bool allMinimized = item.windows.empty() ? IsIconic(item.hwnd) != FALSE :
            std::all_of(item.windows.begin(), item.windows.end(), [](HWND hwnd) { return IsIconic(hwnd) != FALSE; });
        if (!allMinimized) FillRound(g, bar, Px(1.5f), pal.running);
        else {
            Pen ring(pal.running, std::max(1.0f, Px(1)));
            g.DrawEllipse(&ring, bar.X + bar.Width/2 - Px(2), bar.Y + bar.Height/2 - Px(2), Px(4), Px(4));
        }
    }
}

// ---- 音量和亮度 ----

bool SliderEnabled(int which) { return which == 0 ? s_hasVolume : s_brightness >= 0; }

float SliderValue(int which) {
    if (which == 0) return s_hasVolume ? s_volume : 0;
    return s_brightness >= 0 ? s_brightness / 100.0f : 0;
}

// 亮度条同时调所有屏幕（设置里打开了，而且接着不止一块屏）
bool AllBrightness() { return g_settings.brightnessAllScreens && GetSystemMetrics(SM_CMONITORS) > 1; }

std::wstring SliderText(int which) {
    if (which == 0) {
        if (!s_hasVolume) return Tr(L"没有可用的播放设备");
        if (s_muted) return Tr(L"已静音（点喇叭取消）");
        return TrF(L"音量 %d%%", static_cast<int>(std::lround(s_volume * 100)));
    }
    if (s_brightness == -2) return Tr(L"正在读取亮度…");
    if (s_brightness < 0) return Tr(L"这块屏幕不支持调节亮度");
    return TrF(AllBrightness() ? L"所有屏幕亮度 %d%%" : L"亮度 %d%%", s_brightness);
}

void RefreshVolume() { s_hasVolume = Volume_Get(s_volume, s_muted); }

// 按设置定下这次显示哪几根调节条、哪几根竖着放在图标那一行；query：刚显示出来的去读一下现在的音量、亮度
void SyncSliders(bool query) {
    const ModuleSet& mods = Mods();
    bool was[2] = {s_sliderOn[0], s_sliderOn[1]};
    s_sliderOn[0] = mods.volume && !s_compact;
    s_sliderOn[1] = mods.brightness && !s_compact;
    s_sliderPill[0] = mods.volumeCapsule;
    s_sliderPill[1] = mods.brightCapsule;
    if (query && s_sliderOn[0] && !was[0]) RefreshVolume();
    if (query && s_sliderOn[1] && !was[1]) Brightness_Query(s_hwnd, s_monitor);
}

void RememberBrightness(HMONITOR monitor, int value) {
    for (auto& known : s_knownBrightness)
        if (known.first == monitor) {
            known.second = value;
            return;
        }
    s_knownBrightness.push_back({monitor, value});
}

void Redraw();

void SetSlider(int which, float value) {
    value = std::max(0.0f, std::min(value, 1.0f));
    if (which == 0) {
        if (!s_hasVolume) return;
        s_volume = value;
        s_muted = false;
        Volume_Set(value);
    } else {
        if (s_brightness < 0) return;
        int percent = static_cast<int>(std::lround(value * 100));
        if (percent == s_brightness) return;
        s_brightness = percent;
        s_brightnessEdited = true;
        std::vector<HMONITOR> screens = AllBrightness() ? MonitorsInOrder() : std::vector<HMONITOR>{s_monitor};
        for (HMONITOR m : screens) {
            Brightness_Set(m, percent);
            // 别的屏幕只更新读到过的：没读过、调不了的不记，不然在那块屏上弹出时先显示一根能拖的调节条
            bool known = m == s_monitor;
            for (const auto& k : s_knownBrightness) known = known || k.first == m;
            if (known) RememberBrightness(m, percent);
        }
    }
    Redraw();
}

// 按鼠标位置（客户区坐标）设调节条
void SetSliderAt(int which, int x, int y) {
    const Slider& sl = s_sliders[which];
    float span = sl.a1 - sl.a0;
    if (std::fabs(span) < 1) return;
    PointF p(static_cast<REAL>(x), static_cast<REAL>(y));
    if (sl.pill) p = ModToBase(PillModuleOf(which), p.X, p.Y);  // 单独的模块按原大小排
    SetSlider(which, ((sl.vertical ? p.Y : p.X) - sl.a0) / span);
}

// 滚轮一格 2%，和系统音量一样
void NudgeSlider(int which, int steps) {
    float v = SliderValue(which) * 50 + steps;
    SetSlider(which, std::round(v) / 50);
}

void RoundCaps(Pen& pen) {
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    pen.SetLineJoin(LineJoinRound);
}

// 喇叭：音量越大声波越多，静音时画一个叉
void DrawSpeaker(Graphics& g, const RectF& box, const Color& c) {
    float u = Px(1);
    float cx = box.X + box.Width / 2 - 2.25f * u, cy = box.Y + box.Height / 2;
    PointF body[6] = {PointF(cx - 6 * u, cy - 2.5f * u), PointF(cx - 2.5f * u, cy - 2.5f * u),
                      PointF(cx + 1.5f * u, cy - 6.5f * u), PointF(cx + 1.5f * u, cy + 6.5f * u),
                      PointF(cx - 2.5f * u, cy + 2.5f * u), PointF(cx - 6 * u, cy + 2.5f * u)};
    SolidBrush brush(c);
    g.FillPolygon(&brush, body, 6);
    Pen pen(c, 1.5f * u);
    RoundCaps(pen);
    if (!s_hasVolume || s_muted) {
        float x = cx + 5 * u, d = 2.5f * u;
        g.DrawLine(&pen, x, cy - d, x + 2 * d, cy + d);
        g.DrawLine(&pen, x, cy + d, x + 2 * d, cy - d);
        return;
    }
    int waves = s_volume <= 0.005f ? 0 : s_volume < 0.34f ? 1 : s_volume < 0.67f ? 2 : 3;
    for (int i = 0; i < waves; ++i) {
        float r = (4.5f + 3.2f * i) * u, ax = cx + 0.5f * u;
        g.DrawArc(&pen, ax - r, cy - r, 2 * r, 2 * r, -45.0f, 90.0f);
    }
}

// 太阳：一个圆圈加八道光
void DrawSun(Graphics& g, const RectF& box, const Color& c) {
    float u = Px(1);
    float cx = box.X + box.Width / 2, cy = box.Y + box.Height / 2, r = 3.5f * u;
    Pen pen(c, 1.5f * u);
    RoundCaps(pen);
    g.DrawEllipse(&pen, cx - r, cy - r, 2 * r, 2 * r);
    for (int k = 0; k < 8; ++k) {
        float a = k * 3.14159265f / 4, dx = std::cos(a), dy = std::sin(a);
        g.DrawLine(&pen, cx + dx * 6 * u, cy + dy * 6 * u, cx + dx * 8.2f * u, cy + dy * 8.2f * u);
    }
}

// 胶囊：一根圆头的槽，从图标那头（竖着是下面、横着是左边）往另一头填强调色（填到的地方图标是强调色上的颜色）
void DrawCapsule(Graphics& g, int which, bool hot) {
    const Palette& pal = Colors();
    const Slider& sl = s_sliders[which];
    bool enabled = SliderEnabled(which);
    const RectF& box = sl.box;
    float t = sl.vertical ? box.Width : box.Height;
    GraphicsPath path;
    AddRoundRect(path, box, t / 2);
    SolidBrush back(pal.track);
    g.FillPath(&back, &path);
    if (hot && enabled) {
        SolidBrush glow(pal.pillTop);
        g.FillPath(&glow, &path);
    }
    float pos = sl.a0;
    bool dim = which == 0 && s_muted;
    if (enabled) {
        pos = sl.a0 + (sl.a1 - sl.a0) * SliderValue(which);
        if (std::fabs(pos - sl.a0) > 0.5f) {
            GraphicsState state = g.Save();
            g.SetClip(&path);
            SolidBrush fill(dim ? pal.subtle : pal.accent);
            if (sl.vertical) g.FillRectangle(&fill, box.X, pos, box.Width, box.GetBottom() - pos);
            else g.FillRectangle(&fill, box.X, box.Y, pos - box.X, box.Height);
            g.Restore(state);
        }
    }
    if (!Win11Style()) DrawLiquidRim(g, path, box, s_scale, ToneLight(), pal.pillRim);
    if (which == 0 && s_hoverControl == kVolumeIcon && s_hasVolume) {  // 喇叭能点
        float d = t - Px(4);
        FillRound(g, RectF(sl.icon.X + (sl.icon.Width - d) / 2, sl.icon.Y + (sl.icon.Height - d) / 2, d, d), d / 2,
                  pal.pillTop);
    }
    float mid = sl.vertical ? sl.icon.Y + sl.icon.Height / 2 : sl.icon.X + sl.icon.Width / 2;
    bool onFill = enabled && !dim && (sl.vertical ? pos <= mid : pos >= mid);
    Color iconColor = !enabled ? pal.subtle : onFill ? OnAccent() : pal.text;
    if (which == 0) DrawSpeaker(g, sl.icon, iconColor);
    else DrawSun(g, sl.icon, iconColor);
}

void DrawSlider(Graphics& g, int which) {
    const Palette& pal = Colors();
    const Slider& sl = s_sliders[which];
    bool enabled = SliderEnabled(which);
    bool hot = s_drag != kNone ? SliderOf(s_drag) == which : (s_hoverControl != kNone && SliderOf(s_hoverControl) == which);
    if (sl.capsule) {
        DrawCapsule(g, which, hot);
        return;
    }

    // 喇叭能点，鼠标放上去时垫一块高亮
    if (which == 0 && s_hoverControl == kVolumeIcon && s_hasVolume) FillRound(g, sl.icon, Px(8), pal.pillTop);
    Color iconColor = enabled ? pal.text : pal.subtle;
    if (which == 0) DrawSpeaker(g, sl.icon, iconColor);
    else DrawSun(g, sl.icon, iconColor);

    // 横着的槽，或者竖着的（下边是 0）
    bool vertical = sl.vertical;
    float h = Px(Win11Style() ? 4.0f : 5.0f);
    auto span = [&](float from, float to) {  // 槽上从 from 到 to 的一段
        float lo = std::min(from, to), len = std::fabs(to - from);
        return vertical ? RectF(sl.c - h / 2, lo, h, len) : RectF(lo, sl.c - h / 2, len, h);
    };
    FillRound(g, span(sl.a0, sl.a1), h / 2, pal.track);
    if (!enabled) return;

    float pos = sl.a0 + (sl.a1 - sl.a0) * SliderValue(which);
    bool dim = which == 0 && s_muted;
    const Color& fill = dim ? pal.subtle : pal.accent;
    if (std::fabs(pos - sl.a0) > 0.5f) FillRound(g, span(sl.a0, pos), h / 2, fill);

    float x = vertical ? sl.c : pos, y = vertical ? pos : sl.c;
    if (!Win11Style()) {
        DrawLiquidThumb(g, x, y, s_scale, hot, vertical);
        return;
    }
    // Win11 滑块：外圈一个圆片，中间一个强调色的点，鼠标放上去时点变大
    float R = Px(9);
    SolidBrush shadow(Color(40, 0, 0, 0));
    g.FillEllipse(&shadow, x - R, y - R + Px(1), 2 * R, 2 * R);
    SolidBrush thumb(pal.thumb);
    g.FillEllipse(&thumb, x - R, y - R, 2 * R, 2 * R);
    Pen rim(pal.thumbRim, std::max(1.0f, Px(1)));
    g.DrawEllipse(&rim, x - R, y - R, 2 * R, 2 * R);
    float core = hot ? Px(6) : Px(4.5f);
    SolidBrush dot(fill);
    g.FillEllipse(&dot, x - core, y - core, 2 * core, 2 * core);
}

// ---- Wi-Fi 和蓝牙 ----

std::wstring RadioText(int radio) {
    const RadioInfo& r = s_radio[radio];
    bool wifi = radio == kRadioWifi;
    if (s_radioFailed & (1 << radio)) return Tr(wifi ? L"Wi-Fi 切换失败" : L"蓝牙切换失败");
    switch (r.status) {
        case kRadioOn:
            if (r.switching) return Tr(wifi ? L"正在打开 Wi-Fi…" : L"正在打开蓝牙…");
            if (wifi && !r.network.empty()) return TrF(L"Wi-Fi：%ls", r.network.c_str());
            return Tr(wifi ? L"Wi-Fi 已打开" : L"蓝牙已打开");
        case kRadioOff:
            if (r.switching) return Tr(wifi ? L"正在关闭 Wi-Fi…" : L"正在关闭蓝牙…");
            return Tr(wifi ? L"Wi-Fi 已关闭" : L"蓝牙已关闭");
        case kRadioMissing:
            return Tr(wifi ? L"没有 Wi-Fi" : L"没有蓝牙");
        case kRadioUnavailable:
            return Tr(wifi ? L"Wi-Fi 不可用" : L"蓝牙不可用");
        default:
            return wifi ? L"Wi-Fi" : Tr(L"蓝牙");
    }
}

bool RadioUsable(int radio) { return s_radio[radio].status == kRadioOn || s_radio[radio].status == kRadioOff; }

// Wi-Fi：三道弧加一个点
void DrawWifi(Graphics& g, const RectF& box, const Color& c) {
    float u = Px(1);
    float cx = box.X + box.Width / 2, by = box.Y + box.Height / 2 + 5.5f * u;
    SolidBrush brush(c);
    float dot = 1.4f * u;
    g.FillEllipse(&brush, cx - dot, by - dot, 2 * dot, 2 * dot);
    Pen pen(c, 1.6f * u);
    RoundCaps(pen);
    for (int i = 0; i < 3; ++i) {
        float r = (4.5f + 3.6f * i) * u;
        g.DrawArc(&pen, cx - r, by - r, 2 * r, 2 * r, -135.0f, 90.0f);
    }
}

// 蓝牙的符号：一竖加两个折角
void DrawBluetooth(Graphics& g, const RectF& box, const Color& c) {
    float u = Px(1);
    float cx = box.X + box.Width / 2 + 0.3f * u, cy = box.Y + box.Height / 2;
    PointF pts[6] = {PointF(cx - 4 * u, cy - 3.5f * u), PointF(cx + 3.5f * u, cy + 3.5f * u), PointF(cx, cy + 7 * u),
                     PointF(cx, cy - 7 * u),            PointF(cx + 3.5f * u, cy - 3.5f * u), PointF(cx - 4 * u, cy + 3.5f * u)};
    Pen pen(c, 1.5f * u);
    RoundCaps(pen);
    g.DrawLines(&pen, pts, 6);
}

// 和系统快速设置里的开关一样：开着是强调色的底，关着是淡淡的底，读不到、不可用时只画暗的图标；正在切换时颜色淡一点
void DrawRadios(Graphics& g) {
    const Palette& pal = Colors();
    for (int k = 0; k < s_radioCount; ++k) {
        int id = s_radioIds[k];
        const RadioInfo& r = s_radio[id];
        const RectF& box = s_radioRects[k];
        bool on = r.status == kRadioOn, usable = RadioUsable(id);
        float radius = Win11Style() ? Px(4) : box.Height / 2;  // Win11 原版和系统快速设置里的按钮一样是方的
        if (on) {
            const Color& a = pal.accent;
            FillRound(g, box, radius, r.switching ? Color(140, a.GetR(), a.GetG(), a.GetB()) : a);
        } else if (usable) {
            FillRound(g, box, radius, pal.pillTop);
        }
        if (k == s_hoverRadio && usable) FillRound(g, box, radius, on ? Color(45, 255, 255, 255) : pal.pillBottom);
        Color glyph = pal.subtle;
        if (on) glyph = OnAccent();
        else if (usable && !r.switching) glyph = pal.text;
        if (id == kRadioWifi) DrawWifi(g, box, glyph);
        else DrawBluetooth(g, box, glyph);
    }
}

// 媒体按钮的图标：上一首、播放 / 暂停、下一首，以 box 中间为中心放大 scale 倍
void DrawMediaGlyph(Graphics& g, int k, const RectF& box, const Color& c, float scale) {
    float u = Px(1) * scale;
    float cx = box.X + box.Width / 2, cy = box.Y + box.Height / 2;
    SolidBrush brush(c);
    if (k == kMediaPlayPause) {
        if (s_media.playing) {
            FillRound(g, RectF(cx - 5 * u, cy - 6 * u, 3.5f * u, 12 * u), 1.2f * u, c);
            FillRound(g, RectF(cx + 1.5f * u, cy - 6 * u, 3.5f * u, 12 * u), 1.2f * u, c);
        } else {
            PointF tri[3] = {PointF(cx - 4 * u, cy - 6.5f * u), PointF(cx + 6 * u, cy), PointF(cx - 4 * u, cy + 6.5f * u)};
            g.FillPolygon(&brush, tri, 3);
        }
        return;
    }
    // 三角朝着要去的方向，尖上一道竖线
    float d = k == kMediaNext ? 1.0f : -1.0f;
    PointF tri[3] = {PointF(cx - 3.5f * u * d, cy - 5 * u), PointF(cx + 3.5f * u * d, cy),
                     PointF(cx - 3.5f * u * d, cy + 5 * u)};
    g.FillPolygon(&brush, tri, 3);
    FillRound(g, RectF(d > 0 ? cx + 3.5f * u : cx - 5.5f * u, cy - 5 * u, 2 * u, 10 * u), u, c);
}

float CoverRadius(const RectF& r) { return Win11Style() ? Px(4) : std::min(r.Width * 0.16f, Px(12)); }

// 封面：圆角方块，播放器没给封面时画个音符
void DrawCover(Graphics& g, const RectF& r) {
    const Palette& pal = Colors();
    GraphicsPath path;
    AddRoundRect(path, r, CoverRadius(r));
    int side = std::max(1, static_cast<int>(std::lround(r.Width * s_drawK)));
    if (s_media.cover && (s_media.cover != s_coverFrom || !s_coverScaled ||
                          static_cast<int>(s_coverScaled->GetWidth()) != side)) {
        s_coverFrom = s_media.cover;
        s_coverScaled = std::make_unique<Bitmap>(side, side, PixelFormat32bppPARGB);
        Graphics sg(s_coverScaled.get());
        sg.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        sg.SetPixelOffsetMode(PixelOffsetModeHalf);
        ImageAttributes edges;
        edges.SetWrapMode(WrapModeTileFlipXY);
        sg.DrawImage(s_coverFrom.get(), Rect(0, 0, side, side), 0, 0, s_coverFrom->GetWidth(), s_coverFrom->GetHeight(),
                     UnitPixel, &edges);
    }
    if (s_media.cover && s_coverScaled) {
        TextureBrush brush(s_coverScaled.get(), WrapModeClamp);
        brush.TranslateTransform(r.X, r.Y);
        if (s_drawK != 1) brush.ScaleTransform(r.Width / side, r.Width / side);
        g.FillPath(&brush, &path);
        return;
    }
    SolidBrush back(pal.pillBottom), ink(pal.subtle);
    g.FillPath(&back, &path);
    // 音符：圆头、竖杆、小旗
    float u = r.Width / 36, cx = r.X + r.Width / 2, cy = r.Y + r.Height / 2;
    g.FillEllipse(&ink, cx - 6.5f * u, cy + 1.5f * u, 8 * u, 6.5f * u);
    g.FillRectangle(&ink, cx, cy - 9 * u, 1.6f * u, 14 * u);
    PointF flag[4] = {PointF(cx + 1.6f * u, cy - 9 * u), PointF(cx + 7 * u, cy - 5.5f * u), PointF(cx + 7 * u, cy - 3 * u),
                      PointF(cx + 1.6f * u, cy - 6 * u)};
    g.FillPolygon(&ink, flag, 4);
}

// 平时只画封面（鼠标指着时垫一块淡淡的底，看得出能点）。弹出时封面暗下去，播放 / 暂停先从中间冒出来，
// 上一首、下一首稍晚一点从中间往两边滑开，冲过头一点再回弹；收起时倒着来。没有在放的东西、播放器不支持的按钮画暗的
void DrawMedia(Graphics& g) {
    if (!s_showMedia) return;
    const Palette& pal = Colors();
    MediaParts m = MediaLayout();
    float p = MediaOpenness();
    if (s_hoverExtra == kExtraCover && !s_mediaOpen) {
        RectF r = m.cover;
        r.Inflate(Px(2), Px(2));
        FillRound(g, r, CoverRadius(m.cover) + Px(2), pal.pillTop);
    }
    DrawCover(g, m.cover);
    if (p <= 0) return;
    FillRound(g, m.cover, CoverRadius(m.cover), Color(static_cast<BYTE>(std::lround(150 * p)), 0, 0, 0));
    float w = m.button[0].Width, size = std::clamp(w / Px(24), 0.75f, 1.5f);
    PointF center(m.cover.X + m.cover.Width / 2, m.cover.Y + m.cover.Height / 2);
    for (int k = kMediaPrevious; k <= kMediaNext; ++k) {
        float delay = k == kMediaPlayPause ? 0.0f : 0.3f;
        float q = std::clamp((p - delay) / (1 - delay), 0.0f, 1.0f);
        if (q <= 0) continue;
        float e = static_cast<float>(EaseOutBack(q));
        RectF box = m.button[k];
        box.X = center.X - w / 2 + (box.X + w / 2 - center.X) * e;  // 从中间滑到自己那一格
        bool enabled = MediaEnabled(k);
        BYTE alpha = static_cast<BYTE>(std::lround(255 * q * (enabled ? 1.0f : 0.45f)));
        if (k == s_hoverExtra && enabled && s_mediaOpen) {
            float hw = w - Px(2), hh = std::min(box.Height - Px(4), w * 1.15f);
            FillRound(g, RectF(box.X + (w - hw) / 2, box.Y + (box.Height - hh) / 2, hw, hh), std::min(hw, hh) / 2,
                      Color(static_cast<BYTE>(std::lround(50 * q)), 255, 255, 255));
        }
        float scale = size * (k == kMediaPlayPause ? 1.2f : 1.0f) * std::max(0.0f, e);
        DrawMediaGlyph(g, k, box, Color(alpha, 255, 255, 255), scale);
    }
}

// 输入法：中 / 英（别的语言是缩写），能切换时鼠标指着有一块淡淡的底
void DrawIme(Graphics& g, const StringFormat& center) {
    if (!s_showIme) return;
    const Palette& pal = Colors();
    RectF r = ExtraRect(kExtraIme);
    if (s_hoverExtra == kExtraIme && s_ime.canToggle) {
        float w = std::min(r.Width - Px(2), Px(30)), h = std::min(r.Height - Px(2), Px(30));
        FillRound(g, RectF(r.X + (r.Width - w) / 2, r.Y + (r.Height - h) / 2, w, h), Px(8), pal.pillTop);
    }
    Font font(s_fontFamily.get(), s_ime.label.size() > 1 ? Px(10.5f) : Px(14), FontStyleRegular, UnitPixel);
    DrawLabel(g, s_ime.label.c_str(), font, r, center, pal.text);
}

// 电量：电池的样子，剩多少填多少（充电、接着电源时绿色，快没电时红色），下面写百分比
void DrawBattery(Graphics& g, const Font& font, const StringFormat& center) {
    if (!s_showBattery) return;
    const Palette& pal = Colors();
    const BatteryInfo& b = s_battery;
    bool light = ToneLight();
    RectF r = ExtraRect(kExtraBattery);
    float u = Px(1), bw = 20 * u, bh = 10 * u, textH = 14 * u;
    float top = r.Y + (r.Height - bh - 2 * u - textH) / 2;
    RectF body(r.X + (r.Width - bw) / 2 - u, top, bw, bh);
    GraphicsPath path;
    AddRoundRect(path, body, 2.5f * u);
    Pen pen(pal.text, 1.2f * u);
    g.DrawPath(&pen, &path);
    FillRound(g, RectF(body.X + bw + 0.8f * u, top + bh / 2 - 2 * u, 1.8f * u, 4 * u), 0.8f * u, pal.text);
    if (b.percent > 0) {
        Color fill = pal.text;
        if (b.charging || b.plugged) fill = light ? Color(255, 16, 140, 60) : Color(255, 80, 210, 110);
        else if (b.percent <= 20) fill = light ? Color(255, 200, 40, 30) : Color(255, 240, 80, 70);
        float inner = (bw - 4 * u) * std::min(b.percent, 100) / 100.0f;
        FillRound(g, RectF(body.X + 2 * u, body.Y + 2 * u, std::max(inner, 1.5f * u), bh - 4 * u), 0.8f * u, fill);
    }
    wchar_t text[16] = L"–";
    if (b.percent >= 0) swprintf(text, 16, L"%d%%", b.percent);
    DrawLabel(g, text, font, RectF(r.X, top + bh + 2 * u, r.Width, textH), center, pal.text);
}

// 托盘图标缩放到整像素大小（缩放只做一次存着，两条面板共用），画的时候一比一贴上去，小图标才不发糊。
// 比托盘上的图标画得大时，用程序本身的高清图标（看上去一样的才有）
struct ScaledIcon {
    std::weak_ptr<Bitmap> src;
    int px;
    std::shared_ptr<Bitmap> bmp;
};
std::vector<ScaledIcon> s_scaledIcons;

std::shared_ptr<Bitmap> TrayIconAt(const TrayApp& app, int px) {
    std::shared_ptr<Bitmap> src = app.icon;
    if (app.iconLarge && (!src || static_cast<int>(src->GetWidth()) < px)) src = app.iconLarge;
    if (!src) return nullptr;
    int w = static_cast<int>(src->GetWidth()), h = static_cast<int>(src->GetHeight());
    if (w == px && h == px) return src;
    for (const ScaledIcon& s : s_scaledIcons)
        if (s.px == px && s.src.lock() == src) return s.bmp;
    s_scaledIcons.erase(std::remove_if(s_scaledIcons.begin(), s_scaledIcons.end(),
                                       [](const ScaledIcon& s) { return s.src.expired(); }),
                        s_scaledIcons.end());
    auto bmp = std::make_shared<Bitmap>(px, px, PixelFormat32bppPARGB);
    {
        Graphics g(bmp.get());
        g.SetCompositingMode(CompositingModeSourceCopy);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        ImageAttributes wrap;  // 边上不混进外面的黑边
        wrap.SetWrapMode(WrapModeTileFlipXY);
        g.DrawImage(src.get(), Rect(0, 0, px, px), 0, 0, w, h, UnitPixel, &wrap);
    }
    s_scaledIcons.push_back({src, px, bmp});
    return bmp;
}

// 按画出来的实际位置取整像素，一比一贴（模块缩放、滑动这些变换都算进去）
void DrawTrayIcon(Graphics& g, const TrayApp& app, const RectF& r) {
    Matrix m;
    g.GetTransform(&m);
    REAL e[6];
    m.GetElements(e);
    if (e[1] != 0 || e[2] != 0 || e[0] <= 0 || e[3] <= 0) {  // 不会有旋转，万一有就照常画
        if (auto bmp = TrayIconAt(app, std::max(1, static_cast<int>(std::lround(r.Width))))) g.DrawImage(bmp.get(), r);
        return;
    }
    float x = e[0] * r.X + e[4], y = e[3] * r.Y + e[5], w = e[0] * r.Width, h = e[3] * r.Height;
    int px = std::max(1, static_cast<int>(std::lround(std::min(w, h))));
    std::shared_ptr<Bitmap> bmp = TrayIconAt(app, px);
    if (!bmp) return;
    GraphicsState state = g.Save();
    g.ResetTransform();
    g.SetInterpolationMode(InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.DrawImage(bmp.get(), Rect(static_cast<int>(std::lround(x + (w - px) / 2)), static_cast<int>(std::lround(y + (h - px) / 2)),
                                px, px));
    g.Restore(state);
}

RectF TrayGlyphRect(int i) {
    const RectF cell = TrayCellRect(i);
    const float icon = (s_trayStyle == kTrayRow ? s_L.tile / 2 : s_L.tile / 3) * GlyphK();
    const float size = std::min(icon, std::min(cell.Width, cell.Height) - Px(2));
    return RectF(cell.X + (cell.Width - size) / 2, cell.Y + (cell.Height - size) / 2, size, size);
}

// 托盘图标。一行大图标放不下时两头画个小三角，表示那边还有（滚轮滚着看）；
// 堆叠时只画当前这一页，垫一块淡淡的底，不止一页时底边画几个小点表示第几页，翻页时新一页从旁边滑进来
void DrawTray(Graphics& g) {
    int cells = TrayCells();
    const Palette& pal = Colors();
    if (cells == 0) {
        if (TrayHolder()) {  // 编辑模式里的空位
            PointF o = TrayOrigin();
            RectF area = Vertical() ? RectF(o.X, o.Y, s_L.tile, s_L.trayW) : RectF(o.X, o.Y, s_L.trayW, s_L.tile);
            area.Inflate(-0.5f, -0.5f);
            FillRound(g, area, PillRadius(), pal.pillBottom);
        }
        return;
    }
    bool row = s_trayStyle == kTrayRow;
    int hot = s_hoverTray >= 0 ? s_hoverTray : s_trayHot;
    if (!row) {
        RectF back = TrayGroupRect();
        back.Inflate(-0.5f, -0.5f);
        FillRound(g, back, PillRadius(), pal.pillBottom);
    }
    if (hot >= 0 && hot < cells && TrayOnPage(hot) && !TrayFlipping()) {
        RectF r = TrayCellRect(hot);
        r.Inflate(-Px(1), -Px(1));
        FillRound(g, r, row ? Px(10) : Px(6), pal.pillTop);
    }
    auto drawIcon = [&](int i, float dx) {
        if (!s_iconPress.window && s_iconPress.hasDragImage && s_iconPress.index == i) return;
        RectF iconRect = TrayGlyphRect(i);
        iconRect.X += dx;
        if (s_tray[i].icon || s_tray[i].iconLarge) DrawTrayIcon(g, s_tray[i], iconRect);
        else FillRound(g, iconRect, Px(3), pal.separator);
    };
    if (row) {
        int shown = TrayRowVisible();
        for (int i = s_trayFirst; i < s_trayFirst + shown; ++i) drawIcon(i, 0);
        // 小三角画在两头那一格图标外面的空白里
        SolidBrush hint(pal.subtle);
        float tri = Px(3.5f);
        PointF o = TrayOrigin();
        if (Vertical()) {
            float cx = o.X + s_L.cellW / 2, y0 = o.Y + Px(3), y1 = o.Y + s_L.trayW - Px(3);
            PointF up[3] = {PointF(cx, y0), PointF(cx - tri, y0 + tri), PointF(cx + tri, y0 + tri)};
            PointF down[3] = {PointF(cx, y1), PointF(cx - tri, y1 - tri), PointF(cx + tri, y1 - tri)};
            if (s_trayFirst > 0) g.FillPolygon(&hint, up, 3);
            if (s_trayFirst + shown < cells) g.FillPolygon(&hint, down, 3);
        } else {
            float cy = o.Y + s_L.cellH / 2, x0 = o.X + Px(3), x1 = o.X + s_L.trayW - Px(3);
            PointF left[3] = {PointF(x0, cy), PointF(x0 + tri, cy - tri), PointF(x0 + tri, cy + tri)};
            PointF right[3] = {PointF(x1, cy), PointF(x1 - tri, cy - tri), PointF(x1 - tri, cy + tri)};
            if (s_trayFirst > 0) g.FillPolygon(&hint, left, 3);
            if (s_trayFirst + shown < cells) g.FillPolygon(&hint, right, 3);
        }
        return;
    }

    RectF group = TrayGroupRect();
    auto drawPage = [&](int page, float dx) {
        const int start = page * TrayPageSize();
        for (int i = start; i < std::min(cells, start + TrayPageSize()); ++i) drawIcon(i, dx);
    };
    double t = TrayFlipT();
    if (t < 1.0) {
        double e = 1 - (1 - t) * (1 - t) * (1 - t);
        float offset = static_cast<float>(s_flipDir * (1 - e) * group.Width);
        g.SetClip(group);
        drawPage(s_flipFrom, offset - s_flipDir * group.Width);
        drawPage(s_trayPage, offset);
        g.ResetClip();
    } else {
        drawPage(s_trayPage, 0);
    }

    int pages = TrayPages();
    if (pages > 1) {
        float r = Px(1.4f), y = group.Y + group.Height - Px(2.6f);
        float step = std::min(Px(6), (group.Width - Px(14)) / (pages - 1));
        float x0 = group.X + (group.Width - step * (pages - 1)) / 2;
        SolidBrush on(pal.text), off(pal.subtle);
        for (int p = 0; p < pages; ++p) {
            float x = x0 + p * step, rr = p == s_trayPage ? r * 1.3f : r;
            g.FillEllipse(p == s_trayPage ? &on : &off, x - rr, y - rr, 2 * rr, 2 * rr);
        }
    }
}

// 打字筛选时的搜索框：放大镜加打的字，太长时显示后面的部分
void DrawSearchBox(Graphics& g, const RectF& box, const Font& font) {
    const Palette& pal = Colors();
    FillRound(g, box, box.Height / 2, pal.pillTop);
    Pen pen(pal.text, Px(1.3f));
    float r = Px(3.5f), cx = box.X + Px(10), cy = box.Y + box.Height / 2 - Px(0.5f), d = r * 0.7f;
    g.DrawEllipse(&pen, cx - r, cy - r, 2 * r, 2 * r);
    g.DrawLine(&pen, cx + d, cy + d, cx + d + Px(2.5f), cy + d + Px(2.5f));
    StringFormat left(StringFormatFlagsNoWrap);
    left.SetLineAlignment(StringAlignmentCenter);
    RectF measured;
    g.MeasureString(s_filter.c_str(), -1, &font, PointF(0, 0), &left, &measured);
    RectF textRect(box.X + Px(18), box.Y, box.Width - Px(22), box.Height);
    left.SetAlignment(measured.Width > textRect.Width ? StringAlignmentFar : StringAlignmentNear);
    DrawLabel(g, s_filter.c_str(), font, textRect, left, pal.text);
}

// 搜索框的宽度：放得下打的字，最多 maxW
float SearchBoxWidth(Graphics& g, const Font& font, float maxW) {
    StringFormat left(StringFormatFlagsNoWrap);
    RectF measured;
    g.MeasureString(s_filter.c_str(), -1, &font, PointF(0, 0), &left, &measured);
    return std::min(maxW, measured.Width + Px(30));
}

// 标题行（横排、显示标题行时）
RectF TitleRect() {
    const Layout& L = s_L;
    return RectF(L.panelX + L.pad + Px(10), L.panelY + L.pad, L.panelW - 2 * L.pad - Px(20), L.titleH);
}

// 图标那一行以外的一根调节条占的地方：图标加槽，胶囊是整根
RectF SliderRect(int i) {
    const Slider& sl = s_sliders[i];
    if (sl.capsule) return sl.box;
    float lo = std::min(sl.a0, sl.a1), len = std::fabs(sl.a1 - sl.a0), w = Px(12);
    RectF r, track = sl.vertical ? RectF(sl.c - w / 2, lo, w, len) : RectF(lo, sl.c - w / 2, len, w);
    RectF::Union(r, track, sl.icon);
    return r;
}

// 显示标题的小牌子：竖排时贴着面板里侧，上下对着 anchor（鼠标所指的格子、调节条等的中线）；
// 横排不显示标题行时在面板上方，左右对着 anchor。实心底，放在什么背景上都看得清；打字筛选时前面是搜索框
void DrawBubble(Graphics& g, float anchor, const std::wstring& title, const Font& font) {
    const Layout& L = s_L;
    Tone theme(-1);  // 小牌子是实心底，照主题
    const Palette& pal = Colors();
    bool filtering = !s_editing && !s_filter.empty();
    if (title.empty() && !filtering) return;
    StringFormat oneLine(StringFormatFlagsNoWrap);
    oneLine.SetLineAlignment(StringAlignmentCenter);
    oneLine.SetTrimming(StringTrimmingEllipsisCharacter);
    float maxW = Vertical() ? L.bubbleW - Px(12) : std::max(Px(120), std::min(L.panelW, Px(440))), padX = Px(10), h = Px(30);
    float searchW = filtering ? SearchBoxWidth(g, font, maxW * 0.5f) : 0;
    float titleW = 0;
    if (!title.empty()) {
        RectF measured;
        g.MeasureString(title.c_str(), -1, &font, PointF(0, 0), &oneLine, &measured);
        titleW = measured.Width + (filtering ? Px(6) : 0);
    }
    float w = std::min(maxW, 2 * padX + searchW + titleW);
    float x = s_edge == kEdgeLeft ? L.panelX + L.panelW + Px(8) : L.panelX - Px(8) - w;
    float y = std::clamp(anchor - h / 2, L.panelY, L.panelY + std::max(0.0f, L.panelH - h));
    if (!Vertical()) {
        x = std::clamp(anchor - w / 2, L.panelX, std::max(L.panelX, L.panelX + L.panelW - w));
        y = L.panelY - Px(8) - h;
    }
    RectF box(x, y, w, h);
    RectF shadow = box;
    shadow.Offset(0, Px(1.5f));
    FillRound(g, shadow, h / 2, Color(50, 0, 0, 0));
    bool light = s_glass.Light();
    FillRound(g, box, h / 2, light ? Color(245, 250, 250, 252) : Color(240, 40, 40, 44));
    GraphicsPath path;
    AddRoundRect(path, box, h / 2);
    Pen rim(light ? Color(36, 0, 0, 0) : Color(46, 255, 255, 255), std::max(1.0f, Px(1)));
    g.DrawPath(&rim, &path);
    float textX = box.X + padX;
    if (filtering) {
        DrawSearchBox(g, RectF(textX - Px(4), box.Y + Px(4), searchW, h - Px(8)), font);
        textX += searchW + Px(2);
    }
    if (!title.empty()) {
        SolidBrush brush(pal.text);
        g.DrawString(title.c_str(), -1, &font, RectF(textX, box.Y, box.X + box.Width - padX - textX, h), &oneLine, &brush);
    }
}

void DrawEditFrame(Graphics& g);
std::wstring EditText();
bool EditPartShown(int part);
RectF EditPartRect(int part);
const wchar_t* EdgeLabel(int edge) {
    const wchar_t* const names[] = {L"底部", L"左侧", L"右侧"};
    return Tr(names[ModuleSideOf(edge)]);
}

// 顶部一行显示鼠标所指或选中项的标题；在调节条上时显示音量 / 亮度；编辑模式里说鼠标下的东西怎么拖
std::wstring PanelTitle() {
    int shown = s_hover >= 0 ? s_hover : s_sel;
    if (s_editing) return TrF(L"%ls · %ls", EdgeLabel(s_edge), EditText().c_str());
    if (s_iconPress.phase == IconPressPhase::Dragging) {
        if (s_iconPress.window) return Tr(L"拖到另一屏移动 · 按住 Shift 选择分屏");
        const int from = s_iconPress.index, to = s_iconPress.target;
        if (!s_iconPress.outside && from >= 0 && from < TrayCells() && to >= 0 && to < TrayCells() &&
            s_tray[from].group != s_tray[to].group) {
            if (s_tray[to].group.empty()) return Tr(L"松手移出分组");
            return TrF(L"松手移到“%ls”分组", s_tray[to].group.c_str());
        }
        return Tr(s_iconPress.outside ? L"松手隐藏 · Ctrl+Z 撤销" : L"拖到同组图标排序，拖出面板隐藏");
    }
    if (s_drag != kNone) return SliderText(SliderOf(s_drag));
    if (s_hoverControl != kNone) return SliderText(SliderOf(s_hoverControl));
    if (s_hoverRadio >= 0) return RadioText(s_radioIds[s_hoverRadio]);
    if (s_hoverExtra != kExtraNone) return ExtraText(s_hoverExtra);
    if (s_hoverTray >= 0 || s_overTray) return TrayTitle(s_hoverTray);
    if (shown == 0) return Tr(L"开始");
    if (shown > 0 && shown <= ItemCount()) {
        const Tile& item = s_items[shown - 1];
        if (item.windows.empty()) return item.title;
        const std::wstring& title = item.pinName.empty() ? item.title : item.pinName;
        return TrF(L"%ls · %d 个窗口", title.c_str(), static_cast<int>(item.windows.size()));
    }
    return {};
}

// 面板上的内容（高亮块另外画，见 Render）
void DrawContent(Graphics& g) {
    const Layout& L = s_L;
    bool vertical = Vertical();

    Font titleFont(s_fontFamily.get(), Px(12), FontStyleRegular, UnitPixel);
    Font smallFont(s_fontFamily.get(), Px(11.5f), FontStyleRegular, UnitPixel);
    StringFormat center;
    center.SetAlignment(StringAlignmentCenter);
    center.SetLineAlignment(StringAlignmentCenter);
    center.SetTrimming(StringTrimmingEllipsisCharacter);

    std::wstring title = PanelTitle();
    int shown = s_hover >= 0 ? s_hover : s_sel;
    StringFormat oneLine(StringFormatFlagsNoWrap);
    oneLine.SetAlignment(StringAlignmentCenter);
    oneLine.SetLineAlignment(StringAlignmentCenter);
    oneLine.SetTrimming(StringTrimmingEllipsisCharacter);
    RectF titleRect = TitleRect();
    if (s_editing && !vertical && !BubbleTitle() && titleRect.Width < Px(105)) {
        title = EdgeLabel(s_edge);
        titleRect.X = L.panelX + Px(2);
        titleRect.Width = L.panelW - Px(4);
    }
    if (vertical || BubbleTitle()) {
        // 竖排（或者横排不显示标题行）：标题在面板旁边（上方）的小牌子上，对着它说的那一项。打字筛选时只在指着或选了一项时
        // 显示名字；开始菜单模式只在鼠标指着时显示；横排时只在指着、用键盘选或者打字时显示
        bool pointing = s_hover >= 0 || s_hoverTray >= 0 || s_overTray || s_hoverControl != kNone || s_drag != kNone ||
                        s_hoverRadio >= 0 || s_hoverExtra != kExtraNone || s_editing;
        auto mid = [&](const RectF& r) { return vertical ? r.Y + r.Height / 2 : r.X + r.Width / 2; };
        float anchor = vertical ? L.itemsY + L.wTile / 2 : L.panelX + L.panelW / 2;
        if (s_editing) {
            int part = s_scaleModule >= 0 ? s_scaleModule : s_moveModule != kPartNone ? s_moveModule : s_editHover;
            if (IsHandlePart(part)) part -= kPartHandle;
            if (part >= 0 && part < kPartScaleEdge && EditPartShown(part)) anchor = mid(EditPartRect(part));
            else if (vertical) anchor = mid(TileRect(0));
        } else if (s_drag != kNone || s_hoverControl != kNone) {
            int which = SliderOf(s_drag != kNone ? s_drag : s_hoverControl);
            const Slider& sl = s_sliders[which];
            // 调节条的中心：胶囊是整根的中心，细槽是图标加槽（竖着时只算槽）
            PointF c = sl.capsule    ? PointF(sl.box.X + sl.box.Width / 2, sl.box.Y + sl.box.Height / 2)
                       : sl.vertical ? PointF(sl.c, (sl.a0 + sl.a1) / 2)
                                     : PointF((sl.icon.X + sl.a1) / 2, sl.c);
            if (sl.pill) c = ModToActual(PillModuleOf(which), c);
            anchor = vertical ? c.Y : c.X;
        } else if (s_hoverRadio >= 0) {
            anchor = mid(s_radioRects[s_hoverRadio]);
        } else if (s_hoverExtra != kExtraNone) {
            anchor = mid(ExtraRectActual(s_hoverExtra));
        } else if (s_hoverTray >= 0) {
            anchor = mid(ModRect(kModTray, TrayCellRect(s_hoverTray)));
        } else if (s_overTray) {
            anchor = L.modPos[kModTray] + L.modLen[kModTray] / 2;
        } else if (shown >= 0 && shown <= ItemCount() && IsTileVisible(shown)) {
            anchor = mid(TileRect(shown));
        }
        if (!s_filter.empty() && !(s_hover >= 0 || s_sel > 0) && !s_editing) title.clear();
        bool show = vertical ? !s_compact || pointing : pointing || s_keyNav || !s_filter.empty();
        if (show) DrawBubble(g, anchor, title, titleFont);
    } else if (L.titleH <= 0) {
        // 开始菜单模式没有标题这一行
    } else if (!s_filter.empty() && !s_editing) {
        // 打字筛选：左边一个搜索框显示打的字，右边是选中项的名字
        Tone tone(titleRect);
        float boxW = SearchBoxWidth(g, titleFont, titleRect.Width * 0.5f);
        RectF box(titleRect.X - Px(6), titleRect.Y + Px(2), boxW, titleRect.Height - Px(4));
        DrawSearchBox(g, box, titleFont);
        float restX = box.X + box.Width + Px(6);
        if (!title.empty() && (s_hover >= 0 || s_sel > 0))
            DrawLabel(g, title.c_str(), titleFont,
                      RectF(restX, titleRect.Y, titleRect.X + titleRect.Width - restX, titleRect.Height), oneLine,
                      Colors().text);
    } else if (!title.empty()) {
        Tone tone(titleRect);
        DrawLabel(g, title.c_str(), titleFont, titleRect, oneLine, Colors().text);
    }

    // 分隔线：横排是竖线，竖排是横线（占两行的媒体有自己的底，挨着它的不画；输入法、电量和时钟挨着时中间不画）
    // 编辑模式里拖着模块、模块还在滑的时候不画（它们挪到哪还没定）
    for (int i = 0; i < L.sepCount && s_moveModule == kPartNone && !ModulesSliding(); ++i) {
        float at = L.sepAt[i] - L.sep / 2, half = std::max(Px(4), L.tile * L.sepK[i] / 2 - Px(10));
        Tone tone(vertical ? RectF(L.rowC - half, at - 1, 2 * half, 2) : RectF(at - 1, L.rowC - half, 2, 2 * half));
        Pen sepPen(Colors().separator, 1.0f);
        if (vertical) g.DrawLine(&sepPen, L.rowC - half, at, L.rowC + half, at);
        else g.DrawLine(&sepPen, at, L.rowC - half, at, L.rowC + half);
    }

    // 各模块。编辑模式里换顺序时画在滑动中的位置，拖着的那个跟着鼠标、画在最上面
    auto drawModule = [&](int m) {
        if ((m == kModStart || m == kModWindows) && !ModuleShown(m)) return;  // 放到了另一条上
        Tone tone(EditPartRect(m));  // 窗口格子再一个个换
        PointF shift = ModuleShift(m);
        GraphicsState state = g.Save();
        g.TranslateTransform(shift.X, shift.Y);
        ScaleModule(g, m);  // 除了开始按钮和窗口格子，模块里都按原大小画，在这里放大缩小
        s_drawK = LaidActual(m) ? 1.0f : L.modK[m];
        switch (m) {
            case kModStart: DrawTile(g, 0); break;
            case kModWindows: {
                for (int idx = 1; idx <= ItemCount(); ++idx) {
                    if (!IsTileVisible(idx)) continue;
                    Tone tile(TileRect(idx));
                    DrawTile(g, idx);
                }
                // 窗口多到放不下时，两头的小三角提示还能滚动；那边有闪着要提醒的窗口时是橙色
                SolidBrush hint(Colors().subtle), urgentHint(UrgentColor());
                float tri = Px(4);
                bool before = s_first > 0, after = s_first + s_visible < ItemCount();
                bool urgentBefore = false, urgentAfter = false;
                for (int i = 0; i < ItemCount(); ++i) {
                    if (i >= s_first && i < s_first + s_visible) continue;
                    if (IsUrgentItem(i)) (i < s_first ? urgentBefore : urgentAfter) = true;
                }
                if (vertical) {
                    float midX = L.modC[kModWindows], y0 = L.itemsY - Px(2), y1 = L.itemsY + L.itemsW + Px(2);
                    PointF up[3] = {PointF(midX, y0 - tri), PointF(midX - tri, y0), PointF(midX + tri, y0)};
                    PointF down[3] = {PointF(midX, y1 + tri), PointF(midX - tri, y1), PointF(midX + tri, y1)};
                    if (before) g.FillPolygon(urgentBefore ? &urgentHint : &hint, up, 3);
                    if (after) g.FillPolygon(urgentAfter ? &urgentHint : &hint, down, 3);
                } else {
                    float midY = L.modC[kModWindows], x0 = L.itemsX - Px(2), x1 = L.itemsX + L.itemsW + Px(2);
                    PointF left[3] = {PointF(x0 - tri, midY), PointF(x0, midY - tri), PointF(x0, midY + tri)};
                    PointF right[3] = {PointF(x1 + tri, midY), PointF(x1, midY - tri), PointF(x1, midY + tri)};
                    if (before) g.FillPolygon(urgentBefore ? &urgentHint : &hint, left, 3);
                    if (after) g.FillPolygon(urgentAfter ? &urgentHint : &hint, right, 3);
                }
                if (s_items.empty()) {
                    const wchar_t* empty = Tr(s_filter.empty() ? L"没有打开的窗口" : L"没有匹配的窗口或应用");
                    if (vertical) {
                        RectF r = FreeLayout() ? FreeRect(kModWindows) : RectF(L.panelX + Px(4), L.itemsY, L.panelW - Px(8), L.itemsW);
                        DrawLabel(g, empty, smallFont, r, center, Colors().subtle);
                    } else {
                        DrawLabel(g, empty, titleFont, RectF(L.itemsX, L.modC[kModWindows] - L.wTile / 2, L.itemsW, L.wTile),
                                  center, Colors().subtle);
                    }
                }
                break;
            }
            case kModTray: DrawTray(g); break;
            case kModMedia: DrawMedia(g); break;
            case kModIme: DrawIme(g, center); break;
            case kModBattery: DrawBattery(g, smallFont, center); break;
            case kModClock: {
                if (L.clockW <= 0) break;
                SYSTEMTIME st;
                GetLocalTime(&st);
                s_clockPainted = ClockText(st);
                const std::wstring& clock = s_clockPainted;
                RectF clockRect = vertical ? RectF(L.colX - L.pad, L.clockY, L.tile + 2 * L.pad, L.clockH)
                                           : RectF(L.clockX, L.tileY, L.clockW, L.tile);
                // 系统地区格式可能较长，窄侧栏按实际宽度缩小字符。
                StringFormat clockFormat(StringFormatFlagsNoWrap);
                clockFormat.SetAlignment(StringAlignmentCenter);
                clockFormat.SetLineAlignment(StringAlignmentCenter);
                RectF measured;
                g.MeasureString(clock.c_str(), -1, &smallFont, PointF(0, 0), &clockFormat, &measured);
                if (measured.Width > clockRect.Width && clockRect.Width > 0) {
                    Font fitted(s_fontFamily.get(), smallFont.GetSize() * clockRect.Width / measured.Width, FontStyleRegular,
                                UnitPixel);
                    DrawLabel(g, clock.c_str(), fitted, clockRect, clockFormat, Colors().text);
                } else {
                    DrawLabel(g, clock.c_str(), smallFont, clockRect, clockFormat, Colors().text);
                }
                break;
            }
            case kModVolume:
            case kModBright:
                if (PillSlider(m == kModVolume ? 0 : 1)) DrawSlider(g, m == kModVolume ? 0 : 1);
                break;
            default: break;
        }
        s_drawK = 1;
        g.Restore(state);
    };
    for (int m : Mods().order)
        if (m != s_moveModule) drawModule(m);
    if (s_moveModule >= 0 && s_moveModule < kModuleCount) drawModule(s_moveModule);

    // 调节条那一行、Wi-Fi 蓝牙：编辑模式里拖着时跟着鼠标
    auto drawShifted = [&](int part, auto draw) {
        PointF shift = ModuleShift(part);
        GraphicsState state = g.Save();
        g.TranslateTransform(shift.X, shift.Y);
        draw();
        g.Restore(state);
    };
    drawShifted(kPartLevels, [&] {
        for (int i = 0; i < 2; ++i) {
            if (!RowSlider(i)) continue;
            Tone tone(SliderRect(i));
            DrawSlider(g, i);
        }
    });
    drawShifted(kPartRadios, [&] {
        if (s_radioCount <= 0) return;
        Tone tone(EditPartRect(kPartRadios));
        DrawRadios(g);
    });
    if (s_editing) DrawEditFrame(g);
}

void ReleaseCanvas() {
    if (s_canvasDC) {
        if (s_canvasOld && s_canvasOld != HGDI_ERROR) SelectObject(s_canvasDC, s_canvasOld);
        DeleteDC(s_canvasDC);
    }
    if (s_canvas) DeleteObject(s_canvas);
    s_canvasDC = nullptr;
    s_canvas = nullptr;
    s_canvasOld = nullptr;
    s_bits = nullptr;
    s_canvasW = s_canvasH = 0;
}

bool EnsureCanvas() {
    if (s_canvas && s_canvasW == s_width && s_canvasH == s_height) return true;
    ReleaseCanvas();
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = s_width;
    bi.bmiHeader.biHeight = -s_height;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    s_canvas = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!s_canvas) return false;
    s_canvasDC = CreateCompatibleDC(nullptr);
    if (s_canvasDC) s_canvasOld = SelectObject(s_canvasDC, s_canvas);
    if (!bits || !s_canvasOld || s_canvasOld == HGDI_ERROR) {
        ReleaseCanvas();
        return false;
    }
    s_bits = static_cast<DWORD*>(bits);
    s_canvasW = s_width;
    s_canvasH = s_height;
    return true;
}

// 内容图层：面板上的文字、图标等画在一张透明的图上（预乘透明度）。弹出、收起时滑动、高亮块滑动时内容不变，
// 不用每帧都重画（大屏幕、高缩放时 GDI+ 画一遍要十几毫秒，比一帧还长）。内容变了（Redraw、弹出）就作废
std::vector<DWORD> s_layer;
bool s_layerValid = false;

void SetupGraphics(Graphics& g) {
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    // Win11 原版的字贴着像素画，小字更清楚
    g.SetTextRenderingHint(Win11Style() ? TextRenderingHintAntiAliasGridFit : TextRenderingHintAntiAlias);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
}

// 把内容图层往 (dx, dy) 挪着叠到画布上
void BlendLayer(int dx, int dy) {
    const int w = s_width, h = s_height;
    for (int y = std::max(0, dy); y < std::min(h, h + dy); ++y) {
        const DWORD* src = s_layer.data() + static_cast<size_t>(y - dy) * w;
        DWORD* dst = s_bits + static_cast<size_t>(y) * w;
        for (int x = std::max(0, dx); x < std::min(w, w + dx); ++x) {
            DWORD p = src[x - dx];
            DWORD a = p >> 24;
            if (a == 0) continue;
            if (a == 255) {
                dst[x] = p;
                continue;
            }
            DWORD d = dst[x], out = 0, keep = 255 - a;
            for (int shift = 0; shift < 32; shift += 8)
                out |= std::min<DWORD>(255, ((p >> shift) & 0xFF) + (((d >> shift) & 0xFF) * keep + 127) / 255) << shift;
            dst[x] = out;
        }
    }
}

// 先画玻璃（静止时用缓存），再画高亮块，叠上内容图层，最后用 UpdateLayeredWindow 带逐像素透明度贴到屏幕。
// slide：面板往下挪的距离（弹出 / 收起动画），按整像素挪，玻璃和上面的内容才能严丝合缝
// ---- 缩略图 ----

void HideThumb() {
    KillTimer(s_hwnd, kTimerThumb);
    Thumb_Hide(s_hwnd);
    s_thumbWant.clear();
    s_thumbIdx = -1;
}

HWND LiveWindow(const Tile& item) {
    if (item.hwnd && IsWindow(item.hwnd)) return item.hwnd;
    auto window = std::find_if(item.windows.begin(), item.windows.end(), [](HWND hwnd) { return IsWindow(hwnd); });
    return window == item.windows.end() ? nullptr : *window;
}

bool ThumbAllowed() {
    return s_open && !s_preview && s_anim == Anim::None && s_drag == kNone && s_iconPress.index < 0 && !s_editing && !s_menuOpen &&
           !s_startMode && s_trayHot < 0;
}

// 鼠标所指的格子（用键盘选时是选中的格子）是打开的窗口时显示它的缩略图。
int ThumbIndex() {
    if (!ThumbAllowed()) return -1;
    int idx = s_hover >= 0 ? s_hover : s_keyNav ? s_sel : -1;
    if (idx <= 0 || idx > ItemCount() || !IsTileVisible(idx) || !LiveWindow(s_items[idx - 1])) return -1;
    return idx;
}

bool ShowThumbNow() {
    KillTimer(s_hwnd, kTimerThumb);
    int idx = ThumbIndex();
    if (idx < 0) {
        HideThumb();
        return false;
    }
    // 横排时在格子上方；竖排时在面板里侧、标题小牌子下面
    RectF r = TileRect(idx);
    const Layout& L = s_L;
    POINT at = {s_pos.x + static_cast<int>(r.X + r.Width / 2), s_pos.y + static_cast<int>(L.margin - Px(8))};
    ThumbPlace place = kThumbAbove;
    if (Vertical()) {
        bool left = s_edge == kEdgeLeft;
        at = {s_pos.x + static_cast<int>(left ? L.panelX + L.panelW + Px(8) : L.panelX - Px(8)),
              s_pos.y + static_cast<int>(r.Y + r.Height / 2 + Px(21))};
        place = left ? kThumbRight : kThumbLeft;
    }
    const Tile& item = s_items[idx - 1];
    s_thumbWant = item.windows;
    if (s_thumbWant.empty()) s_thumbWant.push_back(item.hwnd);
    s_thumbIdx = idx;
    return Thumb_Show(s_hwnd, s_thumbWant, at, place, s_bounds, s_scale, s_glass.Light());
}

// 每次重画后调用：想显示的缩略图变了就安排出现、切换或消失
void SyncThumb() {
    if (!ThumbAllowed()) {
        if (!s_thumbWant.empty() || Thumb_IsShown(s_hwnd)) HideThumb();
        return;
    }
    int idx = ThumbIndex();
    if (idx > 0) {
        const Tile& item = s_items[idx - 1];
        if (item.windows.empty()) {
            if (idx == s_thumbIdx && s_thumbWant.size() == 1 && s_thumbWant.front() == item.hwnd) return;
            s_thumbWant.assign(1, item.hwnd);
        } else {
            if (idx == s_thumbIdx && s_thumbWant == item.windows) return;
            s_thumbWant = item.windows;
        }
    } else {
        if (idx == s_thumbIdx && s_thumbWant.empty()) return;
        s_thumbWant.clear();
    }
    s_thumbIdx = idx;
    bool shown = Thumb_IsShown(s_hwnd);
    if (idx > 0 && (shown || !g_settings.previewDelayMs)) ShowThumbNow();
    else if (idx > 0 || shown)
        SetTimer(s_hwnd, kTimerThumb, idx > 0 ? static_cast<UINT>(g_settings.previewDelayMs) : kThumbHideMs, nullptr);
    else KillTimer(s_hwnd, kTimerThumb);
}

// 液态玻璃上字的深浅分成哪几块：标题行、每个模块、每个窗口格子、图标那一行以外的每根调节条、Wi-Fi 蓝牙
std::vector<RectF> ToneRects() {
    std::vector<RectF> out;
    // 标题行：只算字占的那段（整行算一块的话，字两边空着的地方也跟着它，和下面的格子不一样时像一道横条）
    if (!Vertical() && !BubbleTitle() && s_L.titleH > 0) {
        RectF row = TitleRect();
        if (!s_filter.empty() && !s_editing) {
            out.push_back(row);
        } else if (std::wstring title = PanelTitle(); !title.empty()) {
            static std::wstring measuredTitle;  // 每帧都会来问，同一个标题只量一次
            static float measuredSize = 0, measuredW = 0;
            if (title != measuredTitle || Px(12) != measuredSize) {
                Bitmap one(1, 1, PixelFormat32bppPARGB);
                Graphics g(&one);
                SetupGraphics(g);
                Font font(s_fontFamily.get(), Px(12), FontStyleRegular, UnitPixel);
                StringFormat oneLine(StringFormatFlagsNoWrap);
                RectF measured;
                g.MeasureString(title.c_str(), -1, &font, PointF(0, 0), &oneLine, &measured);
                measuredTitle = title;
                measuredSize = Px(12);
                measuredW = measured.Width;
            }
            float w = std::min(row.Width, measuredW + Px(16));
            out.push_back(RectF(row.X + (row.Width - w) / 2, row.Y, w, row.Height));
        }
    }
    for (int m = 0; m < kModuleCount; ++m) {
        if (!EditPartShown(m)) continue;
        if (m != kModWindows) {
            out.push_back(EditPartRect(m));
            continue;
        }
        size_t before = out.size();
        for (int idx = 1; idx <= ItemCount(); ++idx)
            if (IsTileVisible(idx)) out.push_back(TileRect(idx));
        if (out.size() == before) out.push_back(EditPartRect(m));  // 没有窗口：那句“没有打开的窗口”
    }
    for (int i = 0; i < 2; ++i)
        if (RowSlider(i)) out.push_back(SliderRect(i));
    if (s_radioCount > 0) out.push_back(EditPartRect(kPartRadios));
    return out;
}

// 重新看每块底下有多亮、用哪套配色，把“字和主题反过来”的地方交给玻璃（Glass::SetFlip）。位置和背景都没变就不算。
// 返回：kTonesLayer = 内容要重画（有块换了配色），kTonesGlass = 玻璃也要重画（反过来的地方变了）
enum { kTonesLayer = 1, kTonesGlass = 2 };
int UpdateTones() {
    std::vector<RectF> rects;
    if (s_glass.Style() == kGlassLiquid) rects = ToneRects();
    unsigned version = s_glass.Version();
    RECT at = {s_pos.x, s_pos.y, s_width, s_height};
    const float cell = std::max(4.0f, Px(6));
    const bool theme = s_glass.Light();
    const bool sameGrid = at.right == s_toneAt.right && at.bottom == s_toneAt.bottom &&
                          cell == s_toneCell && theme == s_toneGridLight &&
                          std::equal(rects.begin(), rects.end(), s_tones.begin(), s_tones.end(),
                                     [](const RectF& rect, const ToneRegion& tone) { return rect.Equals(tone.rect) != FALSE; });
    if (sameGrid && version == s_toneVersion && EqualRect(&at, &s_toneAt)) return 0;
    s_toneVersion = version;
    s_toneAt = at;
    s_toneCell = cell;
    s_toneGridLight = theme;
    bool anyFlip = false;
    std::vector<ToneRegion> tones;
    tones.reserve(rects.size());
    for (const RectF& r : rects) {
        float luma = s_glass.BaseLuma(r, s_pos);
        // 上次这块已经反过来了：要多越回去一点才换回主题，背景在分界附近变来变去时字色不跟着闪
        bool was = false;
        for (const ToneRegion& t : s_tones)
            if (t.rect.Equals(r)) {
                was = t.light != theme;
                break;
            }
        // 白字、深色字在多亮的底上一样清楚：大约 122。偏向主题一点，差不多的时候不换
        bool flip = theme ? luma < (was ? 126.0f : 116.0f) : luma > (was ? 118.0f : 128.0f);
        tones.push_back({r, flip != theme});
        anyFlip |= flip;
    }
    bool before = std::any_of(s_tones.begin(), s_tones.end(), [&](const ToneRegion& t) { return t.light != theme; });
    bool relit = before != anyFlip || (anyFlip && tones.size() != s_tones.size());  // 都照主题时位置变了没关系
    for (size_t i = 0; i < tones.size() && !relit && anyFlip; ++i) relit = tones[i].light != s_tones[i].light;
    s_tones.swap(tones);
    // 背景帧变了只需重新判断各块的亮暗。配色和位置相同，继续用原来的过渡表。
    if (sameGrid && !relit) return 0;
    int result = relit ? kTonesLayer : 0;

    // 玻璃那张表：面板上每一格跟离它最近的那块走（在哪块里面就是那块），再糊一下，两块交界处慢慢过渡
    if (!anyFlip) return s_glass.SetFlip({}, {}, 0, 0, 1) ? result | kTonesGlass : result;
    int gw = std::max(1, static_cast<int>(std::ceil(s_width / cell))), gh = std::max(1, static_cast<int>(std::ceil(s_height / cell)));
    std::vector<float> grid(static_cast<size_t>(gw) * gh), tmp(grid.size());
    for (int gy = 0; gy < gh; ++gy) {
        for (int gx = 0; gx < gw; ++gx) {
            float px = (gx + 0.5f) * cell, py = (gy + 0.5f) * cell, best = 1e30f;
            bool flip = false;
            for (const ToneRegion& t : s_tones) {
                float dx = std::max({t.rect.X - px, 0.0f, px - (t.rect.X + t.rect.Width)});
                float dy = std::max({t.rect.Y - py, 0.0f, py - (t.rect.Y + t.rect.Height)});
                if (dx * dx + dy * dy < best) {
                    best = dx * dx + dy * dy;
                    flip = t.light != theme;
                }
            }
            grid[static_cast<size_t>(gy) * gw + gx] = flip ? 1.0f : 0.0f;
        }
    }
    // 横竖各糊几遍（3 格平均）：反过来的那张糊两遍，交界处十来个像素慢慢过渡；“离得多近”那张多糊几遍、放大，
    // 挨着反过来的格子大半块都算近
    auto blur = [&](std::vector<float>& v, int passes) {
        for (int pass = 0; pass < passes; ++pass) {
            for (int gy = 0; gy < gh; ++gy)
                for (int gx = 0; gx < gw; ++gx) {
                    const float* row = &v[static_cast<size_t>(gy) * gw];
                    tmp[static_cast<size_t>(gy) * gw + gx] =
                        (row[std::max(gx - 1, 0)] + row[gx] + row[std::min(gx + 1, gw - 1)]) / 3;
                }
            for (int gy = 0; gy < gh; ++gy)
                for (int gx = 0; gx < gw; ++gx)
                    v[static_cast<size_t>(gy) * gw + gx] = (tmp[static_cast<size_t>(std::max(gy - 1, 0)) * gw + gx] +
                                                            tmp[static_cast<size_t>(gy) * gw + gx] +
                                                            tmp[static_cast<size_t>(std::min(gy + 1, gh - 1)) * gw + gx]) /
                                                           3;
        }
    };
    std::vector<float> nearby = grid;
    blur(grid, 2);
    blur(nearby, 5);
    for (float& n : nearby) n = std::min(1.0f, n * 3);
    return s_glass.SetFlip(std::move(grid), std::move(nearby), gw, gh, cell) ? result | kTonesGlass : result;
}

void Render(float slide, BYTE alpha) {
    if (!s_hwnd || s_width <= 0 || s_height <= 0 || !EnsureCanvas()) return;
    if (int tones = UpdateTones()) {
        if (tones & kTonesGlass) s_baseValid = false;
        s_layerValid = false;
    }

    // 横排时往下滑出去，竖排时往屏幕边那一侧滑出去
    int moved = static_cast<int>(std::lround(slide)), dx = 0, dy = moved;
    if (Vertical()) {
        dy = 0;
        dx = s_edge == kEdgeLeft ? -moved : moved;
    }
    size_t count = static_cast<size_t>(s_width) * s_height;
    if (moved == 0 && s_baseValid && s_base.size() == count) {
        memcpy(s_bits, s_base.data(), count * sizeof(DWORD));
    } else {
        s_glass.Prepare(s_width, s_height, RectF(s_L.panelX, s_L.panelY, s_L.panelW, s_L.panelH), s_L.radius);
        s_glass.Render(s_bits, s_pos, dy, dx);
        if (moved == 0) {
            s_base.assign(s_bits, s_bits + count);
            s_baseValid = true;
        }
    }

    // 托盘翻页、媒体按钮弹出时内容每帧都在动，照常每帧重画
    bool flipping = TrayFlipping() || MediaAnimating() || ModulesSliding();
    if (!s_layerValid || s_layer.size() != count || flipping) {
        s_layer.assign(count, 0);
        Bitmap layer(s_width, s_height, s_width * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(s_layer.data()));
        Graphics g(&layer);
        SetupGraphics(g);
        DrawContent(g);
        s_layerValid = !flipping;
    }
    if (s_pillIndex >= 0) {
        Bitmap canvas(s_width, s_height, s_width * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(s_bits));
        Graphics g(&canvas);
        SetupGraphics(g);
        g.TranslateTransform(static_cast<REAL>(dx), static_cast<REAL>(dy));
        RectF at = TileRect(s_pillIndex);
        Tone tone(RectF(s_pillAt.X, s_pillAt.Y, at.Width, at.Height));
        DrawPill(g);
    }
    BlendLayer(dx, dy);

    SIZE size = {s_width, s_height};
    POINT src = {0, 0};
    BLENDFUNCTION blend = {AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA};
    if (UpdateLayeredWindow(s_hwnd, nullptr, &s_pos, &size, s_canvasDC, &src, 0, &blend, ULW_ALPHA) &&
        alpha && s_open && !s_preview && s_metrics.started >= 0 && s_metrics.firstFrameMs < 0)
        s_metrics.firstFrameMs = NowMs() - s_metrics.started;
    SyncThumb();
}

// ---- 玻璃后面的背景实时刷新 ----
// 每条栏单独确认截到的是背后的画面。排除暂时失效时试普通桌面截图，稍后还能重新校验。
// 设置里的预览、开始菜单模式、弹出 / 收起动画中、拖边拖面板时不刷新

enum class LiveCaptureMode { Unchecked, WithLayered, WithoutLayered };
LiveCaptureMode s_liveMode = LiveCaptureMode::Unchecked;
bool s_liveUsedAffinity = false;  // 校验这条截图路径时是否打开了窗口排除
bool s_captureRetryLogged = false;
bool s_excluded = false;        // 现在截图时排除着本窗口
double s_excludedAt = 0;        // 什么时候打开的排除
int s_still = 0;                // 背景连续几次没变
UINT s_shotSeq = 0;             // 背景换过一次（重新弹出）就加一，截到一半的旧结果不要
GlassCapture s_liveCapture;

bool SetExclude(bool on) {
    if (on == s_excluded) return true;
    if (!on) {
        SetWindowDisplayAffinity(s_hwnd, WDA_NONE);
        s_excluded = false;
        return true;
    }
    // 旧系统会把 WDA_EXCLUDEFROMCAPTURE 当成 WDA_MONITOR，留下一块黑色。
    if (DWORD build = WindowsBuild(); build && build < 19041) return false;
    if (!SetWindowDisplayAffinity(s_hwnd, 0x00000011 /* WDA_EXCLUDEFROMCAPTURE */)) return false;
    s_excluded = true;
    s_excludedAt = NowMs();
    return true;
}

struct PanelCaptureSamples {
    int total = 0, equal = 0, content = 0, equalContent = 0;

    bool ContainsPanelContent() const { return content >= 12 && equalContent * 10 >= content * 9; }
};

RECT PanelCaptureArea() {
    const LONG inset = static_cast<LONG>(Px(6));
    const RECT inner{s_pos.x + static_cast<LONG>(s_L.panelX) + inset, s_pos.y + static_cast<LONG>(s_L.panelY) + inset,
                     s_pos.x + static_cast<LONG>(s_L.panelX + s_L.panelW) - inset,
                     s_pos.y + static_cast<LONG>(s_L.panelY + s_L.panelH) - inset};
    const RECT canvas{s_pos.x, s_pos.y, s_pos.x + s_canvasW, s_pos.y + s_canvasH};
    RECT screen;
    IntersectRect(&screen, &inner, &canvas);
    return screen;
}

// 优先比对图标和文字，以免把和玻璃同色的背景当成本窗口。
PanelCaptureSamples SamplePanelCapture(const RECT& area, const std::vector<DWORD>& pixels) {
    PanelCaptureSamples samples;
    const LONG width = area.right - area.left, height = area.bottom - area.top;
    if (!s_bits || s_lastAlpha != 255 || s_canvasW != s_width || s_canvasH != s_height ||
        width <= 0 || height <= 0 || pixels.size() != static_cast<size_t>(width) * height) return samples;
    const bool hasContent = s_baseValid && s_base.size() == static_cast<size_t>(s_canvasW) * s_canvasH &&
                            s_layer.size() == s_base.size();
    const RECT panel = PanelCaptureArea();
    RECT overlap;
    if (!IntersectRect(&overlap, &area, &panel)) return samples;
    for (LONG y = overlap.top; y < overlap.bottom; y += 2) {
        const size_t drawnRow = static_cast<size_t>(y - s_pos.y) * s_canvasW;
        const size_t actualRow = static_cast<size_t>(y - area.top) * width;
        for (LONG x = overlap.left; x < overlap.right; x += 2) {
            const size_t index = drawnRow + (x - s_pos.x);
            const DWORD drawn = s_bits[index];
            if ((drawn >> 24) != 255) continue;
            const DWORD actual = pixels[actualRow + (x - area.left)];
            const bool same = ((drawn ^ actual) & 0x00FFFFFF) == 0;
            ++samples.total;
            samples.equal += same;
            if (hasContent && ((s_base[index] ^ drawn) & 0x00FFFFFF) && (s_layer[index] >> 24) >= 128) {
                ++samples.content;
                samples.equalContent += same;
            }
        }
    }
    return samples;
}

bool ProbeLiveCapture(bool includeLayered) {
    if (!s_bits || s_lastAlpha != 255 || s_canvasW != s_width || s_canvasH != s_height) return false;
    RECT screen = PanelCaptureArea();
    if (IsRectEmpty(&screen)) return false;
    MONITORINFO info{sizeof(info)};
    if (GetMonitorInfoW(MonitorFromRect(&screen, MONITOR_DEFAULTTONEAREST), &info)) {
        RECT visible;
        if (!IntersectRect(&visible, &screen, &info.rcMonitor)) return false;
        screen = visible;
    }
    std::vector<DWORD> pixels;
    if (!CaptureScreen(screen, pixels, includeLayered)) return false;
    const PanelCaptureSamples samples = SamplePanelCapture(screen, pixels);
    return samples.content >= 12 ? !samples.ContainsPanelContent() : samples.total >= 12 && samples.equal * 10 < samples.total * 9;
}

LiveCaptureMode ChooseLiveCaptureMode(bool excluded) {
    if (excluded && ProbeLiveCapture(true)) return LiveCaptureMode::WithLayered;
    return ProbeLiveCapture(false) ? LiveCaptureMode::WithoutLayered : LiveCaptureMode::Unchecked;
}

RECT GrowArea();
RECT PanelRectAt(const Layout& L, POINT origin);

// 平时只截玻璃所在区域。阴影和栏外标题由程序绘制，Glass::Shoot 会给折射和模糊另留取样边距。
// 编辑时保留可拖动的范围，挪模块时还能取到新位置后面的背景。
RECT LiveWindow() {
    return s_editing ? GrowArea() : PanelRectAt(s_L, s_pos);
}

bool LivePaused() { return s_anim != Anim::None || s_resize || s_movePanel || s_menuOpen; }

// 收起时让旧结果作废，正在截的任务结束后才安排下一张。
void StopLive() {
    KillTimer(s_hwnd, kTimerLive);
    ++s_shotSeq;
    s_liveMode = LiveCaptureMode::Unchecked;
    s_captureRetryLogged = false;
    SetExclude(false);
}

void OnShot();

// 该截下一张了：先打开排除、等它生效，再交给后台
void LiveTick() {
    KillTimer(s_hwnd, kTimerLive);
    if (!s_open || s_preview || s_compact) return;
    if (s_liveCapture.Pending()) {
        OnShot();
        if (s_liveCapture.Pending()) SetTimer(s_hwnd, kTimerLive, 250, nullptr);
        return;
    }
    if (LivePaused()) {
        SetTimer(s_hwnd, kTimerLive, 100, nullptr);
        return;
    }
    const bool needsAffinity = s_liveMode != LiveCaptureMode::WithoutLayered || s_liveUsedAffinity;
    const bool excluded = needsAffinity && SetExclude(true);
    double wait = excluded ? std::max(0.0, kExcludeSettleMs - (NowMs() - s_excludedAt)) : 0;
    if (wait > 0) {
        SetTimer(s_hwnd, kTimerLive, static_cast<UINT>(std::ceil(wait)), nullptr);
        return;
    }
    if (s_liveMode != LiveCaptureMode::Unchecked && excluded != s_liveUsedAffinity)
        s_liveMode = LiveCaptureMode::Unchecked;
    if (s_liveMode == LiveCaptureMode::Unchecked) {
        s_liveMode = ChooseLiveCaptureMode(excluded);
        if (s_liveMode == LiveCaptureMode::Unchecked) {
            if (!s_captureRetryLogged) Log(L"迷你任务栏：暂时截不到栏后画面，稍后重试（第 %d 条）", s_cur + 1);
            s_captureRetryLogged = true;
            SetExclude(false);
            SetTimer(s_hwnd, kTimerLive, 1000, nullptr);
            return;
        }
        if (s_liveMode == LiveCaptureMode::WithoutLayered)
            Log(L"迷你任务栏：使用普通桌面截图刷新玻璃（第 %d 条）", s_cur + 1);
        s_liveUsedAffinity = excluded;
        if (s_captureRetryLogged) Log(L"迷你任务栏：恢复玻璃实时刷新（第 %d 条）", s_cur + 1);
        s_captureRetryLogged = false;
    }
    bool started = s_liveCapture.Start(s_hwnd, WM_APP_SHOT, s_shotSeq, LiveWindow(), s_scale, s_glass, true,
                                       s_liveMode == LiveCaptureMode::WithLayered);
    // 消息队列满时完成通知可能没投递成功，定时器仍能取走结果。
    SetTimer(s_hwnd, kTimerLive, started ? 250 : 500, nullptr);
}

void Render(float slide, BYTE alpha);
void RequestFrame();

// 后台截完了：变了（而且这期间没重新弹出、截的范围没变）就换上重画。背景在变就尽快再截；一直没变就关掉排除，隔一会儿再看
void OnShot() {
    auto job = s_liveCapture.Take();
    if (!job || !s_open || s_preview || s_compact) return;
    RECT now = LiveWindow();
    if (job->generation == s_shotSeq && job->capturedPixels) {
        ++s_metrics.captures;
        s_metrics.pixels += job->capturedPixels;
    }
    if (job->generation == s_shotSeq && job->style == s_glass.Style() && job->scale == s_scale &&
        EqualRect(&job->window, &now) && !LivePaused()) {
        if (job->changed) {
            if (SamplePanelCapture(job->shot.area, job->shot.raw).ContainsPanelContent()) {
                s_liveMode = LiveCaptureMode::Unchecked;
                SetExclude(false);
                SetTimer(s_hwnd, kTimerLive, 100, nullptr);
                return;
            }
            s_glass.Adopt(std::move(job->shot), job->scale);
            s_baseValid = false;
            RequestFrame();  // 与已排队的动画、时钟或鼠标重绘合并
            s_still = 0;
        } else {
            ++s_still;
        }
    }
    if (s_still >= (SavingPower() ? 3 : kStillTicks)) SetExclude(false);
    SetTimer(s_hwnd, kTimerLive, CaptureInterval(s_still), nullptr);
}

void RequestFrame() {
    if (s_framePosted || !s_hwnd) return;
    s_framePosted = PostMessageW(s_hwnd, WM_APP_FRAME, 0, 0) != FALSE;
}

bool MouseButtonDown() {
    for (int vk : {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2})
        if (GetAsyncKeyState(vk) & 0x8000) return true;
    return false;
}

void EndStartMode() {
    s_startPending = s_startMode = s_followStart = false;
    s_startTyped.clear();
    KillTimer(s_hwnd, kTimerStart);
}

void EndTrayMode() {
    s_trayMode = false;
    s_trayHot = -1;
    KillTimer(s_hwnd, kTimerTrayMenu);
}

void EndHoverOpen() {
    s_hoverOpen = false;
    KillTimer(s_hwnd, kTimerHoverLeave);
}

void EndSliderDrag(bool cancelled) {
    if (s_drag == kNone) return;
    s_drag = kNone;
    if (cancelled) s_ignoreLeftUp = true;
    if (GetCapture() == s_hwnd) ReleaseCapture();
}

IconPress EndIconPress(bool cancelled) {
    IconPress press = std::exchange(s_iconPress, IconPress{});
    if (press.index < 0) return press;
    if (press.window) HideSnapPreview();
    if (cancelled) {
        s_ignoreLeftUp = true;
        if (press.hasDragImage) TrayDrag_End(false);
    }
    s_hoverTray = -1;
    s_overTray = false;
    if (GetCapture() == s_hwnd) ReleaseCapture();
    if (press.IsTile()) s_hover = -1;
    if (press.phase == IconPressPhase::Dragging) SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    return press;
}

void FinishEditing(bool apply);
void HideOne(const wchar_t* reason = L"收起");
void HidePeers();
void StopStatusTimerIfIdle();
void UpdatePopupClickWatch();

void HideNow() {
    bool wasPreview = s_preview;
    if (s_editing) FinishEditing(false);
    s_editHover = kPartNone;
    s_hoverModule = -1;
    HideThumb();
    EndIconPress(true);
    EndStartMode();
    EndTrayMode();
    EndHoverOpen();
    if (s_open && !s_preview)
        Log(L"迷你任务栏%ls收起（开了 %.0f 毫秒）", s_cur ? L"另一条" : L"", NowMs() - s_shownAt);
    FinishPanelMetrics(L"收起");
    s_open = false;
    s_appsPending = false;
    s_preview = false;
    UpdatePopupClickWatch();
    KillTimer(s_hwnd, kTimerPreview);
    KillTimer(s_hwnd, kTimerRefocus);
    if (AnyModuleSet(&ModuleSet::tray)) Tray_Request(false);
    s_anim = Anim::None;
    s_drag = kNone;
    if (GetCapture() == s_hwnd) ReleaseCapture();
    StopStatusTimerIfIdle();
    KillTimer(s_hwnd, kTimerIme);
    StopMediaLeave();
    StopLive();
    ShowWindow(s_hwnd, SW_HIDE);
    Attention_Update();
    bool alone = s_hideAlone || wasPreview;
    s_hideAlone = false;
    if (!alone) HidePeers();  // 点了面板里的内容时，一组一起收起
}

void BeginStart();

// 模块变大小的动画中每帧重新排（格子放大补位的倍数不变，免得一边变一边跳）。动画放完再排最后一次
bool s_scaleLayout = false;

// ---- 两条迷你任务栏 ----
// 每条边有一个窗口，代码只有一份：上面那些 s_ 变量放的是现在载入的那一条，其它的放在 s_panels 里，
// 要处理哪一条就先换上它（InPanel，出了作用域换回来）。窗口的消息、对外的 Popup_ 函数一进来就换到对应的那条。
// 以后加了这种每条各一份的变量，要加进下面的表里；两条共用的（字体、读到过的亮度这些）不加
#define TP_PANEL_VARS(X) \
    X(s_hwnd) X(s_multiBar) X(s_placed) X(s_frameSeq) X(s_items) X(s_allItems) X(s_filter) X(s_appsPending)\
    X(s_lockedItemsW) X(s_tileGrow) X(s_holderRoom) X(s_keyNav) X(s_menuOpen) X(s_lastMouse)\
    X(s_thumbWant) X(s_thumbIdx) X(s_prevForeground) X(s_keepPrevForeground) X(s_bounds)\
    X(s_trayRowMax) X(s_scale) X(s_monitorScale) X(s_dpiPending) X(s_L) X(s_width) X(s_height) X(s_pos)\
    X(s_first) X(s_visible) X(s_hover) X(s_sel) X(s_open) X(s_preview)\
    X(s_previewPercent) X(s_previewAlign) X(s_previewEdge) X(s_previewLook) X(s_look) X(s_edge)\
    X(s_align) X(s_offset) X(s_shownAt) X(s_shownTick) X(s_metrics) X(s_editing) X(s_resize) X(s_resizeFrom)\
    X(s_resizeLenFrom) X(s_resizeDist) X(s_resizeLen) X(s_resizeAt) X(s_resizePinned) X(s_resizeFixed) X(s_resizeFixedLow) X(s_resizeExtra) X(s_edgeClickAt)\
    X(s_edgeClickPt) X(s_editHover) X(s_hoverModule) X(s_scaleModule) X(s_hoverGap) X(s_gapDrag)\
    X(s_gapFromValue) X(s_gapAt) X(s_wheelGap) X(s_scaleFromPercent) X(s_scaleFromK) X(s_scaleAnchor)\
    X(s_scaleDiag) X(s_wheelScaled) X(s_moveModule) X(s_moveOut) X(s_movePanel) X(s_moveAt)\
    X(s_moveCur) X(s_moveStartPos) X(s_movePress) X(s_moveBox0) X(s_moveLand) X(s_dropMarks) X(s_dropTarget) X(s_movePeer)\
    X(s_hideAlone) X(s_guideX)\
    X(s_guideY) X(s_moveNoRoom) X(s_scaleBox0) X(s_scaleAt) X(s_freeFrom) X(s_wheelPanel) X(s_editWheelRest)\
    X(s_editNote) X(s_modFrom) X(s_modStart) X(s_scaleFrom) X(s_scaleStart) X(s_gapFrom)\
    X(s_gapStart) X(s_moveFromPos) X(s_moveFromAlign) X(s_moveFromOffset) X(s_refocused) X(s_anim)\
    X(s_animStart) X(s_lastSlide) X(s_lastAlpha) X(s_hideFromSlide) X(s_hideFromAlpha) X(s_framePosted)\
    X(s_sliderOn) X(s_sliderPill) X(s_sliders) X(s_monitor) X(s_forceMonitor) X(s_hasVolume)\
    X(s_volume) X(s_muted) X(s_brightness) X(s_brightnessEdited) X(s_hoverControl) X(s_drag)\
    X(s_wheelRest) X(s_tray) X(s_trayFirst) X(s_trayStyle) X(s_hoverTray) X(s_overTray) X(s_iconPress)\
    X(s_trayPage) X(s_flipFrom) X(s_flipDir) X(s_flipStart) X(s_trayMode) X(s_trayModeAt)\
    X(s_trayIdleAt) X(s_trayHot) X(s_trayRefocused) X(s_radioCount) X(s_radioIds) X(s_radioRects)\
    X(s_radio) X(s_hoverRadio) X(s_radioFailed) X(s_radioPolls) X(s_showMedia) X(s_showIme)\
    X(s_showBattery) X(s_mediaOpen) X(s_mediaFrom) X(s_mediaStart) X(s_mediaLeaving) X(s_media)\
    X(s_ime) X(s_battery) X(s_clockPainted) X(s_coverFrom) X(s_coverScaled) X(s_drawK)\
    X(s_hoverExtra) X(s_edgeSince) X(s_edgeArmed) X(s_hoverOpen) X(s_hoverAwayAt) X(s_compact)\
    X(s_startPending) X(s_followStart) X(s_startMode) X(s_startSeen) X(s_startTyped) X(s_startAt) X(s_startClosedAt)\
    X(s_glass) X(s_base) X(s_baseValid) X(s_canvasDC) X(s_canvas) X(s_canvasOld)\
    X(s_lens) X(s_lensAmount) X(s_lensAt) X(s_bits) X(s_canvasW) X(s_canvasH) X(s_pillIndex) X(s_pillAt) X(s_pillFrom)\
    X(s_pillTo) X(s_pillStart) X(s_boxFrom) X(s_boxStart) X(s_freePresent) X(s_mediaCutAt) X(s_mediaCut) X(s_layer)\
    X(s_layerValid) X(s_liveMode) X(s_liveUsedAffinity) X(s_captureRetryLogged) X(s_excluded) X(s_excludedAt) X(s_still)\
    X(s_shotSeq) X(s_liveCapture)\
    X(s_scaleLayout) X(s_tones) X(s_toneVersion) X(s_toneAt) X(s_toneCell) X(s_toneGridLight)

struct PanelVars {
#define TP_PANEL_DECL(n) std::remove_cv_t<decltype(n)> v_##n;
    TP_PANEL_VARS(TP_PANEL_DECL)
#undef TP_PANEL_DECL
};
PanelVars s_panels[kPopupPanelCount]{};  // 当前载入的那一格留空
bool s_trayPending = false;  // 托盘在所有面板间共享，一次扫描只需补刷一次
UINT s_vblankSeq = 0;  // 等过几次屏幕刷新（见 FrameWait）

template <class T>
void CopyVar(T& dst, const T& src) {
    if constexpr (std::is_array_v<T>) {
        for (size_t i = 0; i < std::extent_v<T>; ++i) CopyVar(dst[i], src[i]);
    } else if constexpr (std::is_copy_assignable_v<T>) {
        dst = src;
    }
}

void InitPanelStates() {
    for (int panel = 1; panel < kPopupPanelCount; ++panel) {
#define TP_PANEL_INIT(n) CopyVar(s_panels[panel].v_##n, n);
        TP_PANEL_VARS(TP_PANEL_INIT)
#undef TP_PANEL_INIT
    }
}

void SwapPanelState(PanelVars& state) {
    using std::swap;
#define TP_PANEL_SWAP(n) swap(n, state.v_##n);
    TP_PANEL_VARS(TP_PANEL_SWAP)
#undef TP_PANEL_SWAP
}

void Use(int panel) {
    if (panel == s_cur) return;
    SwapPanelState(s_panels[s_cur]);
    SwapPanelState(s_panels[panel]);
    s_cur = panel;
}

// 在这个作用域里处理第 panel 条，出来时换回原来那条
struct InPanel {
    int was;
    explicit InPanel(int panel) : was(s_cur) { Use(panel); }
    ~InPanel() { Use(was); }
    InPanel(const InPanel&) = delete;
    InPanel& operator=(const InPanel&) = delete;
};

int PanelOf(HWND hwnd) {
    for (int panel : kPanelSlots)
        if (hwnd && hwnd == s_panelHwnd[panel]) return panel;
    return -1;
}

void StopStatusTimer() {
    if (HWND hwnd = std::exchange(s_statusTimerWindow, nullptr)) KillTimer(hwnd, kTimerClock);
}

void StopStatusTimerIfIdle() {
    if (s_open) return;
    for (int panel : kPanelSlots)
        if (panel != s_cur && s_panels[panel].v_s_open) return;
    StopStatusTimer();
}

bool PeerOpen(int panel) {
    return panel != s_cur && s_panels[panel].v_s_open && !s_panels[panel].v_s_preview;
}

int OpenPeer() {
    for (int panel : kPanelSlots)
        if (PeerOpen(panel)) return panel;
    return -1;
}

void UpdatePopupClickWatch() {
    const bool open = (s_open && !s_preview) || OpenPeer() >= 0;
    Hook_WatchPopupClicks(open);
    DiagnosticPopupState(open);
}

// 另一条开着时它的面板在屏幕上的位置，没开着为空
RECT PanelRectAt(const Layout& L, POINT o) {
    return {o.x + static_cast<LONG>(L.panelX), o.y + static_cast<LONG>(L.panelY),
            o.x + static_cast<LONG>(L.panelX + L.panelW), o.y + static_cast<LONG>(L.panelY + L.panelH)};
}

RECT PeerRect(int panel) { return PanelRectAt(s_panels[panel].v_s_L, s_panels[panel].v_s_pos); }

RECT PanelBounds(const MONITORINFO& mi, float scale) {
    RECT bounds = Taskbar_IsShownOn(s_monitor) ? mi.rcWork : mi.rcMonitor;
    if (!Vertical()) return bounds;
    if (s_placed == kEdgeAll) {
        LONG middle = bounds.left + (bounds.right - bounds.left) / 2;
        if (s_edge == kEdgeLeft) bounds.right = middle;
        else bounds.left = middle;
    }
    // 底栏开着时，两个侧栏都放在底栏上方。
    for (int panel : kPanelSlots) {
        if (panel == s_cur) continue;
        const PanelVars& peer = s_panels[panel];
        if (!peer.v_s_open || peer.v_s_preview != s_preview || peer.v_s_monitor != s_monitor ||
            peer.v_s_edge != kEdgeBottom)
            continue;
        LONG top = PeerRect(panel).top - static_cast<LONG>(scale * 8) + static_cast<LONG>(peer.v_s_L.margin);
        if (top > bounds.top + (bounds.bottom - bounds.top) / 3) bounds.bottom = std::min(bounds.bottom, top);
        break;
    }
    return bounds;
}

void ApplyPanelDpi() {
    if (!s_dpiPending || !s_open || s_anim != Anim::None || s_menuOpen || s_trayMode || s_drag != kNone ||
        s_iconPress.index >= 0 || EditDragging())
        return;
    s_dpiPending = false;
    MONITORINFO mi = {sizeof(mi)};
    if (!GetMonitorInfoW(s_monitor, &mi)) return;
    const float dpi = MonitorScale(s_monitor);
    const float scale = ScaleForDpi(dpi);
    const RECT bounds = PanelBounds(mi, scale);
    if (dpi == s_monitorScale && EqualRect(&s_bounds, &bounds)) return;
    s_monitorScale = dpi;
    s_bounds = bounds;
    s_lockedItemsW *= scale / s_scale;
    s_scale = scale;
    FitTiles();
    FitScreen();
    s_first = std::clamp(s_first, 0, std::max(0, ItemCount() - s_visible));
    UpdatePlacement();
    s_glass.SetScale(s_scale);
    s_glass.Extend(s_preview ? GrowArea() : LiveWindow());
    ++s_shotSeq;
    s_layerValid = false;
    s_pillIndex = -1;
    s_hover = s_hoverTray = s_hoverRadio = -1;
    s_hoverControl = kNone;
    s_hoverExtra = kExtraNone;
    s_overTray = false;
    HideThumb();
    // 底栏的位置有变化，已重新缩放过的侧栏也要检查一次可用高度。
    if (Vertical()) return;
    for (int panel : kPanelSlots) {
        const PanelVars& peer = s_panels[panel];
        if (panel == s_cur || !peer.v_s_open || peer.v_s_preview != s_preview || peer.v_s_monitor != s_monitor ||
            peer.v_s_edge == kEdgeBottom)
            continue;
        InPanel other(panel);
        s_dpiPending = true;
        RequestFrame();
    }
}

// 动画的下一帧之前等屏幕刷新。两条一起放动画时，这次刷新以后另一条已经等过了就不再等，免得两条轮流各等一次、都只剩一半帧数
void FrameWait() {
    if (s_frameSeq == s_vblankSeq) {
        WaitForVBlank();
        ++s_vblankSeq;
    }
    s_frameSeq = s_vblankSeq;
}

// 这块屏幕设的位置（PopupPlaceFor 的 edge），算出这一条弹在哪条边
void ScaleRelayout() {
    FitTiles(true);
    s_first = std::clamp(s_first, 0, std::max(0, ItemCount() - s_visible));
    UpdatePlacement();
    s_baseValid = false;
    s_layerValid = false;
}

// 诊断：弹出动画放完时窗口在不在屏幕上、中间那一点是不是被别的窗口盖着
void LogShown() {
    if (!g_debugLog || !s_hwnd) return;
    RECT wr = {};
    GetWindowRect(s_hwnd, &wr);
    RECT panel = PanelRectAt(s_L, s_pos);
    POINT mid = {(panel.left + panel.right) / 2, (panel.top + panel.bottom) / 2};
    HWND top = WindowFromPoint(mid);
    HWND topRoot = top ? GetAncestor(top, GA_ROOT) : nullptr;
    Log(L"迷你任务栏%ls弹出动画放完：窗口%ls (%ld,%ld)-(%ld,%ld)，不透明度 %d，中间那一点上是 %ls", s_cur ? L"另一条" : L"",
        IsWindowVisible(s_hwnd) ? L"显示着" : L"没显示", wr.left, wr.top, wr.right, wr.bottom, s_lastAlpha,
        topRoot == s_hwnd ? L"它自己" : (GetClassNameStr(topRoot) + L" " + GetProcessPath(topRoot)).c_str());
}

// 动画的一帧：按时间算出位置画出来，还没播完就等下一次屏幕刷新再画下一帧
void Frame() {
    double now = NowMs();
    float slide = 0;
    BYTE alpha = 255;
    bool more = false, start = false, shown = false;
    bool on = AnimationsOn() && !SavingPower();
    const double elapsed = (now - s_animStart) * g_settings.extra.speed / 100;
    const double fade = g_settings.extra.fade / 100.0;
    if (UpdateLens(now)) { s_layerValid = false; more = true; }
    if (s_anim == Anim::Showing) {
        double t = on ? std::min(1.0, elapsed / (s_compact ? kStartShowMs : kShowMs)) : 1.0;
        slide = static_cast<float>((1 - EaseOutBack(t)) * SlideDistance());
        alpha = static_cast<BYTE>(std::lround(255 * (1 - fade * (1 - std::min(1.0, t * 3)))));
        start = s_startPending && t >= kStartAt;  // 第二段：画完这一帧打开开始菜单
        if (t >= 1) {
            s_anim = Anim::None;
            shown = !s_preview;
        } else {
            more = true;
        }
    } else if (s_anim == Anim::Hiding) {
        double t = on ? std::min(1.0, elapsed / kHideMs) : 1.0;
        if (t >= 1) {
            HideNow();
            return;
        }
        slide = static_cast<float>(s_hideFromSlide + t * t * t * (SlideDistance() - s_hideFromSlide));
        alpha = static_cast<BYTE>(std::lround(s_hideFromAlpha * (1 - t * fade)));
        more = true;
    } else if (!s_open) {
        return;
    }
    ApplyPanelDpi();
    if (s_scaleLayout && s_open) {
        s_scaleLayout = ModulesScaling() || GapChanging() || BoxesChanging();
        ScaleRelayout();
    }
    SyncPill();
    AdvancePill(now);
    more = more || PillMoving() || TrayFlipping() || MediaAnimating() || ModulesSliding() || s_scaleLayout;
    s_lastSlide = slide;
    s_lastAlpha = alpha;
    Render(slide, alpha);
    if (shown) LogShown();
    if (start) BeginStart();
    if (more) {
        FrameWait();
        RequestFrame();
    }
}

void Redraw() {
    if (!s_open) return;
    s_layerValid = false;
    SyncPill();
    if (UpdateLens(NowMs()) || s_anim != Anim::None || PillMoving() || TrayFlipping() || MediaAnimating() || ModulesSliding() || s_scaleLayout)
        RequestFrame();  // 交给动画帧去画
    else Render(0, 255);
}

void RefreshPanelTheme() {
    if (!s_open) return;
    InvalidateSystemAccent();
    if (s_look.theme == kThemeSystem && !s_look.customTint) {
        s_look.light = ThemeIsLight(kThemeSystem, true);
        s_glass.SetLight(s_look.light);
    }
    s_baseValid = s_layerValid = false;
    RequestFrame();
}

HWND ImeTarget() {
    if (HWND foreground = GetForegroundWindow()) return foreground;
    return s_prevForeground;
}

bool UpdateImeLabel(const ImeInfo& fresh) {
    if (fresh.label == s_ime.label && fresh.text == s_ime.text && fresh.canToggle == s_ime.canToggle) return false;
    s_ime = fresh;
    return true;
}

bool RefreshIme() { return s_showIme && UpdateImeLabel(Ime_Get(ImeTarget())); }

void QueueImeRefresh() {
    // 输入法收到切换键后可能稍晚才更新状态。只安排一次短延迟，把同次切换的通知合并。
    if (s_open) SetTimer(s_hwnd, kTimerIme, 45, nullptr);
}

void RefreshOpenImeIndicators() {
    const HWND foreground = GetForegroundWindow();
    HWND queried = nullptr;
    std::optional<ImeInfo> fresh;
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (!s_open || !s_showIme) continue;
        const HWND target = foreground ? foreground : s_prevForeground;
        if (!fresh || queried != target) {
            fresh = Ime_Get(target);
            queried = target;
        }
        if (UpdateImeLabel(*fresh)) {
            s_layerValid = false;
            RequestFrame();
        }
    }
}

bool UpdateBattery(const BatteryInfo& battery) {
    const BatteryInfo previous = std::exchange(s_battery, battery);
    const bool showingEstimate = s_hoverExtra == kExtraBattery && !battery.charging && !battery.plugged;
    return previous.percent != battery.percent || previous.charging != battery.charging || previous.plugged != battery.plugged ||
           (showingEstimate && (previous.secondsLeft / 60 != battery.secondsLeft / 60 ||
                                (previous.secondsLeft > 0) != (battery.secondsLeft > 0)));
}

bool PanelBusy() {
    return s_iconPress.index >= 0 || s_drag != kNone || s_editing || s_menuOpen || s_trayMode;
}

void RefreshSearchResults();

void PollPanelStatus() {
    if (s_trayPending) Popup_TrayChanged();
    RefreshOpenImeIndicators();
    struct VolumeState { bool available = false, muted = false; float level = 0; };
    std::optional<VolumeState> volume;
    std::optional<BatteryInfo> battery;
    std::optional<SYSTEMTIME> time;
    bool queryMedia = false;
    HWND queryRadio = nullptr;
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (!s_open) continue;
        if (s_appsPending) RefreshSearchResults();
        bool changed = false;
        if (s_sliderOn[0] && s_drag != kVolumeTrack) {
            if (!volume) {
                volume.emplace();
                volume->available = Volume_Get(volume->level, volume->muted);
            }
            changed |= s_hasVolume != volume->available;
            s_hasVolume = volume->available;
            if (s_hasVolume) {
                changed |= s_volume != volume->level || s_muted != volume->muted;
                s_volume = volume->level;
                s_muted = volume->muted;
            }
        }
        if (s_showBattery) {
            if (!battery) battery = Battery_Get();
            changed |= UpdateBattery(*battery);
        }
        if (s_L.clockW > 0) {
            if (!time) GetLocalTime(&time.emplace());
            changed |= ClockText(*time) != s_clockPainted;
        }
        queryMedia |= s_showMedia;
        // Wi-Fi 刚打开还没连上时，每两秒查询一次。收到的结果会同步到其它栏。
        const RadioInfo& wifi = s_radio[kRadioWifi];
        if (std::find(s_radioIds, s_radioIds + s_radioCount, kRadioWifi) != s_radioIds + s_radioCount &&
            wifi.status == kRadioOn && !wifi.switching && wifi.network.empty() && s_radioPolls < 30 &&
            ++s_radioPolls % 2 == 0 && !queryRadio)
            queryRadio = s_hwnd;
        if (changed) s_layerValid = false;
        if (!s_layerValid || s_dpiPending) RequestFrame();
        else if (!s_thumbWant.empty() || Thumb_IsShown(s_hwnd)) SyncThumb();
    }
    if (queryRadio) Radios_Query(queryRadio);
    if (queryMedia) Media_Query();
}

// 托盘图标翻页（堆叠、不止一页时），转一圈回到头；一行大图标放不下时滚动 delta 个，到头就停
void FlipTray(int delta) {
    if (s_trayStyle == kTrayRow) {
        int last = std::max(0, TrayCells() - TrayRowVisible());
        int first = std::clamp(s_trayFirst + delta, 0, last);
        if (first == s_trayFirst) return;
        s_trayFirst = first;
    } else {
        int pages = TrayPages();
        if (pages <= 1 || delta == 0) return;
        s_flipFrom = s_trayPage;
        s_flipDir = delta > 0 ? 1 : -1;
        s_flipStart = NowMs();
        s_trayPage = ((s_trayPage + delta) % pages + pages) % pages;
    }
    POINT pt{};  // 鼠标下换成了新一页的图标
    s_hoverTray = GetCursorPos(&pt) && ScreenToClient(s_hwnd, &pt) ? TrayAt(pt.x, pt.y) : -1;
    Redraw();
}

// 鼠标停在托盘图标上时，左右方向键翻页（一行大图标时滚动）
bool FlipTrayUnderMouse(int delta) {
    if (!TrayScrolls()) return false;
    POINT pt{};
    if (!GetCursorPos(&pt) || WindowFromPoint(pt) != s_hwnd || !ScreenToClient(s_hwnd, &pt)) return false;
    if (!OverTray(pt.x, pt.y)) return false;
    FlipTray(delta);
    return true;
}

void MoveSelection(int delta) {
    if (StartShown()) {
        int count = ItemCount() + 1;
        s_sel = ((s_sel + delta) % count + count) % count;
    } else {  // 开始按钮放到了另一条上：只在格子里选
        int count = ItemCount();
        s_sel = count == 0 ? -1 : ((std::max(s_sel, 1) - 1 + delta) % count + count) % count + 1;
    }
    s_hover = -1;
    s_hoverControl = kNone;  // 鼠标停在调节条上时，标题也要换成选中的窗口
    s_hoverRadio = -1;
    s_hoverExtra = kExtraNone;
    s_hoverTray = -1;
    s_overTray = false;
    s_keyNav = true;
    EnsureVisible(s_sel);
    Redraw();
}

// 默认选中当前窗口，没有的话选第一个打开的窗口，再没有就选第一个格子
int DefaultSelection() {
    for (int i = 0; i < ItemCount(); ++i)
        if (s_items[i].active) return i + 1;
    for (int i = 0; i < ItemCount(); ++i)
        if (s_items[i].hwnd) return i + 1;
    return !s_items.empty() ? 1 : StartShown() ? 0 : -1;
}

std::vector<Tile> GroupTiles(const std::vector<Tile>& items, const std::wstring& filter = {}) {
    std::vector<Tile> result;
    result.reserve(items.size());
    std::unordered_map<std::wstring, size_t> groups;
    for (const Tile& item : items) {
        int score = 0;
        if (!filter.empty()) {
            score = SearchScore(item.search, filter, &item.searchIndex);
            if (!score) continue;
            score += UsageBonus(item.UsageKey()) + (item.hwnd ? 12 : 0);
        }
        if (!g_settings.groupWindows || !item.hwnd || item.appKey.empty()) {
            result.push_back(item);
            result.back().score = score;
            continue;
        }
        auto [group, first] = groups.try_emplace(item.appKey, result.size());
        if (first) {
            result.push_back(item);
            result.back().score = score;
            continue;
        }
        Tile& stack = result[group->second];
        stack.score = std::max(stack.score, score);
        if (stack.windows.empty()) stack.windows.push_back(stack.hwnd);
        stack.windows.push_back(item.hwnd);
        if (item.active && !stack.active) {
            stack.hwnd = item.hwnd;
            stack.active = true;
            stack.title = item.title;
            stack.icon = item.icon;
        }
        if (stack.pinOrder < 0 && item.pinOrder >= 0) {
            stack.launch = item.launch;
            stack.pinName = item.pinName;
            stack.pinIcon = item.pinIcon;
            stack.pinOrder = item.pinOrder;
        }
        if (stack.pinIcon) stack.icon = stack.pinIcon;
    }
    return result;
}

// 打了字：只留下标题、应用名或程序名里有这些字的格子，后面再补上开始菜单里匹配的应用。
// 面板宽度保持不变（玻璃背景是弹出时按这个大小截的），放不下就左右滚动。
// keep：字没变、只是后台读完了应用列表，选着的、滚到的位置不动
void ApplyFilter(bool keep = false) {
    s_appsPending = false;
    const double began = NowMs();
    if (s_lockedItemsW <= 0) s_lockedItemsW = s_L.itemsW;
    HWND keepHwnd = nullptr;
    std::wstring keepLaunch;
    int keepFirst = s_first;
    if (keep && s_sel >= 1 && s_sel <= static_cast<int>(s_items.size())) {
        keepHwnd = s_items[s_sel - 1].hwnd;
        keepLaunch = s_items[s_sel - 1].launch;
    }
    std::wstring f = ExpandAlias(ToLower(s_filter));
    s_items = GroupTiles(s_allItems, f);
    if (!f.empty()) {
        int iconPx = IconPx();
        for (const InstalledApp& a : Apps_Match(f, kMaxAppMatches)) {
            // 同名的开始菜单项、设置页、文件和窗口可以是不同目标，只按启动路径或应用 ID 合并。
            if (a.launch.empty()) continue;
            constexpr wchar_t prefix[] = L"shell:AppsFolder\\";
            const auto id = _wcsnicmp(a.launch.c_str(), prefix, ARRAYSIZE(prefix) - 1) == 0
                                ? L"id:" + ToLower(a.launch.substr(ARRAYSIZE(prefix) - 1)) : std::wstring{};
            const bool shown = std::any_of(s_items.begin(), s_items.end(), [&](const Tile& t) {
                return (!t.launch.empty() && !_wcsicmp(t.launch.c_str(), a.launch.c_str())) ||
                       (!id.empty() && t.appKey == id);
            });
            if (shown) continue;
            auto icon = Catalog_Icon(a.launch, iconPx);
            s_items.push_back({a.name, icon, nullptr, false, a.launch, a.name, icon, a.search});
            s_items.back().score = a.score;
            s_items.back().local = a.local;
        }
        const std::wstring result = Calculate(f);
        if (!result.empty()) {
            Tile answer;
            answer.title = L"= " + result + (UiEnglish() ? L"  ·  Enter to copy" : L"  ·  回车复制");
            answer.launch = L"=" + result;
            answer.score = 2000;
            s_items.push_back(std::move(answer));
        }
        std::stable_sort(s_items.begin(), s_items.end(), [](const Tile& a, const Tile& b) { return a.score > b.score; });
    }
    ComputeLayout();
    s_first = 0;
    s_hover = -1;
    s_hoverControl = kNone;
    s_hoverRadio = -1;
    s_hoverExtra = kExtraNone;
    s_hoverTray = -1;
    s_pillIndex = -1;
    s_sel = f.empty() ? DefaultSelection() : (s_items.empty() ? -1 : 1);  // 没有匹配的就什么都不选
    s_keyNav = !f.empty();
    if (keep && (keepHwnd || !keepLaunch.empty()))
        for (size_t i = 0; i < s_items.size(); ++i)
            if (keepHwnd ? s_items[i].ContainsWindow(keepHwnd) : !s_items[i].hwnd && s_items[i].launch == keepLaunch) {
                s_sel = static_cast<int>(i) + 1;
                s_first = std::max(0, std::min(keepFirst, ItemCount() - s_visible));
                break;
            }
    s_thumbIdx = -1;  // 格子重新排过：缩略图按新位置摆
    EnsureVisible(s_sel);
    Redraw();
    if (!keep && !f.empty()) s_lastSearchMs = NowMs() - began;
}

void RefreshSearchResults() {
    s_appsPending = false;
    if (!s_open || s_preview || s_filter.empty() || !WindowsShown()) return;
    if (PanelBusy()) s_appsPending = true;
    else ApplyFilter(true);
}

void Launch(const std::wstring& target) {
    if (target.rfind(L"=", 0) == 0) {
        if (CopyPlainText(s_hwnd, target.substr(1))) HideNow();
        else MessageBeep(MB_ICONWARNING);
        return;
    }
    if (std::any_of(s_items.begin(), s_items.end(), [&](const Tile& item) { return item.local && item.launch == target; })) {
        LaunchApp(target);
        HideNow();
        return;
    }
    if (target.rfind(L"ms-settings:", 0) != 0) RecordAppUse(target);
    LaunchApp(target);  // 趁本窗口还在前台时启动，新程序才能顺利拿到前台
    HideNow();
}

// 点了 Wi-Fi / 蓝牙按钮：切过去，按钮马上显示成要切成的样子（颜色淡一点），切完了后台线程再通知
void ToggleRadio(int k) {
    if (k < 0 || k >= s_radioCount) return;
    int id = s_radioIds[k];
    if (!RadioUsable(id)) return;
    s_radioFailed &= ~(1 << id);
    Radios_Set(id, s_radio[id].status != kRadioOn, s_hwnd);
    s_radio[id] = Radios_Get(id);
    Redraw();
}

// 右键 Wi-Fi / 蓝牙按钮：弹出系统自己的快捷列表（Wi-Fi：网络列表，Win10、Win11 都有；蓝牙：Win11 快速设置里的设备列表），
// 打不开时（没有程序能打开这个链接，或者 Win10 的蓝牙）退回系统设置里对应的页面
void OpenRadioPanel(int k) {
    if (k < 0 || k >= s_radioCount) return;
    bool wifi = s_radioIds[k] == kRadioWifi;
    const wchar_t* panel = wifi ? L"ms-availablenetworks:" : IsWindows11() ? L"ms-actioncenter:controlcenter/bluetooth" : nullptr;
    if (panel) {
        AllowSetForegroundWindow(ASFW_ANY);
        SHELLEXECUTEINFOW sei = {sizeof(sei)};
        sei.fMask = SEE_MASK_FLAG_NO_UI;  // 打不开时不弹“选择应用”，改去设置
        sei.lpFile = panel;
        sei.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&sei)) {
            Log(L"右键%ls按钮：打开 %ls", wifi ? L" Wi-Fi " : L"蓝牙", panel);
            HideNow();
            return;
        }
        Log(L"右键%ls按钮：打开 %ls 失败（%lu），改开系统设置", wifi ? L" Wi-Fi " : L"蓝牙", panel, GetLastError());
    }
    Launch(wifi ? L"ms-settings:network-wifi" : L"ms-settings:bluetooth");
}

void EditRelayout(bool fitToScreen = false);

// 弹出 / 收起媒体按钮（大小不变，按钮在封面上面画），从现在的进度接着播动画
void SetMediaOpen(bool open) {
    StopMediaLeave();
    if (open == s_mediaOpen) return;
    s_mediaFrom = MediaOpenness();
    s_mediaStart = NowMs();
    s_mediaOpen = open;
    Redraw();
}

// 点了媒体按钮、封面、输入法：发命令、展开收起上一首下一首或者切换中英文，马上按新的样子画
void ClickExtra(int extra) {
    if (extra == kExtraCover) {
        SetMediaOpen(!s_mediaOpen);
        return;
    }
    if (extra == kExtraIme) {
        HWND target = ImeTarget();
        if (!Ime_Get(target).canToggle) return;
        if (!Ime_Toggle(target)) Log(L"输入法：切换中英文没成功");
        RefreshIme();
        QueueImeRefresh();
    } else if (extra >= kMediaPrevious && extra <= kMediaNext) {
        if (!MediaEnabled(extra)) return;
        Media_Command(extra);
        s_media = Media_Get();
    } else {
        return;
    }
    Redraw();
}

POINT MenuAnchor(const RectF& r);
HWND ChooseStackWindow(const Tile& item, POINT at, const wchar_t* prompt);

void ActivateWindow(HWND hwnd, bool minimizeActive) {
    if (!IsWindow(hwnd)) {
        HideNow();
        return;
    }
    if (minimizeActive && !IsIconic(hwnd)) {
        HideNow();
        ShowWindowAsync(hwnd, SW_MINIMIZE);  // 异步：那个程序卡住时本程序不跟着卡
        return;
    }
    for (const auto& item : s_items) {
        if (!item.ContainsWindow(hwnd)) continue;
        RecordAppUse(item.UsageKey());
        break;
    }
    s_open = false;  // 切换焦点会触发失活，这里不要再播收起动画
    if (IsIconic(hwnd)) ShowWindowAsync(hwnd, SW_RESTORE);
    ForceForeground(hwnd);  // 趁本窗口还在前台切换焦点
    HideNow();
}

void ActivateIndex(int idx, bool newInstance = false, bool byMouse = false) {
    if (idx == 0) {
        // 开始菜单开着时点的开始按钮：和系统的一样是关掉它（它已经因为点到这里关了），不再打开
        bool closing = NowMs() - s_startClosedAt < 500;
        HideNow();
        if (closing) return;
        Fullscreen_QuietStartMenu();
        SendStartMenu();
        return;
    }
    if (idx < 0 || idx > ItemCount()) return;
    Tile item = s_items[idx - 1];
    if (!item.launch.empty() && (newInstance || !item.hwnd)) {
        Launch(item.launch);
        return;
    }
    if (newInstance) {  // 没固定的窗口：和右键菜单里“再开一个”一样找它的程序
        if (HWND hwnd = LiveWindow(item)) {
            AppTarget app = ResolveAppTarget(hwnd, L"", L"");
            if (!app.launch.empty()) {
                Launch(app.launch);
                return;
            }
        }
    }
    if (item.windows.empty()) {
        ActivateWindow(item.hwnd, item.active && s_filter.empty());
        return;
    }
    if (byMouse) {
        s_hover = s_sel = idx;
        s_keyNav = false;
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, s_hwnd, 0};
        TrackMouseEvent(&track);
        if (ShowThumbNow()) return;
    }
    if (HWND hwnd = ChooseStackWindow(item, MenuAnchor(TileRect(idx)), Tr(L"切换到窗口"))) {
        ActivateWindow(hwnd, false);
    }
}

std::wstring TileSearch(const Tile& tile, const std::wstring& exe) {
    return ToLower(tile.title + L"\n" + tile.pinName + L"\n" + exe);
}

// 最后一个窗口关掉后，把这个固定应用放回未打开的固定应用区。
bool RemoveWindowTile(std::vector<Tile>& tiles, HWND hwnd) {
    auto closed = std::find_if(tiles.begin(), tiles.end(), [&](const Tile& t) { return t.hwnd == hwnd; });
    if (closed == tiles.end()) return false;
    Tile item = std::move(*closed);
    tiles.erase(closed);
    if (item.pinOrder < 0 || std::any_of(tiles.begin(), tiles.end(), [&](const Tile& t) {
            return t.hwnd && t.pinOrder == item.pinOrder;
        })) return true;

    item.hwnd = nullptr;
    item.active = false;
    item.title = item.pinName;
    item.appKey.clear();
    if (item.pinIcon) item.icon = item.pinIcon;
    item.search = TileSearch(item, NormalizeExeName(item.launch));
    item.searchIndex.clear();
    auto at = std::find_if(tiles.begin(), tiles.end(), [&](const Tile& t) {
        return t.hwnd || t.pinOrder > item.pinOrder;
    });
    tiles.insert(at, std::move(item));
    return true;
}

void CloseWindows(const std::vector<HWND>& targets) {
    std::vector<HWND> closed;
    for (HWND hwnd : targets) {
        if (!PostMessageW(hwnd, WM_CLOSE, 0, 0)) {
            DWORD error = GetLastError();
            if (IsWindow(hwnd)) {
                Log(L"关闭窗口失败（%lu）：%ls", error, GetWindowTitle(hwnd).c_str());
                MessageBeep(MB_ICONWARNING);
                continue;
            }
        }
        closed.push_back(hwnd);
    }
    if (closed.empty()) return;

    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (!s_open || s_preview) continue;
        bool changed = false;
        for (HWND hwnd : closed) {
            if (!RemoveWindowTile(s_allItems, hwnd)) continue;
            Thumb_RemoveWindow(s_hwnd, hwnd);
            changed = true;
        }
        if (!changed) continue;
        if (!s_filter.empty()) {
            ApplyFilter(true);
            continue;
        }
        s_items = GroupTiles(s_allItems);
        FitTiles();  // 格子少了：有空的话放大补上
        UpdatePlacement();
        s_first = std::clamp(s_first, 0, std::max(0, ItemCount() - s_visible));
        s_sel = ItemCount() == 0 ? DefaultSelection() : std::min(s_sel, ItemCount());
        s_hover = -1;
        s_hoverTray = -1;
        s_pillIndex = -1;
        s_thumbIdx = -1;
        Redraw();
    }
}

void CloseItem(int idx) {
    if (idx <= 0 || idx > ItemCount()) return;
    const Tile item = s_items[idx - 1];
    if (!item.hwnd) {
        Launch(item.launch);
        return;
    }
    HWND hwnd = item.windows.empty() ? item.hwnd : ChooseStackWindow(item, MenuAnchor(TileRect(idx)), Tr(L"选择要关闭的窗口"));
    if (hwnd) CloseWindows({hwnd});
}

// 右键菜单的命令
enum MenuCmd : UINT {
    kCmdClose = 1,
    kCmdCloseAll,
    kCmdExclude,
    kCmdLaunch,  // 再开一个（运行中）/ 打开（没运行）
    kCmdRunAs,
    kCmdLocation,
    kCmdRestore,
    kCmdMinimize,
    kCmdMaximize,
    kCmdTopmost, kCmdOpaque, kCmdAlpha85, kCmdAlpha70, kCmdAlpha50,
    kCmdSnap = 20,  // 左、右、左上、右上、左下、右下
    kCmdRecent = 100,  // 最近项：kCmdRecent + 序号
    kCmdMoveTo = 200,  // 移到另一块屏幕：kCmdMoveTo + 它在 MonitorsInOrder 里的序号
    kCmdTargetWindow = 1000,  // 堆叠菜单里选单个窗口
};
constexpr size_t kMaxRecent = 10;
constexpr size_t kMaxMenuText = 40;

// 菜单文字：太长的截断加省略号；& 在菜单里是快捷键标记，要写成 &&
std::wstring MenuText(std::wstring text) {
    if (text.size() > kMaxMenuText) {
        size_t cut = kMaxMenuText - 1;
        if (IS_HIGH_SURROGATE(text[cut - 1])) --cut;  // 别把一个字劈成两半
        text = text.substr(0, cut) + L"…";
    }
    std::wstring out;
    for (wchar_t c : text) {
        out += c;
        if (c == L'&') out += L'&';
    }
    return out;
}

// 还原 / 最小化 / 最大化：和系统的窗口菜单一样发 WM_SYSCOMMAND，自己画标题栏的程序也能照自己的方式处理。
// 发不进去（权限比本程序高）时退回 ShowWindowAsync。还原、最大化后和点格子一样切到这个窗口
void WindowCommand(HWND h, WPARAM command) {
    if (!IsWindow(h)) {
        HideNow();
        return;
    }
    if (command == SC_MINIMIZE) {
        HideNow();
        if (!PostMessageW(h, WM_SYSCOMMAND, command, 0)) ShowWindowAsync(h, SW_MINIMIZE);
        return;
    }
    s_open = false;  // 切换焦点会触发失活，这里不要再播收起动画
    if (!PostMessageW(h, WM_SYSCOMMAND, command, 0))
        ShowWindowAsync(h, command == SC_MAXIMIZE ? SW_SHOWMAXIMIZED : SW_RESTORE);
    ForceForeground(h);
    HideNow();
}

// 把窗口挪到另一块屏幕上，再和点格子一样切到它
void MoveToScreen(HWND h, HMONITOR to) {
    if (!IsWindow(h)) {
        HideNow();
        return;
    }
    s_open = false;  // 切换焦点会触发失活，这里不要再播收起动画
    MoveWindowToMonitor(h, to);
    ForceForeground(h);
    HideNow();
}

// 以屏幕工作区为准，奇数像素留给右边和下边。负坐标的副屏也不会留缝。
RECT SnapRect(RECT work, int zone) {
    return ZoneRect(work, zone);
}

bool SnapWindow(HWND window, int zone, HMONITOR target = nullptr) {
    MONITORINFO mi{sizeof(mi)};
    if (!IsWindow(window) || zone < 0 || zone >= 15 || !(GetWindowLongPtrW(window, GWL_STYLE) & WS_THICKFRAME) ||
        !GetMonitorInfoW(target ? target : MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &mi) || IsRectEmpty(&mi.rcWork)) return false;
    RECT rect = SnapRect(mi.rcWork, zone);
    if (IsRectEmpty(&rect)) return false;
    if (IsZoomed(window) || IsIconic(window)) {
        // 一次性还原并调整位置，避免跨线程异步还原覆盖刚设置的尺寸。
        WINDOWPLACEMENT wp{sizeof(wp)};
        if (!GetWindowPlacement(window, &wp)) return false;
        if (!(GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
            OffsetRect(&rect, mi.rcMonitor.left - mi.rcWork.left, mi.rcMonitor.top - mi.rcWork.top);
        wp.flags = WPF_ASYNCWINDOWPLACEMENT;
        wp.rcNormalPosition = rect;
        wp.showCmd = SW_SHOWNOACTIVATE;
        return SetWindowPlacement(window, &wp) != FALSE;
    }
    return SetWindowPos(window, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                        SWP_ASYNCWINDOWPOS | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER) != FALSE;
}

// 开始按钮：和右键系统的开始按钮一样，打开 Win+X 菜单
void ShowStartContextMenu() {
    HideNow();
    Fullscreen_QuietStartMenu();  // 藏着的系统任务栏别因为它弹出来
    SendWinX();
}

// 右键菜单从哪弹：横排在格子上方（菜单底边对着它）；竖排在面板里侧，菜单顶边和格子顶边对齐
UINT MenuAlign() {
    if (!Vertical()) return TPM_BOTTOMALIGN;
    return s_edge == kEdgeLeft ? TPM_LEFTALIGN | TPM_TOPALIGN : TPM_RIGHTALIGN | TPM_TOPALIGN;
}

POINT MenuAnchor(const RectF& r) {  // 客户区坐标
    if (!Vertical()) return {static_cast<LONG>(r.X + r.Width / 2), static_cast<LONG>(r.Y)};
    const Layout& L = s_L;
    float x = s_edge == kEdgeLeft ? L.panelX + L.panelW + Px(4) : L.panelX - Px(4);
    return {static_cast<LONG>(x), static_cast<LONG>(r.Y)};
}

std::vector<HWND> LiveStackWindows(const Tile& item) {
    std::vector<HWND> windows = item.windows;
    if (windows.empty() && item.hwnd) windows.push_back(item.hwnd);
    windows.erase(std::remove_if(windows.begin(), windows.end(), [](HWND hwnd) { return !IsWindow(hwnd); }), windows.end());
    return windows;
}

void AppendWindowChoices(HMENU menu, const std::vector<HWND>& windows, HWND active, UINT firstId) {
    for (size_t i = 0; i < windows.size(); ++i) {
        HWND hwnd = windows[i];
        std::wstring title = GetWindowTitle(hwnd);
        if (title.empty()) title = TrF(L"窗口 %d", static_cast<int>(i) + 1);
        if (g_settings.markScreens && GetSystemMetrics(SM_CMONITORS) > 1) {
            int monitor = MonitorNumber(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST));
            if (monitor > 0) title = TrF(L"屏幕 %d · %ls", monitor, title.c_str());
        }
        AppendMenuW(menu, MF_STRING | (hwnd == active ? MF_CHECKED : 0), firstId + i, MenuText(title).c_str());
    }
}

HWND ChooseStackWindow(const Tile& item, POINT at, const wchar_t* prompt) {
    const auto windows = LiveStackWindows(item);
    if (windows.size() < 2) return windows.empty() ? nullptr : windows.front();
    HMENU menu = CreatePopupMenu();
    if (!menu) return nullptr;
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, prompt);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendWindowChoices(menu, windows, item.active ? item.hwnd : nullptr, 1);
    s_menuOpen = true;
    HideThumb();
    Redraw();
    ClientToScreen(s_hwnd, &at);
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | MenuAlign(), at.x, at.y, 0, s_hwnd, nullptr);
    DestroyMenu(menu);
    s_menuOpen = false;
    return s_open && cmd > 0 && cmd <= windows.size() ? windows[cmd - 1] : nullptr;
}

// 右键音量：列出播放设备，选一个设成默认（和系统快速设置里“选择声音输出”一样），音量条跟着换
void ShowAudioMenu() {
    enum { kCmdSound = 1, kCmdDevice = 100 };
    std::vector<AudioDevice> devices = Volume_Devices();
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    if (devices.empty()) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, Tr(L"没有可用的播放设备"));
    for (size_t i = 0; i < devices.size(); ++i)
        AppendMenuW(menu, MF_STRING | (devices[i].current ? MF_CHECKED : 0), kCmdDevice + i, MenuText(devices[i].name).c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdSound, Tr(L"声音设置"));
    const Slider& sl = s_sliders[0];
    POINT at = MenuAnchor(sl.pill ? ModRect(kModVolume, sl.icon) : sl.icon);
    ClientToScreen(s_hwnd, &at);
    s_menuOpen = true;
    HideThumb();
    Redraw();
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY | MenuAlign(), at.x, at.y, 0, s_hwnd,
                              nullptr);
    DestroyMenu(menu);
    s_menuOpen = false;
    if (cmd == kCmdSound) {
        Launch(L"ms-settings:sound");
        return;
    }
    if (cmd >= kCmdDevice && cmd < kCmdDevice + devices.size() && !devices[cmd - kCmdDevice].current) {
        const AudioDevice& d = devices[cmd - kCmdDevice];
        if (Volume_SetDevice(d.id)) Log(L"右键音量：换成播放设备 %ls", d.name.c_str());
    }
    if (!s_open) return;
    RefreshVolume();
    Redraw();
    for (int panel : kPanelSlots) {
        if (!PeerOpen(panel)) continue;
        InPanel other(panel);
        RefreshVolume();
        Redraw();
    }
}

// 右键格子：尽量和系统任务栏的右键菜单一样。
// 运行中的窗口：跳转列表的“最近”项；应用名（再开一个）、以管理员身份运行、打开文件所在的位置；
// 还原 / 最小化 / 最大化、移到另一块屏幕（不止两块时选哪一块）；“最大化时不隐藏任务栏”（关着“最大化或全屏时隐藏任务栏”时是“最大化时隐藏任务栏”）；关闭这个窗口，同一个程序开着好几个窗口时还能一次全关。
// 没运行的固定应用、打字筛选出来的应用：“最近”项；打开、以管理员身份运行、打开文件所在的位置。
// at：菜单的位置（客户区坐标），对齐方式见 MenuAlign
void ShowItemMenu(int idx, POINT at, HWND selected = nullptr) {
    if (idx == 0) {
        ShowStartContextMenu();
        return;
    }
    if (idx < 0 || idx > ItemCount()) return;
    // 菜单开着时格子可能重排（比如应用列表读完了重新筛选），先抄一份，之后按窗口句柄找
    const Tile item = s_items[idx - 1];
    HWND hwnd = selected ? selected : LiveWindow(item);
    if (item.launch.rfind(L"=", 0) == 0 || item.launch.rfind(L"ms-settings:", 0) == 0 || item.local) return;
    if (selected && (!item.ContainsWindow(selected) || !IsWindow(selected))) return;
    if (!hwnd && item.launch.empty()) return;

    AppTarget app = ResolveAppTarget(hwnd, item.launch, item.pinName);
    std::vector<RecentItem> recent = RecentItems(app.appIds, kMaxRecent);
    if (!s_open) return;  // 读外壳时可能处理了别的消息，期间已经收起了

    const auto same = LiveStackWindows(item);
    bool stackMenu = !selected && same.size() > 1;
    std::wstring exeName = hwnd ? WindowExeName(hwnd) : std::wstring();
    // 应用商店应用最小化时偶尔找不到它自己的进程，别把 ApplicationFrameHost 当成它加进排除名单
    if (exeName == L"applicationframehost.exe") exeName.clear();

    std::vector<HMONITOR> screens = hwnd && !stackMenu ? MonitorsInOrder() : std::vector<HMONITOR>();
    HMONITOR here = !screens.empty() ? MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST) : nullptr;

    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    // 两组之间的分隔线：前面有东西、最后一项又不是分隔线时才加
    auto separate = [&] {
        int n = GetMenuItemCount(menu);
        if (n > 0 && !(GetMenuState(menu, n - 1, MF_BYPOSITION) & MF_SEPARATOR))
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    };
    if (!recent.empty()) {
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, Tr(L"最近"));
        for (size_t i = 0; i < recent.size(); ++i)
            AppendMenuW(menu, MF_STRING, kCmdRecent + i, MenuText(recent[i].name).c_str());
    }
    separate();
    if (!app.launch.empty()) AppendMenuW(menu, MF_STRING, kCmdLaunch, hwnd ? MenuText(app.name).c_str() : Tr(L"打开"));
    if (!app.runAs.empty()) AppendMenuW(menu, MF_STRING, kCmdRunAs, Tr(L"以管理员身份运行"));
    if (!app.location.empty()) AppendMenuW(menu, MF_STRING, kCmdLocation, Tr(L"打开文件所在的位置"));
    if (stackMenu) {
        separate();
        if (HMENU sub = CreatePopupMenu()) {
            AppendWindowChoices(sub, same, item.active ? item.hwnd : nullptr, kCmdTargetWindow);
            if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), Tr(L"各窗口操作"))) DestroyMenu(sub);
        }
    } else if (hwnd) {
        separate();
        bool iconic = IsIconic(hwnd), zoomed = IsZoomed(hwnd);
        bool canMaximize = (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_MAXIMIZEBOX) != 0;
        AppendMenuW(menu, MF_STRING | (iconic || zoomed ? 0 : MF_GRAYED), kCmdRestore, Tr(L"还原"));
        AppendMenuW(menu, MF_STRING | (iconic ? MF_GRAYED : 0), kCmdMinimize, Tr(L"最小化"));
        AppendMenuW(menu, MF_STRING | (!zoomed && canMaximize ? 0 : MF_GRAYED), kCmdMaximize, Tr(L"最大化"));
        if (HMENU sub = CreatePopupMenu()) {
            const wchar_t* const zones[] = {L"左半屏", L"右半屏", L"左上角", L"右上角", L"左下角", L"右下角",
                L"1 / 3  ·  1", L"1 / 3  ·  2", L"1 / 3  ·  3", L"1 / 4  ·  1", L"1 / 4  ·  2", L"1 / 4  ·  3",
                L"1 / 4  ·  4", L"自定义左侧", L"自定义右侧"};
            for (UINT i = 0; i < ARRAYSIZE(zones); ++i) {
                if (i == 2 || i == 6 || i == 9 || i == 13) AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
                std::wstring label = Tr(zones[i]);
                if (i >= 13) label += L"  " + std::to_wstring(i == 13 ? g_settings.extra.split : 100 - g_settings.extra.split) + L"%";
                AppendMenuW(sub, MF_STRING, kCmdSnap + i, label.c_str());
            }
            const UINT flags = GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_THICKFRAME ? 0 : MF_GRAYED;
            if (!AppendMenuW(menu, MF_POPUP | flags, reinterpret_cast<UINT_PTR>(sub), Tr(L"贴靠分屏"))) DestroyMenu(sub);
        }
        AppendMenuW(menu, MF_STRING | (GetWindowLongPtrW(hwnd,GWL_EXSTYLE) & WS_EX_TOPMOST ? MF_CHECKED : 0),
                    kCmdTopmost, Tr(L"窗口置顶"));
        if (HMENU opacity = CreatePopupMenu()) {
            const wchar_t* labels[] = {L"100%", L"85%", L"70%", L"50%"};
            for (UINT i=0; i<ARRAYSIZE(labels); ++i) AppendMenuW(opacity, MF_STRING, kCmdOpaque+i, labels[i]);
            if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(opacity), Tr(L"窗口不透明度"))) DestroyMenu(opacity);
        }
        if (screens.size() == 2) {
            AppendMenuW(menu, MF_STRING, kCmdMoveTo + (screens[0] == here ? 1 : 0), Tr(L"移到另一块屏幕"));
        } else if (screens.size() > 2) {
            if (HMENU sub = CreatePopupMenu()) {
                for (size_t i = 0; i < screens.size(); ++i)
                    AppendMenuW(sub, MF_STRING | (screens[i] == here ? MF_GRAYED : 0), kCmdMoveTo + i,
                                MenuText(MonitorLabel(screens[i])).c_str());
                if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), Tr(L"移到另一块屏幕"))) DestroyMenu(sub);
            }
        }
        if (!exeName.empty())
            AppendMenuW(menu, MF_STRING | (IsExceptionExe(exeName) ? MF_CHECKED : 0), kCmdExclude,
                        Tr(g_settings.autoHideOnFullscreen ? L"最大化时不隐藏任务栏" : L"最大化时隐藏任务栏"));
        separate();
        AppendMenuW(menu, MF_STRING, kCmdClose, Tr(L"关闭窗口"));
        SetMenuDefaultItem(menu, kCmdClose, FALSE);
    } else {
        SetMenuDefaultItem(menu, kCmdLaunch, FALSE);
    }
    if (same.size() > 1)
        AppendMenuW(menu, MF_STRING, kCmdCloseAll, TrF(L"关闭全部 %d 个窗口", static_cast<int>(same.size())).c_str());

    s_sel = idx;
    s_menuOpen = true;  // 缩略图会挡住菜单
    HideThumb();
    Redraw();
    POINT screen = at;
    ClientToScreen(s_hwnd, &screen);
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY | MenuAlign(), screen.x, screen.y,
                              0, s_hwnd, nullptr);
    DestroyMenu(menu);
    s_menuOpen = false;

    // 下面这些只用上面抄下来的东西，不碰格子；趁本窗口还在前台时启动，新程序才能顺利拿到前台
    if (cmd >= kCmdRecent && cmd < kCmdRecent + recent.size()) {
        OpenRecentItem(recent[cmd - kCmdRecent], app.exe);
        HideNow();
        return;
    }
    if (cmd == kCmdTopmost || (cmd >= kCmdOpaque && cmd <= kCmdAlpha50)) {
        const BYTE alpha[] = {255,217,179,128};
        const bool ok = cmd == kCmdTopmost ? SetWindowPos(hwnd, GetWindowLongPtrW(hwnd,GWL_EXSTYLE) & WS_EX_TOPMOST ?
            HWND_NOTOPMOST : HWND_TOPMOST, 0,0,0,0, SWP_ASYNCWINDOWPOS | SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE) != FALSE :
            ChangeWindowOpacity(hwnd, alpha[cmd - kCmdOpaque]);
        if (!ok) MessageBeep(MB_ICONWARNING);
        else HideNow();
        return;
    }
    if (cmd >= kCmdSnap && cmd < kCmdSnap + 15) {
        if (!SnapWindow(hwnd, static_cast<int>(cmd - kCmdSnap))) {
            MessageBeep(MB_ICONWARNING);
            return;
        }
        s_open = false;
        ForceForeground(hwnd);
        HideNow();
        return;
    }
    if (cmd >= kCmdMoveTo && cmd < kCmdMoveTo + screens.size()) {
        MoveToScreen(hwnd, screens[cmd - kCmdMoveTo]);
        return;
    }
    switch (cmd) {
        case kCmdExclude: SetException(exeName, !IsExceptionExe(exeName)); return;
        case kCmdLaunch: Launch(app.launch); return;
        case kCmdRunAs:
            RunAsAdmin(s_hwnd, app.runAs);
            HideNow();
            return;
        case kCmdLocation:
            OpenFileLocation(app.location);
            HideNow();
            return;
        case kCmdRestore: WindowCommand(hwnd, SC_RESTORE); return;
        case kCmdMinimize: WindowCommand(hwnd, SC_MINIMIZE); return;
        case kCmdMaximize: WindowCommand(hwnd, SC_MAXIMIZE); return;
    }
    if (!s_open) return;
    if (cmd == kCmdClose) {
        CloseWindows({hwnd});
    } else if (cmd == kCmdCloseAll) {
        CloseWindows(same);
    } else if (stackMenu && cmd >= kCmdTargetWindow && cmd - kCmdTargetWindow < same.size()) {
        HWND target = same[cmd - kCmdTargetWindow];
        for (int i = 0; i < ItemCount(); ++i) {
            if (s_items[i].ContainsWindow(target)) {
                ShowItemMenu(i + 1, at, target);
                break;
            }
        }
    }
}

// 用键盘（菜单键、Shift+F10）打开选中格子的右键菜单，菜单从格子上方弹出
void ShowSelectedMenu() {
    if (s_sel < 0 || s_sel > ItemCount() || !IsTileVisible(s_sel)) return;
    ShowItemMenu(s_sel, MenuAnchor(TileRect(s_sel)));
}

// 点托盘格子：左键先收起迷你任务栏，再去系统托盘里点它。
// 右键直接打开程序的托盘菜单，迷你任务栏留着等菜单关闭。
void ActivateTray(int i, bool right) {
    if (i < 0 || i >= TrayCells() || !TrayOnPage(i)) return;
    if (right && Tray_Busy()) return;
    TrayApp app = s_tray[i];
    Tray_Used(app);
    TrayMenuAnchor anchor;
    if (right) {
        POINT at = MenuAnchor(ModRect(kModTray, TrayCellRect(i)));
        if (ClientToScreen(s_hwnd, &at)) anchor = {at, s_edge, s_monitor};
        HideThumb();
        s_trayMode = true;
        NotePanel(L"打开托盘菜单");
        s_trayModeAt = GetTickCount();
        s_trayIdleAt = 0;
        s_trayRefocused = false;
        s_trayHot = i;
        SetTimer(s_hwnd, kTimerTrayMenu, kTrayWatchMs, nullptr);
        Redraw();
    } else {
        HideNow();
    }
    Tray_Click(app, right, anchor);
}

int TrayPressAt(int x, int y) {
    int index = TrayAt(x, y);
    if (index < 0 || HitTest(x, y) >= 0 || ControlAt(x, y) != kNone ||
        RadioAt(x, y) >= 0 || ExtraAt(x, y) != kExtraNone) return -1;
    return index;
}

bool OutsidePopupPanels(POINT pt) {
    RECT bounds = PanelRectAt(s_L, s_pos);
    if (PtInRect(&bounds, pt)) return false;
    for (int panel : kPanelSlots) {
        if (!PeerOpen(panel)) continue;
        bounds = PeerRect(panel);
        if (PtInRect(&bounds, pt)) return false;
    }
    return true;
}

// 不同栏可能只列出部分窗口。按相同顺序重排共有窗口，其余窗口和未启动的固定应用保留原位。
void SyncWindowOrder(const std::vector<HWND>& order) {
    for (int panel : kPanelSlots) {
        if (!PeerOpen(panel)) continue;
        InPanel peer(panel);
        if (!WindowsShown()) continue;
        std::unordered_map<HWND, size_t> positions;
        for (size_t i = 0; i < s_allItems.size(); ++i)
            if (s_allItems[i].hwnd) positions.emplace(s_allItems[i].hwnd, i);
        std::vector<size_t> slots;
        for (HWND hwnd : order) {
            const auto it = positions.find(hwnd);
            if (it != positions.end()) slots.push_back(it->second);
        }
        if (std::is_sorted(slots.begin(), slots.end())) continue;
        std::vector<Tile> sorted;
        sorted.reserve(slots.size());
        for (size_t slot : slots) sorted.push_back(std::move(s_allItems[slot]));
        std::sort(slots.begin(), slots.end());
        for (size_t i = 0; i < slots.size(); ++i) s_allItems[slots[i]] = std::move(sorted[i]);

        HideThumb();
        if (!s_filter.empty()) {
            ApplyFilter(true);
            continue;
        }
        const HWND selected = s_sel > 0 && s_sel <= ItemCount() ? s_items[s_sel - 1].hwnd : nullptr;
        s_items = GroupTiles(s_allItems);
        if (selected) {
            for (int i = 0; i < ItemCount(); ++i)
                if (s_items[i].ContainsWindow(selected)) {
                    s_sel = i + 1;
                    break;
                }
            if (s_keyNav) EnsureVisible(s_sel);
        }
        s_hover = s_pillIndex = -1;
        Redraw();
    }
}

// 将整组窗口当成一个格子挪动。原始列表和显示列表都要调整，以免清空搜索或关闭窗口后跳回去。
bool ReorderWindowTiles(int from, int to) {
    if (!s_filter.empty() || from < 0 || from >= ItemCount() || to < 0 || to >= ItemCount() || from == to ||
        !s_items[from].hwnd || !s_items[to].hwnd) return false;
    if (from < to) std::rotate(s_items.begin() + from, s_items.begin() + from + 1, s_items.begin() + to + 1);
    else std::rotate(s_items.begin() + to, s_items.begin() + from, s_items.begin() + from + 1);
    std::unordered_map<HWND, size_t> ranks;
    for (size_t i = 0; i < s_items.size(); ++i) {
        const Tile& item = s_items[i];
        if (item.hwnd) ranks[item.hwnd] = i + 1;
        for (HWND window : item.windows) ranks[window] = i + 1;
    }
    auto rank = [&](HWND window) {
        const auto it = ranks.find(window);
        return it == ranks.end() ? size_t{0} : it->second;
    };
    std::stable_sort(s_allItems.begin(), s_allItems.end(), [&](const Tile& a, const Tile& b) {
        return rank(a.hwnd) < rank(b.hwnd);
    });
    std::vector<HWND> windows;
    for (const Tile& item : s_allItems)
        if (item.hwnd) windows.push_back(item.hwnd);
    Windows_SetOrder(windows);
    s_hover = s_sel = to + 1;
    s_pillIndex = s_thumbIdx = -1;
    SyncWindowOrder(windows);
    return true;
}

bool TrackIconPress(POINT pt, POINT client, DWORD now, bool shift = false) {
    auto& press = s_iconPress;
    if (press.index < 0 || (press.IsTile() ? !press.SameTile() : press.index >= TrayCells())) {
        EndIconPress(true);
        return true;
    }
    // 搜索结果和未运行的应用只响应单击，不参与窗口拖动。
    if (press.IsTile() && (!press.window || !s_filter.empty())) return false;
    const auto previous = press.phase;
    const bool wasOutside = press.outside;
    const int wasTarget = press.target;
    if (press.phase == IconPressPhase::Pressed &&
        (std::abs(pt.x - press.origin.x) >= press.distance || std::abs(pt.y - press.origin.y) >= press.distance)) {
        press.phase = press.window || now - press.time >= kTrayDragHoldMs ? IconPressPhase::Dragging : IconPressPhase::Cancelled;
        if (press.phase == IconPressPhase::Dragging) {
            if (press.window) {
                press.hasDragImage = TrayDrag_Begin(s_hwnd, pt, std::clamp(IconPx(), 1, 512), s_items[press.index].icon);
            } else {
                const RectF rect = ModRect(kModTray, TrayGlyphRect(press.index));
                const int px = std::clamp(static_cast<int>(std::lround(std::min(rect.Width, rect.Height))), 1, 512);
                press.hasDragImage = TrayDrag_Begin(s_hwnd, pt, px, TrayIconAt(s_tray[press.index], px));
            }
        }
    } else if (press.hasDragImage) {
        TrayDrag_Move(pt);
    }
    press.outside = press.phase == IconPressPhase::Dragging && OutsidePopupPanels(pt);
    if (press.phase == IconPressPhase::Dragging) {
        if (press.window) {
            if ((shift || (g_settings.extra.snapEdges && press.outside)) &&
                (GetWindowLongPtrW(press.window, GWL_STYLE) & WS_THICKFRAME)) {
                press.zone = SnapPreview(pt, shift, press.destination);
            } else {
                HideSnapPreview();
                press.zone = -1;
            }
            const int hit = HitTest(client.x, client.y);
            s_hover = hit > 0 && s_items[hit - 1].hwnd ? hit : -1;
            press.target = s_hover > 0 ? s_hover - 1 : -1;
        } else {
            s_hoverTray = press.target = TrayPressAt(client.x, client.y);
        }
    }
    return press.phase != previous || press.outside != wasOutside || wasTarget != press.target;
}

void RefreshTrayPanels(const TrayApp* restored = nullptr, bool background = false) {
    s_trayPending = false;
    const auto shown = Tray_Hidden();
    int reveal = -1;
    if (restored) {
        auto item = std::find_if(shown.begin(), shown.end(), [&](const TrayApp& icon) { return Tray_SameIcon(icon, *restored); });
        if (item != shown.end()) reveal = static_cast<int>(item - shown.begin());
    }
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (!s_open || !Mods().tray) continue;
        if (background && shown.size() == s_tray.size() &&
            std::equal(shown.begin(), shown.end(), s_tray.begin(), Tray_SameIcon)) {
            s_tray = shown;
            Redraw();
            continue;
        }
        EndIconPress(true);
        HideThumb();
        s_tray = shown;
        s_trayPage = std::min(s_trayPage, std::max(0, TrayPages() - 1));
        s_flipFrom = s_hoverTray = s_trayHot = -1;
        s_overTray = false;
        FitTiles();
        FitScreen();
        s_glass.SetScale(s_scale);
        if (reveal >= 0 && !TrayOnPage(reveal)) {
            if (s_trayStyle == kTrayRow)
                s_trayFirst = std::min(reveal, TrayCells() - TrayRowVisible());
            else
                s_trayPage = reveal / TrayPageSize();
        }
        s_first = std::clamp(s_first, 0, std::max(0, ItemCount() - s_visible));
        UpdatePlacement();
        s_pillIndex = s_hover = -1;
        s_hoverControl = kNone;
        s_hoverRadio = -1;
        s_hoverExtra = kExtraNone;
        Redraw();
    }
}

void ReleaseIconPress(POINT client, DWORD time, bool shift) {
    POINT screen = client;
    if (GetCapture() != s_hwnd || !ClientToScreen(s_hwnd, &screen)) {
        if (EndIconPress(false).hasDragImage) TrayDrag_End(false);
        Redraw();
        return;
    }
    TrackIconPress(screen, client, time, shift);
    const IconPress press = EndIconPress(false);
    if (press.IsTile()) {
        if (press.hasDragImage) TrayDrag_End(false);
        // 按住期间保持位置不动，松手时先合并最新结果，再核对按下的目标。
        if (s_appsPending) RefreshSearchResults();
        if (!s_open || !press.SameTile()) return;
        if (press.phase == IconPressPhase::Pressed && HitTest(client.x, client.y) == press.index + 1) {
            ActivateIndex(press.index + 1, shift, true);
            return;
        }
        if (press.phase == IconPressPhase::Dragging) {
            if (press.zone >= 0) {
                if (SnapWindow(press.window, press.zone, press.destination)) {
                    s_open = false;
                    ForceForeground(press.window);
                    HideNow();
                } else MessageBeep(MB_ICONWARNING);
                return;
            } else if (press.outside) {
                const HMONITOR target = MonitorFromPoint(screen, MONITOR_DEFAULTTONULL);
                if (target && target != MonitorFromPoint(press.origin, MONITOR_DEFAULTTONULL) &&
                    target != MonitorFromWindow(press.window, MONITOR_DEFAULTTONEAREST)) {
                    MoveToScreen(press.window, target);
                    return;
                }
            } else {
                ReorderWindowTiles(press.index, press.target);
            }
        }
        Redraw();
        return;
    }
    const bool valid = s_open && press.index >= 0 && press.index < TrayCells();
    const bool hidden = valid && press.outside && Tray_HideIcon(s_tray[press.index]);
    if (press.hasDragImage) TrayDrag_End(hidden);
    if (!valid) return;
    if (hidden) {
        RefreshTrayPanels();
    } else if (press.phase == IconPressPhase::Dragging && press.target >= 0 &&
               press.target < TrayCells() && press.target != press.index) {
        const TrayApp moved = s_tray[press.index];
        if (Tray_Reorder(moved, s_tray[press.target])) RefreshTrayPanels(&moved);
        else Redraw();
    } else if (press.phase == IconPressPhase::Pressed && TrayPressAt(client.x, client.y) == press.index) {
        if (s_trayPending) {
            const auto target = s_tray[press.index];
            Popup_TrayChanged();
            if (s_trayPending || !s_open || press.index >= TrayCells() || !Tray_SameIcon(target, s_tray[press.index]))
                return;
        }
        ActivateTray(press.index, false);
    } else {
        Redraw();
    }
}

bool IsShellUi(HWND h) {
    std::wstring cls = GetClassNameStr(h);
    return cls == L"Shell_TrayWnd" || cls == L"Shell_SecondaryTrayWnd" || cls == L"TopLevelWindowForOverflowXamlIsland" ||
           cls == L"NotifyIconOverflowWindow";
}

bool AnyMenuShowing() {
    for (HWND h = FindWindowExW(nullptr, nullptr, L"#32768", nullptr); h; h = FindWindowExW(nullptr, h, L"#32768", nullptr))
        if (IsWindowVisible(h)) return true;
    for (const wchar_t* cls : {L"TopLevelWindowForOverflowXamlIsland", L"NotifyIconOverflowWindow"}) {  // Win11 / Win10
        HWND overflow = FindWindowW(cls, nullptr);
        if (overflow && IsWindowVisible(overflow)) return true;
    }
    return false;
}

// 右键托盘图标以后每隔一会儿看一眼：还在系统托盘里点、程序的菜单或者展开的隐藏图标还开着就接着等。
// 都关了以后：前台是正经窗口（从菜单里打开了窗口，或者点了别处）就收起；
// 前台留在程序藏着的窗口、系统托盘上（菜单取消了）就把前台拿回来，迷你任务栏接着用。
// 拿不回来（系统不让）就接着看：之后点了迷你任务栏照常用，前台换成正经窗口时收起
void WatchTrayMenu() {
    if (!s_open || !s_trayMode) {
        EndTrayMode();
        return;
    }
    DWORD now = GetTickCount();
    HWND fg = GetForegroundWindow();
    bool busy = Tray_Busy() && now - s_trayModeAt < kTrayBusyMaxMs;
    if (busy || Tray_MenuShowing() || AnyMenuShowing() || (fg != s_hwnd && Tray_IsMenuWindow(fg))) {
        s_trayIdleAt = 0;
        return;
    }
    if (!s_trayIdleAt) s_trayIdleAt = now ? now : 1;
    if (now - s_trayIdleAt < kTrayIdleMs) return;  // 点完了，程序的菜单可能还没出来
    if (s_trayHot >= 0) {  // 菜单关了，那一格不再亮着
        s_trayHot = -1;
        Redraw();
    }
    if (fg == s_hwnd) {
        NotePanel(L"托盘菜单关闭，焦点回到栏");
        EndTrayMode();
        return;
    }
    if (fg && IsWindowVisible(fg) && !IsShellUi(fg)) {
        Log(L"托盘：菜单关了，前台换成 %ls，收起迷你任务栏", GetClassNameStr(fg).c_str());
        EndTrayMode();
        Popup_Hide(L"托盘菜单关闭，焦点在外部，收起");
        return;
    }
    if (s_trayRefocused) return;
    s_trayRefocused = true;
    ForceForeground(s_hwnd);
    bool back = GetForegroundWindow() == s_hwnd;
    Log(L"托盘：菜单关了（前台是 %ls），迷你任务栏%ls", fg ? GetClassNameStr(fg).c_str() : L"空的",
        back ? L"拿回前台接着用" : L"没拿回前台，等用户点它或者点别处");
    if (back) {
        NotePanel(L"托盘菜单关闭，恢复栏焦点");
        EndTrayMode();
        SetFocus(s_hwnd);
    }
}

bool IsStartUi(HWND h) {
    if (!h || GetClassNameStr(h) != L"Windows.UI.Core.CoreWindow") return false;
    std::wstring exe = WindowExeName(h);
    return exe == L"startmenuexperiencehost.exe" || exe == L"searchhost.exe" ||
           exe == L"searchapp.exe" || exe == L"searchui.exe";
}

void Open(bool preview, bool startMenu = false, bool hover = false, bool companion = false,
          HMONITOR openedStartOn = nullptr, int placementOverride = -1);

// 弹出动画放完：打开开始菜单。藏着的系统任务栏不放出来，迷你任务栏留着，开始菜单关了再收起
void BeginStart() {
    s_startPending = false;
    if (!s_open) return;
    s_startMode = true;
    s_startSeen = false;
    s_startAt = GetTickCount();
    Fullscreen_QuietStartMenu();
    SendStartMenu();
    SetTimer(s_hwnd, kTimerStart, kStartWatchMs, nullptr);
}

void NoteStartSeen(HWND start) {
    if (s_startSeen) return;
    s_startSeen = true;
    if (!s_startTyped.empty()) {  // 弹出期间就开始打字了：补发给开始菜单的搜索框
        SendText(s_startTyped);
        s_startTyped.clear();
    }
    RECT r = {};
    GetWindowRect(start, &r);
    Log(L"开始菜单出来了（%ld,%ld - %ld,%ld），迷你任务栏面板顶边在 %d", r.left, r.top, r.right, r.bottom,
        s_pos.y + static_cast<int>(s_L.margin));
}

// 开始菜单关了（按 Win、Esc，点了别处，或者从里面打开了程序）：迷你任务栏一起收起。
// 前台退回到迷你任务栏上的话（开始菜单是在它前台时打开的），交还给原来的窗口
void StartClosed(HWND fg) {
    Log(L"开始菜单关了（前台换成 %ls），收起迷你任务栏", fg == s_hwnd ? L"迷你任务栏" : GetClassNameStr(fg).c_str());
    EndStartMode();
    Popup_Hide(L"开始菜单关闭，收起");
    if (fg == s_hwnd && s_prevForeground && IsWindow(s_prevForeground)) ForceForeground(s_prevForeground);
}

HMONITOR StartCompanionMonitor(HWND start) {
    HMONITOR mon = MonitorFromWindow(start, MONITOR_DEFAULTTONULL);
    return mon && Fullscreen_TaskbarHiddenOn(mon) && !Taskbar_IsShownOn(mon) ? mon : nullptr;
}

// 开始菜单开着时每隔一会儿看一眼前台
void WatchStart() {
    HWND fg = GetForegroundWindow();
    bool waited = GetTickCount() - s_startAt > kStartWaitMs;
    if (s_followStart) {
        if (IsStartUi(fg) && IsWindowVisible(fg) && !IsCloaked(fg)) {
            EndStartMode();
            // 系统可能在另一块屏打开开始菜单。它的任务栏露着或根本没有任务栏，就不用补一条。
            if (HMONITOR mon = StartCompanionMonitor(fg)) {
                s_keepPrevForeground = s_prevForeground;
                Open(false, true, false, false, mon);
            }
        } else if (waited) {
            EndStartMode();
        }
        return;
    }
    if (!s_open || !s_startMode) {
        EndStartMode();
        return;
    }
    if (IsStartUi(fg)) {
        NoteStartSeen(fg);
    } else if (s_startSeen) {
        StartClosed(fg);
    } else if (waited) {
        // 开始菜单一直没出来：迷你任务栏还在前台就接着当平常的用，前台已经换成别的窗口就收起
        Log(L"补发 Win 以后开始菜单没出来");
        if (fg == s_hwnd) EndStartMode();
        else StartClosed(fg);
    }
}

void WatchEdge();
void WatchHoverLeave();

// ---- 编辑模式：拖边改大小和长度 ----

// 按最大的大小，迷你任务栏那条屏幕边上一整条：大小一直在变（预览、拖边）时背景截这么大，变大小时不用再截
RECT GrowArea() {
    float grow = static_cast<float>(kMaxPopupScale) / std::max(1, s_preview ? s_previewPercent : LayoutScale());
    // 模块放大时图标那一行（竖排时那一列）也会变高（宽）：最多到最大的模块放到最大
    if (s_editing && FreeLayout()) {  // 自由布局：那块区域最厚到 kMaxFreeThick
        float thick = Vertical() ? s_L.panelW : s_L.panelH;
        grow *= std::max(1.0f, (kMaxFreeThick * FreeUnit() + 2 * s_L.pad + s_L.titleH) / std::max(1.0f, thick));
    } else if (s_editing) {
        grow *= std::max(1.0f, kMaxModuleScale / 100.0f * s_L.tile / std::max(1.0f, s_L.rowH));
    }
    LONG w = static_cast<LONG>(std::ceil(s_width * grow)), h = static_cast<LONG>(std::ceil(s_height * grow));
    const RECT& b = s_bounds;
    if (s_edge == kEdgeLeft) return {b.left, b.top, b.left + w, b.bottom};
    if (s_edge == kEdgeRight) return {b.right - w, b.top, b.right, b.bottom};
    return {b.left, b.bottom - h, b.right, b.bottom};
}

// 改大小（粗细）的边：横排是上边，竖排是里侧的边；改长度的边：横排是左右两边，竖排是上下两边
int ScaleEdges() { return Vertical() ? (s_edge == kEdgeLeft ? kResizeRight : kResizeLeft) : kResizeTop; }
int LengthEdges() { return Vertical() ? (kResizeTop | kResizeBottom) : (kResizeLeft | kResizeRight); }

// 能拖的边：靠屏幕一侧对齐时那一侧不动
int ResizableEdges() {
    int edges = ScaleEdges() | LengthEdges();
    if (!Vertical()) {
        int align = EffectiveAlign();
        if (align == kAlignLeft) edges &= ~kResizeLeft;
        else if (align == kAlignRight) edges &= ~kResizeRight;
    }
    return edges;
}

// 编辑模式里鼠标下是面板的哪几条边（ResizeEdge 组合）：边外的阴影里和边里各算几像素，两条边挨着的角上两条都算
int ResizeEdgeAt(int x, int y) {
    if (!s_editing || s_anim != Anim::None) return 0;
    const Layout& L = s_L;
    float out = Px(8), in = Px(14);
    float left = L.panelX, top = L.panelY, right = L.panelX + L.panelW, bottom = L.panelY + L.panelH;
    if (x < left - out || x > right + out || y < top - out || y > bottom + out) return 0;
    int edges = 0;
    if (x < left + in) edges |= kResizeLeft;
    if (x > right - in) edges |= kResizeRight;
    if (y < top + in) edges |= kResizeTop;
    if (y > bottom - in) edges |= kResizeBottom;
    return edges & ResizableEdges();
}

LPCWSTR ResizeCursor(int edges) {
    bool h = (edges & (kResizeLeft | kResizeRight)) != 0, v = (edges & (kResizeTop | kResizeBottom)) != 0;
    if (h && v) return ((edges & kResizeLeft) != 0) == ((edges & kResizeTop) != 0) ? IDC_SIZENWSE : IDC_SIZENESW;
    return v ? IDC_SIZENS : IDC_SIZEWE;
}

// 改大小：按鼠标离固定的那条屏幕边的距离成比例变（pt 是屏幕坐标）
float ScaleDistance(POINT pt) {
    const RECT& b = s_bounds;
    if (Vertical()) return static_cast<float>(s_edge == kEdgeLeft ? pt.x - b.left : b.right - pt.x);
    return static_cast<float>(b.bottom - pt.y);
}

// 改长度：拖的那条边跟着鼠标走，居中时（竖排一直是上下居中）另一头一起动
float LengthAt(POINT pt) {
    bool centered = (Vertical() || EffectiveAlign() == kAlignCenter || EffectiveAlign() == kAlignCustom) && !s_resizePinned;
    float d = static_cast<float>(Vertical() ? pt.y - s_resizeAt.y : pt.x - s_resizeAt.x);
    if (s_resize & LengthEdges() & (kResizeLeft | kResizeTop)) d = -d;
    return s_resizeLen + (centered ? 2 : 1) * d;
}

// 标题上显示的大小和长度
std::wstring SizeText() {
    if (PanelLength() <= 0) return TrF(L"整体缩放 %d%%，长度自动", LayoutScale());
    return TrF(L"整体缩放 %d%%，长度 %d%%", LayoutScale(), (PanelLength() + 5) / 10);
}

void RescaleEditPanel();

// 换个大小、长度马上重新排、重画（图标还是弹出时读的，缩放着画）。变大时最多大到屏幕放得下。
// fit：在拖长度，记成面板实际的长度（拖得太短时内容放不下，按放得下的算）
void SetPopupSize(int percent, int length, bool fit = false) {
    int& scale = EditingLayout()->scale;
    int was = scale, wasLen = PanelLength();
    percent = std::clamp(percent, kMinPopupScale, kMaxPopupScale);
    length = std::clamp(length, 0, kMaxPopupLength);
    if (percent == was && length == wasLen) return;
    float old = s_scale, locked = s_lockedItemsW;
    PanelLength() = length;
    for (;; --percent) {
        scale = percent;
        s_scale = PopupScale(s_monitor);
        s_lockedItemsW = locked * s_scale / old;
        FitTiles();
        if (percent <= was || (s_width <= s_bounds.right - s_bounds.left && s_height <= s_bounds.bottom - s_bounds.top))
            break;
    }
    if (fit && length > 0) {
        float actual = (Vertical() ? s_L.panelH : s_L.panelW) - s_holderRoom;  // 媒体占的不算
        PanelLength() = std::clamp(static_cast<int>(std::lround(actual / ScreenSide() * kMaxPopupLength)), 1,
                                            kMaxPopupLength);
    }
    if (percent == was && PanelLength() == wasLen) {
        PanelLength() = wasLen;
        s_scale = old;
        s_lockedItemsW = locked;
        FitTiles();
        return;
    }
    s_first = std::clamp(s_first, 0, std::max(0, ItemCount() - s_visible));
    UpdatePlacement();
    s_glass.SetScale(s_scale);
    s_pillIndex = -1;  // 高亮块直接到新位置，不滑过去
    Redraw();
    if (scale != was) {
        for (int panel : kPanelSlots) {
            if (!PeerOpen(panel)) continue;
            InPanel other(panel);
            if (s_editing) RescaleEditPanel();
        }
    }
}

// 编辑模式里改了布局（模块、位置）：重新排、摆好、重画（背景已经按最大的大小截了一整条）
void EditRelayout(bool fitToScreen) {
    FitTiles(s_scaleLayout);  // 模块变大小的动画中，格子放大补位的倍数不变
    if (fitToScreen) {
        FitScreen();
        s_glass.SetScale(s_scale);
    }
    s_first = std::clamp(s_first, 0, std::max(0, ItemCount() - s_visible));
    UpdatePlacement();
    s_glass.Extend(GrowArea());
    s_baseValid = false;
    s_pillIndex = -1;
    Redraw();
}

void RescaleEditPanel() {
    float scale = PopupScale(s_monitor);
    s_lockedItemsW *= scale / s_scale;
    s_scale = scale;
    EditRelayout(true);
}

void LoadPanelAlignment(HMONITOR monitor) {
    auto* draft = EditingLayout();
    auto& screens = draft ? draft->screens : g_settings.screens;
    if (s_cur == 0 && g_settings.popupPerScreen) {
        if (const auto* place = FindScreenPlace(screens, MonitorKey(monitor))) {
            if (!Vertical() || place->edge == s_edge) {
                s_align = place->align;
                s_offset = place->offset;
                return;
            }
        }
    }
    if (draft || Vertical()) {
        const auto& bar = draft ? draft->bars[ModuleSideOf(s_edge)] : g_settings.sideBar[s_edge - kEdgeLeft];
        s_align = bar.align;
        s_offset = bar.offset;
    } else {
        s_align = g_settings.popupAlign;
        s_offset = g_settings.popupOffset;
    }
}

// 编辑模式里开着却暂时没有内容的媒体（没在放）也显示出来，好拖着排顺序；预览时也显示，看得出开着
void SyncMediaShown() { s_showMedia = Mods().media && !s_compact && (s_editing || s_preview || s_media.present); }

void ConfigureLayoutMedia() {
    bool enabled = AnyModuleSet(&ModuleSet::media);
    if (auto* draft = EditingLayout()) {
        enabled = enabled || std::any_of(draft->modules, draft->modules + kSideCount,
                                         [](const ModuleSet& mods) { return mods.media; });
    }
    Media_Configure(enabled, s_panelHwnd[0]);
}

void ResetEditHover() {
    s_editHover = kPartNone;
    s_hoverModule = s_wheelScaled = s_hoverGap = -1;
    s_wheelPanel = s_wheelGap = false;
    s_editNote.clear();
    s_edgeClickAt = 0;
}

void StartEditing() {
    if (!s_open || s_preview || s_compact || s_editSession) return;
    s_editSession.emplace();
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (!s_open || s_preview || s_compact) continue;
        EndIconPress(true);
        EndSliderDrag(true);  // 拖着音量、亮度时按了 F2
        EndHoverOpen();
        s_editing = true;
        s_wheelRest = s_editWheelRest = 0;
        ResetEditHover();
        s_mediaOpen = false;
        s_mediaFrom = 0;
        StopMediaLeave();
        HideThumb();
        s_hover = -1;
        s_hoverControl = kNone;
        s_hoverRadio = -1;
        s_hoverExtra = kExtraNone;
        s_hoverTray = -1;
        s_overTray = false;
        SyncMediaShown();
        EditRelayout();
    }
    Log(L"迷你任务栏进入编辑模式");
}

bool SameModules(const ModuleSet& a, const ModuleSet& b);
void ReloadLayoutModules(bool windowsWereShown);
void ClearDropPreview();

bool SameEditLayout(const EditLayout& a, const EditLayout& b) {
    if (a.scale != b.scale || a.iconGap != b.iconGap || a.trayStyle != b.trayStyle || a.screens != b.screens)
        return false;
    for (int side = 0; side < kSideCount; ++side) {
        const auto &pa = a.bars[side], &pb = b.bars[side];
        if (pa.align != pb.align || pa.offset != pb.offset || pa.length != pb.length || a.saved[side] != b.saved[side])
            return false;
        const auto &ma = a.modules[side], &mb = b.modules[side];
        if (!SameModules(ma, mb) || ma.free != mb.free || ma.freeW != mb.freeW || ma.freeH != mb.freeH ||
            ma.freeScale != mb.freeScale ||
            !std::equal(ma.box, ma.box + kFreeItems, mb.box, [](const FreeBox& x, const FreeBox& y) {
                return x.x == y.x && x.y == y.y && x.w == y.w && x.h == y.h;
            })) return false;
    }
    return true;
}

// 模块显隐可能影响托盘、媒体、窗口列表等实时内容。恢复草稿时一起更新。
void RefreshEditPanels(const EditLayout& previous, bool ending) {
    ConfigureLayoutMedia();
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (!s_editing) continue;
        const ModuleSet& old = previous.modules[ModuleSideOf(s_edge)];
        bool windowsWereShown = !(s_multiBar && old.free) || old.windows;
        if (ending) s_editing = false;
        auto* draft = EditingLayout();
        s_look.iconGap = draft ? draft->iconGap : g_settings.iconGap;
        s_look.trayStyle = draft ? draft->trayStyle : g_settings.trayStyle;
        LoadPanelAlignment(s_monitor);
        s_scaleStart = s_gapStart = s_boxStart = s_modStart = -1e9;
        s_scaleLayout = false;
        s_wheelRest = s_editWheelRest = 0;
        ResetEditHover();
        if (!SameModules(Mods(), old) || windowsWereShown != WindowsShown() || previous.trayStyle != s_look.trayStyle)
            ReloadLayoutModules(windowsWereShown);
        else
            SyncMediaShown();
        if (previous.scale != LayoutScale()) RescaleEditPanel();
        else EditRelayout();
    }
}

bool BeginEditAction() {
    if (!EditingLayout()) return false;
    auto& edit = *s_editSession;
    if (edit.beforeAction) return false;
    edit.beforeAction = edit.draft;
    edit.actionPanel = s_cur;
    return true;
}

void EndEditAction(bool keep) {
    if (!s_editSession || s_editSession->actionPanel != s_cur) return;
    auto& edit = *s_editSession;
    EditLayout before = std::move(*edit.beforeAction);
    edit.beforeAction.reset();
    edit.actionPanel = -1;
    if (SameEditLayout(edit.draft, before)) return;
    if (keep) {
        edit.undo.push_back(std::move(before));
    } else {
        EditLayout previous = std::exchange(edit.draft, std::move(before));
        RefreshEditPanels(previous, false);
    }
}

void CancelEditDrag() {
    if (!s_editSession || s_editSession->actionPanel < 0) return;
    InPanel in(s_editSession->actionPanel);
    s_ignoreLeftUp = s_ignoreLeftUp || EditDragging();
    s_resize = 0;
    s_resizeFixed = LONG_MIN;
    s_movePanel = s_moveOut = false;
    s_moveModule = kPartNone;
    s_scaleModule = s_gapDrag = s_movePeer = -1;
    s_guideX = s_guideY = -1;
    ResetEditHover();
    ClearDropPreview();
    if (GetCapture() == s_hwnd) ReleaseCapture();
    EndEditAction(false);
    LoadPanelAlignment(s_monitor);  // 挪面板在松开左键前只改了窗口位置
    EditRelayout();
}

void UndoEdit() {
    if (!s_editSession) return;
    auto& edit = *s_editSession;
    if (edit.beforeAction || edit.undo.empty()) return;
    EditLayout previous = std::exchange(edit.draft, std::move(edit.undo.back()));
    edit.undo.pop_back();
    RefreshEditPanels(previous, false);
    s_editNote = Tr(L"已撤销上一步");
    Redraw();
}

void FinishEditing(bool apply) {
    if (!s_editSession) return;
    CancelEditDrag();
    bool changed = apply && !s_editSession->undo.empty();
    if (changed) s_editSession->draft.Commit();
    EditLayout previous = std::move(s_editSession->draft);
    s_editSession.reset();
    RefreshEditPanels(previous, true);
    if (changed) {
        SaveSettings();
        SettingsDialog_SettingsChanged();
    }
}

// 模块、调节条、Wi-Fi 蓝牙按钮这次有没有显示
bool EditPartShown(int part) {
    if (part >= 0 && part < kModuleCount) return ModuleShown(part);
    if (part == kPartLevels) return RowSliderCount() > 0;
    if (part == kPartRadios) return s_radioCount > 0;
    return false;
}

// 模块、调节条、Wi-Fi 蓝牙按钮占的地方
RectF EditPartRect(int part) {
    const Layout& L = s_L;
    bool v = Vertical();
    if (FreeLayout()) return FreeRect(part);  // 自由布局：就是它的框
    if (part == kPartLevels) {
        if (v) return RectF(L.colX, L.sliderY, L.tile, L.sliderH);
        const Slider& first = s_sliders[RowSlider(0) ? 0 : 1];
        const Slider& last = s_sliders[RowSlider(1) ? 1 : 0];
        return RectF(first.icon.X - Px(2), L.sliderY, last.a1 + Px(12) - first.icon.X, L.sliderH);
    }
    if (part == kPartRadios) {
        if (!s_radioCount) return {};
        RectF r = s_radioRects[0];
        for (int k = 1; k < s_radioCount && k < kRadioCount; ++k) RectF::Union(r, r, s_radioRects[k]);
        r.Inflate(Px(3), Px(3));
        return r;
    }
    // 模块：沿排列方向是它那一段（窗口格子是格子实际占的那段），横过来按它画出来的大小（竖排时比画出来的宽一点，
    // 最宽到面板）
    float pos = L.modPos[part], len = L.modLen[part];
    if (part == kModWindows) {
        pos = Vertical() ? L.tilesY : L.tilesX;
        len = std::min(L.tilesLen, L.itemsW);
    }
    float across = part == kModWindows ? L.wTile : L.tile * L.modK[part];
    if (part == kModMedia && L.mediaTall) across = L.mediaW * L.modK[part];
    if (v) {
        float w = std::min(across + Px(10), L.panelW - Px(6));
        return RectF(L.rowC - w / 2, pos, w, len);
    }
    return RectF(pos, L.modC[part] - across / 2, len, across);
}

// 按顺序排时各样东西画在哪（换成自由布局时照这个定框，看起来不变）
RectF SeqRect(int item) {
    const Layout& L = s_L;
    bool v = Vertical();
    switch (item) {
        case kModStart: return TileRect(0);
        case kModWindows: {
            float along = v ? L.itemsY : L.itemsX, c = L.modC[kModWindows], t = L.wTile;
            return v ? RectF(c - t / 2, along, t, L.itemsW) : RectF(along, c - t / 2, L.itemsW, t);
        }
        case kPartLevels: {
            if (v) return RectF(L.colX, L.sliderY, L.tile, L.sliderH);
            const Slider& first = s_sliders[RowSlider(0) ? 0 : 1];
            const Slider& last = s_sliders[RowSlider(1) ? 1 : 0];
            return RectF(first.icon.X, L.sliderY, last.a1 + Px(10) - first.icon.X, L.sliderH);
        }
        case kPartRadios: {
            if (!s_radioCount) return {};
            RectF r = s_radioRects[0];
            for (int k = 1; k < s_radioCount && k < kRadioCount; ++k) RectF::Union(r, r, s_radioRects[k]);
            return r;
        }
        default: return ModRect(item, FreeBaseRect(L, item));
    }
}

// 编辑模式里开始拖模块：按现在排好的样子换成自由布局（各样东西的框就是它现在画的地方）
void ConvertToFree() {
    const Layout& L = s_L;
    ModuleSet& mods = Mods();
    bool v = Vertical();
    float u = FreeUnit(), ox = L.panelX + L.pad, oy = L.panelY + L.pad + L.titleH;
    FreeBox boxes[kFreeItems];
    for (int i = 0; i < kFreeItems; ++i) {
        if (!EditPartShown(i)) continue;
        RectF r = SeqRect(i);
        boxes[i] = {(r.X - ox) / u, (r.Y - oy) / u, r.Width / u, r.Height / u};
    }
    float W = (L.panelW - 2 * L.pad) / u, H = (L.panelH - 2 * L.pad - L.titleH) / u;
    // 自由布局里格子之间的间隔跟着格子大小（不算放大补位），可能宽一点：窗口那段加长到还放得下现在这么多个，后面的往后挪
    FreeBox& w = boxes[kModWindows];
    if (s_visible > 1) {
        float t = v ? w.w * u : w.h * u, gap = L.gap * t / Px(48.0f * s_look.iconSize / 100);
        float need = (s_visible * (t + gap) - gap) / u, len = v ? w.h : w.w;
        if (need > len + 0.01f) {
            float d = need - len, end = (v ? w.y : w.x) + len;
            for (int i = 0; i < kFreeItems; ++i)
                if (i != kModWindows && boxes[i].w > 0 && (v ? boxes[i].y : boxes[i].x) >= end - 0.5f) (v ? boxes[i].y : boxes[i].x) += d;
            (v ? w.h : w.w) += d;
            (v ? H : W) += d;
        }
    }
    mods.free = true;
    mods.freeScale = s_look.iconSize;  // 框的单位是按现在的图标大小算的（u 是换之前的 FreeUnit）
    mods.freeW = std::max(16.0f, W);
    mods.freeH = std::max(16.0f, H);
    std::copy(boxes, boxes + kFreeItems, mods.box);
    s_boxStart = s_modStart = s_scaleStart = s_gapStart = -1e9;
    Log(L"编辑模式里换成了自由布局");
}

// 改大小的圆点在模块的哪个角：横排是右上角，竖排是靠面板里侧的下角（往外、往下拖变大）。
// anchor：对面那个角（拖的时候按鼠标在这条对角线上走了多远算大小）
PointF HandlePoint(int m, PointF* anchor = nullptr) {
    RectF r = EditPartRect(m);
    PointF shift = ModuleShift(m);
    r.Offset(shift.X, shift.Y);
    PointF h(r.GetRight(), r.Y), a(r.X, r.GetBottom());
    if (Vertical()) {
        bool left = s_edge == kEdgeLeft;  // 贴着左边：里侧是右边
        h = PointF(left ? r.GetRight() : r.X, r.GetBottom());
        a = PointF(left ? r.X : r.GetRight(), r.Y);
    }
    if (anchor) *anchor = a;
    return h;
}

// 鼠标下的改大小圆点是哪个模块的，没有为 -1（拖着别的东西时不算）
int HandleAt(int x, int y) {
    if (!s_editing || s_anim != Anim::None || EditDragging()) return -1;
    float best = Px(9) * Px(9);
    int found = -1;
    for (int m = 0; m < (FreeLayout() ? kFreeItems : kModuleCount); ++m) {
        if (!EditPartShown(m)) continue;
        PointF h = HandlePoint(m);
        float dx = h.X - x, dy = h.Y - y, d = dx * dx + dy * dy;
        if (d <= best) {
            best = d;
            found = m;
        }
    }
    return found;
}

// 两个窗口格子之间的缝在哪（沿排列方向的中线，算上还没滑完的那段）。after：缝前面那个格子的序号（1 起）
float GapCenter(int after) {
    const Layout& L = s_L;
    PointF shift = ModuleShift(kModWindows);
    return Along(TileRect(after)) + L.wTile + L.wGap / 2 + (Vertical() ? shift.Y : shift.X);
}

// 编辑模式里鼠标下的两个窗口格子之间的缝（拖它改图标间距），返回缝前面那个格子的序号，没有为 -1
int GapAt(int x, int y) {
    if (!s_editing || s_anim != Anim::None || EditDragging() || s_visible < 2) return -1;
    const Layout& L = s_L;
    bool v = Vertical();
    PointF shift = ModuleShift(kModWindows);
    float along = static_cast<float>(v ? y : x), across = static_cast<float>(v ? x : y) - (v ? shift.X : shift.Y);
    if (std::abs(across - L.modC[kModWindows]) > L.wTile / 2) return -1;
    float half = std::min(std::max(L.wGap / 2, Px(4)), L.wTile / 4);
    for (int idx = s_first + 1; idx < s_first + s_visible && idx < ItemCount(); ++idx)
        if (std::abs(along - GapCenter(idx)) <= half) return idx;
    return -1;
}

// 编辑模式里鼠标下是什么：改大小的圆点、边、格子之间的缝、能拖的模块、调节条、Wi-Fi 蓝牙，面板上别的地方
int EditPartAt(int x, int y) {
    if (int m = HandleAt(x, y); m >= 0) return kPartHandle + m;
    if (int edges = ResizeEdgeAt(x, y)) return edges & ScaleEdges() ? kPartScaleEdge : kPartLengthEdge;
    if (GapAt(x, y) >= 0) return kPartGap;
    PointF pt(static_cast<REAL>(x), static_cast<REAL>(y));
    for (int part = 0; part < kPartScaleEdge; ++part)
        if (EditPartShown(part) && EditPartRect(part).Contains(pt)) return part;
    const Layout& L = s_L;
    if (RectF(L.panelX, L.panelY, L.panelW, L.panelH).Contains(pt)) return kPartPanel;
    return kPartNone;
}

// 鼠标下的模块（显示改大小的圆点、滚轮改大小）：part 是 EditPartAt 的结果。在面板的边上也算下面的模块；
// 格子之间的缝算窗口
int EditModuleAt(int x, int y, int part) {
    if (IsHandlePart(part)) return part - kPartHandle;
    if (part == kPartGap) return kModWindows;
    if (FreeLayout() && (part == kPartLevels || part == kPartRadios)) return part;  // 自由布局里它们也能改大小
    if (part == kPartNone || part == kPartLevels || part == kPartRadios) return -1;
    PointF pt(static_cast<REAL>(x), static_cast<REAL>(y));
    for (int m = 0; m < kModuleCount; ++m)
        if (ModuleShown(m) && EditPartRect(m).Contains(pt)) return m;
    return -1;
}

const wchar_t* PartName(int part) {
    switch (part) {
        case kModTray: return Tr(L"托盘图标");
        case kModMedia: return Tr(L"媒体");
        case kModIme: return Tr(L"输入法");
        case kModBattery: return Tr(L"电量");
        case kModClock: return Tr(L"时钟");
        case kModVolume: return Tr(L"音量");
        case kModBright: return Tr(L"亮度");
        case kPartLevels: {  // 这一行放着哪几根
            bool volume = RowSlider(0), bright = RowSlider(1);
            return Tr(volume && bright ? L"音量和亮度" : volume ? L"音量" : L"亮度");
        }
        case kPartRadios: return Tr(L"Wi-Fi 和蓝牙");
        case kModStart: return Tr(L"开始");
        default: return Tr(L"窗口");
    }
}

// 面板现在停在哪：居中、靠左、靠右，或者自定义的位置
std::wstring PlaceText() {
    if (Vertical()) return Tr(s_align == kAlignCustom ? L"自定义位置" : L"居中");
    switch (EffectiveAlign()) {
        case kAlignLeft: return Tr(L"靠左");
        case kAlignRight: return Tr(L"靠右");
        case kAlignCustom: return Tr(L"自定义位置");
        default: return Tr(L"居中");
    }
}

// 自由布局里一样东西的框多大（单位见 FreeUnit）
std::wstring BoxSizeText(int item) {
    const FreeBox& b = Mods().box[item];
    return TrF(L"%ls %d × %d", PartName(item), static_cast<int>(std::lround(b.w)), static_cast<int>(std::lround(b.h)));
}

// 阴影和面板外的提示不算接收区域。
int PeerAt(POINT screen) {
    for (int panel : kPanelSlots) {
        if (!PeerOpen(panel)) continue;
        const PanelVars& peer = s_panels[panel];
        if (!peer.v_s_editing || peer.v_s_anim != Anim::None) continue;
        RECT r = PeerRect(panel);
        if (PtInRect(&r, screen)) return panel;
    }
    return -1;
}

bool ModuleSet::*const kPartEnabled[kFreeItems] = {
    &ModuleSet::start, &ModuleSet::windows, &ModuleSet::tray, &ModuleSet::media, &ModuleSet::ime,
    &ModuleSet::battery, &ModuleSet::clock, &ModuleSet::volume, &ModuleSet::brightness, nullptr, &ModuleSet::radios};

struct DragParts {
    int parts[2] = {kPartNone, kPartNone};
};

DragParts PartsBeingMoved(int part) {
    if (part != kPartLevels) return {{part, kPartNone}};
    return {{RowSlider(0) ? kModVolume : kPartNone, RowSlider(1) ? kModBright : kPartNone}};
}

struct DropSlot {
    int item = kPartNone;
    int before = kPartNone;  // 顺序布局中插到哪个模块之前
    FreeBox box;
    RectF marker;
};

struct DropPlan {
    DropState state = DropState::None;
    DropSlot slots[2];
};

int DropItemFor(int part) {
    if (part == kModVolume || part == kModBright) {
        bool capsule = part == kModVolume ? Mods().volumeCapsule : Mods().brightCapsule;
        if (Vertical() || !capsule) return kPartLevels;
    }
    return part;
}

// 顺序布局允许插到两块之间，调节条和网络按钮仍排在各自所在的区域。
RectF SequenceDropMarker(int item, POINT screen, int& before) {
    const Layout& L = s_L;
    bool v = Vertical();
    float pointer = static_cast<float>(v ? screen.y - s_pos.y : screen.x - s_pos.x);
    float end = v ? L.panelY + L.pad : L.panelX + L.pad;
    if (item < kModuleCount) {
        float start = end;
        for (int m : Mods().order) {
            if (!ModuleShown(m)) continue;
            start = L.modPos[m];
            if (pointer < start + L.modLen[m] / 2) {
                before = m;
                return v ? RectF(L.colX, (end + start) / 2 - Px(1), L.tile, Px(2))
                         : RectF((end + start) / 2 - Px(1), L.tileY, Px(2), L.tile);
            }
            end = start + L.modLen[m];
        }
        return v ? RectF(L.colX, end + Px(2), L.tile, Px(2)) : RectF(end + Px(2), L.tileY, Px(2), L.tile);
    }
    if (v) {
        end = item == kPartLevels && s_radioCount > 0 ? s_radioRects[0].Y - Px(3) : L.panelY + L.panelH - L.pad;
        return RectF(L.colX, end, L.tile, Px(2));
    }
    float inset = L.pad + Px(4);
    return RectF(L.panelX + inset, L.panelY + L.panelH - inset, L.panelW - 2 * inset, Px(2));
}

SizeF FreeDropSize(int item, int sliderCount) {
    const FreeBox& saved = Mods().box[item];
    if (saved.w > 0 && saved.h > 0) return SizeF(saved.w, saved.h);
    float u = FreeUnit();
    if (item == kPartLevels && !Vertical())
        return SizeF(Px(sliderCount > 1 ? 360.0f : 280.0f) / u, Px(34) / u);
    switch (item) {
        case kModMedia: return SizeF(s_L.tile / u, s_L.tile / u);
        case kModIme: return SizeF(Px(30) / u, Px(30) / u);
        case kModBattery: return Vertical() ? SizeF(s_L.tile / u, Px(36) / u) : SizeF(Px(42) / u, Px(36) / u);
        case kModClock: {
            float w, h;
            ClockSize(w, h);
            return Vertical() ? SizeF(s_L.tile / u, h / u) : SizeF(w / u, s_L.tile / u);
        }
        default: return NaturalSize(s_L, item);
    }
}

// 同一个落点用于拖动预览和实际放置。先验证整组，任何一项放不下都保留原布局。
DropPlan PlanDrop(const DragParts& moving, POINT screen) {
    DropPlan plan;
    if (moving.parts[0] == kPartNone && moving.parts[1] == kPartNone) return plan;
    plan.state = DropState::Ready;
    ModuleSet layout = Mods();
    int items[2] = {kPartNone, kPartNone}, rowCount = 0;
    for (int i = 0; i < 2; ++i) {
        int part = moving.parts[i];
        if (part == kPartNone) continue;
        bool already = part == kModStart ? StartShown() : part == kModWindows ? WindowsShown() : layout.*kPartEnabled[part];
        if (already) {
            plan.state = DropState::Duplicate;
            return plan;
        }
        items[i] = DropItemFor(part);
        if (items[i] == kPartLevels) ++rowCount;
    }
    bool present[kFreeItems];
    std::copy_n(s_freePresent, kFreeItems, present);
    for (int i = 0; i < 2; ++i) {
        int item = items[i];
        if (item == kPartNone || (i == 1 && items[0] == item)) continue;
        DropSlot& slot = plan.slots[i];
        slot.item = item;
        if (!FreeLayout()) {
            slot.marker = SequenceDropMarker(item, screen, slot.before);
        } else if (item == kPartLevels && present[item]) {
            // 新调节条与目标栏已有的另一根共用一个框。
            slot.marker = FreeToActual(layout.box[item]);
        } else {
            float u = FreeUnit();
            SizeF size = FreeDropSize(item, rowCount);
            float fit = std::min(1.0f, Vertical() ? layout.freeW / size.Width : layout.freeH / size.Height);
            size.Width *= fit;
            size.Height *= fit;
            FreeBox want{(screen.x - s_pos.x - s_L.freeX) / u - size.Width / 2,
                         (screen.y - s_pos.y - s_L.freeY) / u - size.Height / 2, size.Width, size.Height};
            want.x = std::clamp(want.x, 0.0f, std::max(0.0f, layout.freeW - want.w));
            want.y = std::clamp(want.y, 0.0f, std::max(0.0f, layout.freeH - want.h));
            slot.box = InCanvas(layout, want) && !Collides(layout, present, want, item) ? want
                       : FindSpot(layout, present, want, item);
            if (slot.box.w <= 0 || slot.box.h <= 0) {
                plan.state = DropState::NoRoom;
                return plan;
            }
            slot.marker = FreeToActual(slot.box);
            layout.box[item] = slot.box;
            present[item] = true;
        }
    }
    return plan;
}

void ShowDropPreview(int peer, const DropPlan& plan) {
    for (int panel : kPanelSlots) {
        if (!PeerOpen(panel)) continue;
        InPanel other(panel);
        DropState state = panel == peer ? plan.state : DropState::None;
        bool changed = state != s_dropTarget;
        s_dropTarget = state;
        for (int i = 0; i < 2; ++i) {
            RectF mark = state == DropState::Ready ? plan.slots[i].marker : RectF();
            changed = changed || !mark.Equals(s_dropMarks[i]);
            s_dropMarks[i] = mark;
        }
        if (changed) Redraw();
    }
}

void ClearDropPreview() { ShowDropPreview(-1, {}); }

// 编辑模式里标题上的说明：正在拖的、鼠标下的东西怎么拖
std::wstring EditText() {
    bool free = FreeLayout();
    const ModuleSet& mods = Mods();
    if (s_resize && free)
        return TrF(L"区域 %d × %d", static_cast<int>(std::lround(mods.freeW)), static_cast<int>(std::lround(mods.freeH)));
    if (s_resize) return SizeText();
    if (s_scaleModule >= 0)
        return free ? BoxSizeText(s_scaleModule) : TrF(L"%ls %d%%", PartName(s_scaleModule), VisualPercent(s_scaleModule));
    if (s_gapDrag >= 0 || (s_wheelGap && s_editHover == kPartGap)) return TrF(L"全局图标间距 %d 像素", s_look.iconGap);
    if (s_movePanel) return PlaceText();
    if (s_moveModule != kPartNone) {
        if (s_movePeer >= 0) {
            const PanelVars& target = s_panels[s_movePeer];
            if (target.v_s_dropTarget == DropState::Ready) return TrF(L"松开移到%ls", EdgeLabel(target.v_s_edge));
            if (target.v_s_dropTarget == DropState::Duplicate) return Tr(L"目标栏已有同类模块");
            if (target.v_s_dropTarget == DropState::NoRoom) return Tr(L"目标栏没有空位");
        }
        if (s_moveOut) return Tr(L"松开回到原位");
        return Tr(free && s_moveNoRoom ? L"没有空位，先拖边把区域放大" : L"放到想要的位置");
    }
    if (s_dropTarget == DropState::Ready) return Tr(L"松开接收模块");
    if (s_dropTarget == DropState::Duplicate) return Tr(L"此栏已有同类模块");
    if (s_dropTarget == DropState::NoRoom) return Tr(L"此栏没有空位");
    if (s_wheelScaled >= 0 && s_wheelScaled == s_hoverModule)  // 刚用滚轮改了大小
        return free ? BoxSizeText(s_wheelScaled) : TrF(L"%ls %d%%", PartName(s_wheelScaled), VisualPercent(s_wheelScaled));
    if (s_wheelPanel && s_editHover == kPartPanel) return TrF(L"整体缩放 %d%%", LayoutScale());
    if (!s_editNote.empty()) return s_editNote;
    if (IsHandlePart(s_editHover)) return Tr(free ? L"拖动改长宽，双击恢复，Ctrl+滚轮也能调" : L"拖动改大小，双击恢复，Ctrl+滚轮也能调");
    switch (s_editHover) {
        case kPartGap: return Tr(L"拖动改间距，双击恢复，Ctrl+滚轮也能调");
        case kPartScaleEdge: return Tr(free ? L"拖动改区域大小，双击去掉空白" : L"拖动整体缩放，双击恢复");
        case kPartLengthEdge: return Tr(free ? L"拖动改区域大小，双击去掉空白" : L"拖动改长度，双击恢复");
        case kPartPanel: return Tr(L"拖动挪位置，Ctrl+滚轮整体缩放");
        case kPartNone: return Tr(L"Enter 保存，Esc 取消，右键更多");
        default: return Tr(L"拖到想放的地方");
    }
}

// 在编辑模式里按下鼠标（双击也在这里认）。边上改尺寸，模块上换位置，空白处挪面板。
bool EditClickTwice(POINT screen) {
    DWORD now = GetTickCount();
    bool twice = s_edgeClickAt && now - s_edgeClickAt <= GetDoubleClickTime() &&
                 std::abs(screen.x - s_edgeClickPt.x) <= GetSystemMetrics(SM_CXDOUBLECLK) / 2 &&
                 std::abs(screen.y - s_edgeClickPt.y) <= GetSystemMetrics(SM_CYDOUBLECLK) / 2;
    s_edgeClickAt = twice ? 0 : now;
    s_edgeClickPt = screen;
    return twice;
}

// ---- 编辑模式：拖模块换位置 ----

// 拖着的模块在自由布局里现在在哪（跟着鼠标，没对齐、没挪进区域）
FreeBox DraggedBox() {
    FreeBox b = s_moveBox0;
    float u = FreeUnit();
    b.x += (s_moveCur.x - s_moveAt.x) / u;
    b.y += (s_moveCur.y - s_moveAt.y) / u;
    return b;
}

void BeginModuleDrag(int part, POINT screen) {
    s_moveModule = part;
    s_moveOut = false;
    s_movePeer = -1;
    s_moveAt = s_moveCur = s_movePress = screen;
    s_moveStartPos = part < kModuleCount ? s_L.modPos[part] : 0;
    s_moveLand = {};
    s_guideX = s_guideY = -1;
    if (FreeLayout()) {
        if (BoxesChanging()) {  // 还在变的框直接到位
            s_boxStart = -1e9;
            EditRelayout();
            s_moveStartPos = part < kModuleCount ? s_L.modPos[part] : 0;
        }
        s_moveBox0 = s_moveLand = Mods().box[part];
    } else {
        ModuleSnap snap = SnapModules();  // 别的模块还在滑的话接着滑
        if (part < kModuleCount) {  // 拖着的从它现在画的地方开始跟着鼠标
            PointF from = snap.at[part];
            float pos = s_moveStartPos + static_cast<float>(Vertical() ? s_pos.y : s_pos.x);
            s_moveAt.x -= static_cast<LONG>(std::lround(Vertical() ? from.X : from.X - pos));
            s_moveAt.y -= static_cast<LONG>(std::lround(Vertical() ? from.Y - pos : from.Y));
        }
        SlideModules(snap);
    }
    SetCapture(s_hwnd);
    SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
    Redraw();
}

// 把模块挪到第 k 个（这次显示着的里头，不算它自己）后面。没显示的模块在顺序里的位置不动
void MoveModule(int part, int k) {
    int* order = Mods().order;
    std::vector<int> rest;
    for (int i = 0; i < kModuleCount; ++i)
        if (order[i] != part) rest.push_back(order[i]);
    size_t at = 0;
    if (k == 0) {
        while (at < rest.size() && !ModuleShown(rest[at])) ++at;
    } else {
        for (int seen = 0; at < rest.size();)
            if (ModuleShown(rest[at++]) && ++seen == k) break;
    }
    rest.insert(rest.begin() + static_cast<std::ptrdiff_t>(at), part);
    std::copy(rest.begin(), rest.end(), order);
}

// 拖着的框靠近别的框、区域的边或中线时对齐过去，记下对齐的那条线（画出来）
void SnapToGuides(FreeBox& c) {
    const ModuleSet& mods = Mods();
    float reach = Px(6) / FreeUnit();
    auto snap = [&](float& pos, float size, bool horizontal, float& guide) {
        float best = reach, move = 0;
        guide = -1;
        auto test = [&](float line) {
            for (float at : {pos, pos + size / 2, pos + size})
                if (std::fabs(line - at) < best) {
                    best = std::fabs(line - at);
                    move = line - at;
                    guide = line;
                }
        };
        float full = horizontal ? mods.freeW : mods.freeH;
        for (float line : {0.0f, full / 2, full}) test(line);
        for (int i = 0; i < kFreeItems; ++i) {
            const FreeBox& o = mods.box[i];
            if (i == s_moveModule || !s_freePresent[i] || o.w <= 0) continue;
            float a = horizontal ? o.x : o.y, len = horizontal ? o.w : o.h;
            for (float line : {a, a + len / 2, a + len}) test(line);
        }
        pos += move;
    };
    snap(c.x, c.w, true, s_guideX);
    snap(c.y, c.h, false, s_guideY);
}

// 自由布局里拖着模块：它跟着鼠标走，松开会落在哪（虚线框）——想放的地方（挨近了对齐别的）放得下就是那里，
// 叠到别的上面就挑最近的空位
void DragFreeModule() {
    const ModuleSet& mods = Mods();
    FreeBox c = DraggedBox();
    c.x = std::clamp(c.x, 0.0f, std::max(0.0f, mods.freeW - c.w));
    c.y = std::clamp(c.y, 0.0f, std::max(0.0f, mods.freeH - c.h));
    SnapToGuides(c);
    s_moveNoRoom = false;
    if (s_moveOut) {
        s_moveLand = {};
        s_guideX = s_guideY = -1;
    } else if (Collides(c, s_moveModule)) {
        s_moveLand = FindSpot(c, s_moveModule);
        s_guideX = s_guideY = -1;
        const FreeBox& l = s_moveLand;
        s_moveNoRoom = l.w <= 0 || (l.x == s_moveBox0.x && l.y == s_moveBox0.y);
    } else {
        s_moveLand = c;
    }
    Redraw();
}

void DragModule(POINT screen) {
    const Layout& L = s_L;
    s_moveCur = screen;
    PointF pt(static_cast<REAL>(screen.x - s_pos.x), static_cast<REAL>(screen.y - s_pos.y));
    s_moveOut = !RectF(L.panelX, L.panelY, L.panelW, L.panelH).Contains(pt);
    s_movePeer = s_moveOut && (!LaidActual(s_moveModule) || s_multiBar) ? PeerAt(screen) : -1;
    DropPlan plan;
    if (s_movePeer >= 0) {
        DragParts moving = PartsBeingMoved(s_moveModule);
        InPanel target(s_movePeer);
        plan = PlanDrop(moving, screen);
    }
    ShowDropPreview(s_movePeer, plan);
    // 按顺序排时在面板里挪出几像素：换成自由布局，之后拖到哪就放在哪。
    if (!FreeLayout() && !s_moveOut &&
        std::abs(screen.x - s_movePress.x) + std::abs(screen.y - s_movePress.y) >= static_cast<LONG>(Px(4))) {
        ConvertToFree();
        EditRelayout();
        s_moveStartPos = s_moveModule < kModuleCount ? s_L.modPos[s_moveModule] : 0;
        s_moveBox0 = Mods().box[s_moveModule];
    }
    if (FreeLayout()) {
        DragFreeModule();
        return;
    }
    Redraw();  // 拖着的模块跟着鼠标
    if (s_moveOut || s_moveModule >= kModuleCount) return;
    // 鼠标越过了别的模块的中线就换到它那一边（多过几个像素才算，免得面板挪了一点又换回来）
    float along = Vertical() ? pt.Y : pt.X, hysteresis = Px(6);
    std::vector<float> centers;
    int cur = -1;
    for (int m : Mods().order) {
        if (!ModuleShown(m)) continue;
        if (m == s_moveModule) {
            cur = static_cast<int>(centers.size());
            continue;
        }
        centers.push_back(L.modPos[m] + L.modLen[m] / 2);
    }
    if (cur < 0) return;
    int k = 0;
    while (k < static_cast<int>(centers.size()) && centers[k] < along) ++k;
    if (k > cur && along < centers[k - 1] + hysteresis) k = cur;
    if (k < cur && along > centers[k] - hysteresis) k = cur;
    if (k == cur) return;
    ModuleSnap snap = SnapModules();
    MoveModule(s_moveModule, k);
    EditRelayout();
    SlideModules(snap);  // 让位的模块滑过去
    Redraw();
}

void ShowPart(int part, bool on);
void ApplyLayout(const ModuleSet& next);

// 自由布局里换一样东西的框，从现在画的样子慢慢变过去
void SetFreeBox(int item, const FreeBox& to) {
    BoxSnap boxes = SnapBoxes();
    Mods().box[item] = to;
    AnimateBoxes(boxes);
    s_scaleLayout = true;
    EditRelayout();
}

// 自由布局里显示了一样东西：回到上次的框（那里被占了、出了区域就找最近的空位，哪儿都没有就当没放过、按原来的大小
// 另找地方），从很小长到框那么大。隐藏的框留着，下次显示还在那里
void ShowFreePart(int part, bool on) {
    ModuleSet& mods = Mods();
    int item = part;
    if (PillModule(part) && !PillSlider(part == kModVolume ? 0 : 1)) item = kFreeLevels;  // 在调节条那一行的
    BoxSnap boxes = SnapBoxes();
    s_boxStart = -1e9;
    ComputeLayout();  // 先看这次有哪些，没放过的找好地方
    if (on && s_freePresent[item]) {
        FreeBox& b = mods.box[item];
        if (b.w > 0 && (!InCanvas(mods, b) || Collides(b, item))) {
            FreeBox want = b;
            want.x = std::clamp(want.x, 0.0f, std::max(0.0f, mods.freeW - want.w));
            want.y = std::clamp(want.y, 0.0f, std::max(0.0f, mods.freeH - want.h));
            b = FindSpot(want, item);
            if (b.w <= 0) ComputeLayout();
        }
        const FreeBox& to = mods.box[item];
        boxes.b[item] = {to.x + to.w * 0.475f, to.y + to.h * 0.475f, to.w * 0.05f, to.h * 0.05f};
    }
    AnimateBoxes(boxes);
    s_scaleLayout = true;
    EditRelayout();
}

// 只有目标栏已接收，原栏才移除模块。两条栏的变化由同一个编辑动作记录。
bool GiveToOther(int part, POINT screen, int panel) {
    if (panel < 0) return false;
    DragParts moving = PartsBeingMoved(part);
    InPanel other(panel);
    if (!s_open || !EditingLayout()) return false;
    DropPlan plan = PlanDrop(moving, screen);
    if (plan.state != DropState::Ready) return false;
    ModuleSet next = Mods();
    for (int p : moving.parts)
        if (p != kPartNone) next.*kPartEnabled[p] = true;
    for (const DropSlot& slot : plan.slots) {
        if (next.free) {
            if (slot.box.w > 0) next.box[slot.item] = slot.box;
        } else if (slot.item >= 0 && slot.item < kModuleCount) {
            auto* end = next.order + kModuleCount;
            auto* from = std::find(next.order, end, slot.item);
            auto* before = std::find(next.order, end, slot.before);
            if (from < before) std::rotate(from, from + 1, before);
            else if (before < from) std::rotate(before, from, from + 1);
        }
    }
    ApplyLayout(next);
    return true;
}

bool EndModuleDrag() {
    int part = s_moveModule;
    bool out = s_moveOut;
    int peer = s_movePeer;
    bool free = FreeLayout();
    BoxSnap boxes;
    ModuleSnap snap = SnapModules();
    if (free) {
        boxes = SnapBoxes();
        boxes.b[part] = DraggedBox();
    }
    s_moveModule = kPartNone;  // 先清掉：放开鼠标捕获时还会再进来
    s_moveOut = false;
    s_movePeer = -1;
    s_guideX = s_guideY = -1;
    ClearDropPreview();
    if (GetCapture() == s_hwnd) ReleaseCapture();
    if (out && GiveToOther(part, s_moveCur, peer)) {
        if (!EditingLayout() || !s_editSession->beforeAction) return false;
        const ModuleSet& original = s_editSession->beforeAction->modules[ModuleSideOf(s_edge)];
        if (original.free != free || !std::equal(original.order, original.order + kModuleCount, Mods().order)) {
            Mods() = original;  // 撤掉拖动途中临时改的布局，只留下这次跨栏移动
            EditRelayout();
        }
        ShowPart(part, false);
        return true;
    }
    if (free) {
        if (!out && s_moveLand.w > 0) Mods().box[part] = s_moveLand;
        AnimateBoxes(boxes);
        s_scaleLayout = true;
        EditRelayout();
    } else {
        SlideModules(snap);
        Redraw();
    }
    return !out && (!free || s_moveLand.w > 0);
}

// 编辑模式里隐藏、显示一个模块：只改这条边的草稿，别的模块滑到新位置。
// 别的模块滑到新位置
std::vector<Tile> BuildTiles(const std::vector<WindowEntry>& windows);

void ShowPart(int part, bool on) {
    const wchar_t* name = PartName(part);
    ModuleSet& mods = Mods();
    if (part == kModStart || part == kModWindows) {
        // 开始按钮、窗口格子：只有底部和侧边一起时才能隐藏，要先换成自由布局（按顺序排时它们总在）
        if (!s_multiBar) return;
        if (!FreeLayout()) {
            ConvertToFree();
            EditRelayout();
        }
    }
    ModuleSnap snap = SnapModules();
    ScaleSnap scales = SnapScales();
    float oldGrow = s_tileGrow;
    switch (part) {
        case kModTray:
            mods.tray = on;
            s_tray = on ? Tray_Hidden() : std::vector<TrayApp>();
            s_trayPage = s_trayFirst = 0;
            if (on) Tray_Refresh();
            break;
        case kModMedia:
            mods.media = on;
            ConfigureLayoutMedia();
            s_media = on ? Media_Get() : MediaInfo();
            if (on) Media_Query();
            break;
        case kModIme:
            mods.ime = on;
            s_showIme = on;
            RefreshIme();
            break;
        case kModBattery:
            mods.battery = on;
            s_battery = Battery_Get();
            s_showBattery = on && s_battery.present;
            break;
        case kModClock: mods.clock = on; break;
        case kModStart:
            mods.start = on;
            if (!on && s_sel == 0) s_sel = DefaultSelection();
            if (on && s_sel < 0) s_sel = 0;
            break;
        case kModWindows:
            mods.windows = on;
            s_allItems = on ? BuildTiles(EnumerateWindows(s_prevForeground, IconPx(), s_monitor)) : std::vector<Tile>();
            s_items = GroupTiles(s_allItems);
            s_filter.clear();
            s_lockedItemsW = 0;
            s_first = 0;
            HideThumb();
            s_sel = DefaultSelection();
            break;
        case kPartLevels:  // 跨栏时移除下面那一行放着的调节条
            if (RowSlider(0)) mods.volume = false;
            if (RowSlider(1)) mods.brightness = false;
            SyncSliders(false);
            break;
        case kModVolume:
        case kModBright:
            (part == kModVolume ? mods.volume : mods.brightness) = on;
            SyncSliders(on);
            break;
        case kPartRadios:
            mods.radios = on;
            s_radioCount = 0;
            for (int i = 0; on && i < kRadioCount; ++i) {
                s_radio[i] = Radios_Get(i);
                if (s_radio[i].status != kRadioMissing && s_radio[i].status != kRadioReading) s_radioIds[s_radioCount++] = i;
            }
            if (on) Radios_Query(s_hwnd);
            break;
        default: return;
    }
    Log(L"编辑模式里%ls了%ls", on ? L"显示" : L"隐藏", name);
    SyncMediaShown();
    s_editHover = kPartNone;
    s_hoverModule = -1;
    if (FreeLayout()) {
        ShowFreePart(part, on);
        return;
    }
    // 刚显示出来的模块从很小长到它的大小，别的模块跟着让开；格子放大补位的倍数变了的话，格子也慢慢变过去
    s_scaleStart = -1e9;
    FitTiles();
    for (int m = 0; m < kModuleCount; ++m)
        if (TileBased(m)) scales.k[m] *= oldGrow / s_tileGrow;
    if (on && part < kModuleCount) scales.k[part] = 0.05f;
    AnimateScales(scales);
    s_scaleLayout = true;
    EditRelayout();
    SlideModules(snap);
    if (on && part < kModuleCount) s_modFrom[part] = PointF(0, 0);  // 在自己的位置上长出来，不从别处滑过来
    Redraw();
}

// ---- 编辑模式：拖面板挪位置 ----

// 主栏保留按屏幕存位置的能力。共用位置和辅助栏的位置则按物理边保存。
void StorePlace() {
    auto& draft = *EditingLayout();
    if (s_cur == 0 && g_settings.popupPerScreen) {
        std::wstring key = MonitorKey(s_monitor);
        ScreenPlace* p = FindScreenPlace(draft.screens, key);
        if (!p) {
            draft.screens.push_back({key, s_placed, s_align, s_offset});
        } else {
            p->edge = s_placed;
            p->align = s_align;
            p->offset = s_offset;
        }
    } else {
        auto& bar = draft.bars[ModuleSideOf(s_edge)];
        bar.align = s_align;
        bar.offset = s_offset;
    }
}

void BeginPanelMove(POINT screen) {
    s_movePanel = true;
    s_moveAt = screen;
    s_moveFromPos = s_pos;
    s_moveFromAlign = s_align;
    s_moveFromOffset = s_offset;
    SetCapture(s_hwnd);
    SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
    Redraw();
}

// 面板跟着鼠标沿着屏幕边走。靠近正中间、两头时吸过去，记成居中、靠左、靠右（原来就是这样的话保持原来的，比如跟随系统）
void DragPanel(POINT screen) {
    bool v = Vertical();
    const RECT& b = s_bounds;
    LONG from = v ? b.top : b.left, to = v ? b.bottom : b.right;
    int size = v ? s_height : s_width;
    if (size >= to - from) return;
    int at = (v ? s_moveFromPos.y : s_moveFromPos.x) + (v ? screen.y - s_moveAt.y : screen.x - s_moveAt.x);
    at = std::clamp<int>(at, from, to - size);
    int snap = static_cast<int>(Px(16));
    int center = static_cast<int>(from + (to - from - size) / 2);
    int align = kAlignCustom;
    if (std::abs(at - center) <= snap) align = kAlignCenter;
    else if (!v && at - from <= snap) align = kAlignLeft;
    else if (!v && to - size - at <= snap) align = kAlignRight;
    // 吸到了原来对齐的位置：保持原来的设置
    int fromAlign = s_moveFromAlign;
    s_align = fromAlign;
    bool same = align == kAlignCenter ? (v ? fromAlign != kAlignCustom : EffectiveAlign() == kAlignCenter)
                                      : align != kAlignCustom && EffectiveAlign() == align;
    if (!same) s_align = v && align == kAlignCenter ? kAlignSystem : align;
    if (s_align == kAlignCustom)
        s_offset = std::clamp(static_cast<int>(std::lround((at + size / 2.0 - from) * kMaxPopupOffset / (to - from))), 0,
                              kMaxPopupOffset);
    POINT was = s_pos;
    UpdatePlacement();
    if (was.x != s_pos.x || was.y != s_pos.y) s_baseValid = false;
    Redraw();
}

void EndPanelMove() {
    s_movePanel = false;
    if (GetCapture() == s_hwnd) ReleaseCapture();
    if (s_align != s_moveFromAlign || s_offset != s_moveFromOffset) {
        StorePlace();
        Log(L"拖动挪了迷你任务栏：%ls（%d）", PlaceText().c_str(), s_offset);
    }
    Redraw();
}

SideBarPlacement ThreeBarDefaultPlacement() {
    const Settings& defaults = ThreeBarDefaults();
    if (Vertical()) return defaults.sideBar[s_edge - kEdgeLeft];
    return {defaults.popupAlign, defaults.popupOffset, defaults.popupLength, defaults.popupRadius};
}

bool AtDefaultPlace() {
    if (s_placed == kEdgeAll) {
        const SideBarPlacement place = ThreeBarDefaultPlacement();
        return s_align == place.align && s_offset == place.offset;
    }
    return Vertical() ? s_align != kAlignCustom : s_align == kAlignSystem;
}

// 双击挪面板的地方：恢复本栏的默认位置。
void ResetPlace() {
    if (AtDefaultPlace()) return;
    const SideBarPlacement place = s_placed == kEdgeAll ? ThreeBarDefaultPlacement() : SideBarPlacement{};
    s_align = place.align;
    s_offset = place.offset;
    StorePlace();
    Log(L"迷你任务栏恢复默认位置");
    EditRelayout();
}

// ---- 编辑模式：改模块大小 ----

// 改设置里各模块的大小（change 里改），从现在画着的大小慢慢变过去。格子放大补位的倍数先按新的大小算好，
// 动画中不变；它变了的话，跟着格子边长走的模块从同样大的地方开始变，不会先跳一下
// gapFrom：图标间距也改了的话，它从现在画着的这么多像素变过去
template <class F>
void ChangeScales(F change, float gapFrom = -1) {
    ScaleSnap snap = SnapScales();
    float oldGrow = s_tileGrow;
    change();
    s_scaleStart = s_gapStart = -1e9;  // 先按新的大小、间距排一遍
    FitTiles();
    for (int m = 0; m < kModuleCount; ++m)
        if (TileBased(m)) snap.k[m] *= oldGrow / s_tileGrow;
    AnimateScales(snap);
    if (gapFrom >= 0) {
        s_gapFrom = gapFrom;
        s_gapStart = NowMs();
    }
    s_scaleLayout = true;
    s_glass.Extend(GrowArea());
    ScaleRelayout();
    Redraw();
}

// 把一个模块改成看起来 percent 那么大。格子正自动放大补位、还没改过大小时，先把放大的倍数记到跟着格子走的模块上
// （改过大小就不再自动放大），别的模块看起来不变
void SetModuleScale(int m, int percent) {
    percent = std::clamp(percent, kMinModuleScale, kMaxModuleScale);
    if (percent == VisualPercent(m)) return;
    ChangeScales([&] {
        ModuleSet& mods = Mods();
        if (!CustomScales() && s_tileGrow > 1) {
            int grown = std::clamp(static_cast<int>(std::lround(100 * s_tileGrow)), kMinModuleScale, kMaxModuleScale);
            for (int k = 0; k < kModuleCount; ++k)
                if (TileBased(k)) mods.scale[k] = grown;
        }
        mods.scale[m] = percent;
    });
}

// 编辑模式里改了自由布局里托盘的框：草稿里的全局托盘样式跟着框的样子。
void SyncTrayStyle() {
    const FreeBox& b = Mods().box[kModTray];
    if (!FreeLayout() || b.w <= 0) return;
    int style = TrayBoxLong(b, Vertical()) ? kTrayRow : kTrayStacked;
    int& trayStyle = EditingLayout()->trayStyle;
    if (style == trayStyle) return;
    trayStyle = s_look.trayStyle = style;
    Log(L"编辑模式里改了托盘的框，托盘图标换成了%ls", style == kTrayRow ? L"一行大图标" : L"小图标堆叠");
    EditRelayout();
    for (int panel : kPanelSlots) {  // 其它面板上的托盘也换
        if (!PeerOpen(panel)) continue;
        InPanel other(panel);
        if (s_editing) {
            s_look.trayStyle = style;
            EditRelayout();
        }
    }
}

// 双击自由布局里的圆点：框恢复原来的大小（中心不动；那里放不下就找最近的空位）
void ResetFreeBox(int item) {
    ModuleSet& mods = Mods();
    FreeBox b = mods.box[item];
    SizeF n = NaturalSize(s_L, item);
    n.Width = std::min(n.Width, mods.freeW);
    n.Height = std::min(n.Height, mods.freeH);
    FreeBox want{b.x + (b.w - n.Width) / 2, b.y + (b.h - n.Height) / 2, n.Width, n.Height};
    want.x = std::clamp(want.x, 0.0f, mods.freeW - n.Width);
    want.y = std::clamp(want.y, 0.0f, mods.freeH - n.Height);
    if (Collides(want, item)) want = FindSpot(want, item);
    if (want.w <= 0 || (want.x == b.x && want.y == b.y && want.w == b.w && want.h == b.h)) return;
    SetFreeBox(item, want);
    Log(L"双击恢复了%ls的大小", PartName(item));
    if (item == kModTray) SyncTrayStyle();
}

// 自由布局里改框的大小：不小于最小、不出区域（anchor 那个角不动，right / top：框往右、往上长）。
// 叠到别的上面时先长一个方向再长另一个，挑面积大的
FreeBox GrowBox(int item, const FreeBox& b0, float ax, float ay, bool right, bool top, float w, float h) {
    const ModuleSet& mods = Mods();
    SizeF least = MinBoxSize(s_L, item);
    w = std::clamp(w, least.Width, std::max(least.Width, right ? mods.freeW - ax : ax));
    h = std::clamp(h, least.Height, std::max(least.Height, top ? ay : mods.freeH - ay));
    auto boxAt = [&](float bw, float bh) { return FreeBox{right ? ax : ax - bw, top ? ay - bh : ay, bw, bh}; };
    FreeBox b = boxAt(w, h);
    if (!Collides(b, item)) return b;
    // 从 from 往 to 走，走到刚好不叠
    auto reach = [&](float fromW, float fromH, float toW, float toH) {
        float lo = 0, hi = 1;
        for (int i = 0; i < 12; ++i) {
            float t = (lo + hi) / 2;
            if (Collides(boxAt(fromW + (toW - fromW) * t, fromH + (toH - fromH) * t), item)) hi = t;
            else lo = t;
        }
        return boxAt(fromW + (toW - fromW) * lo, fromH + (toH - fromH) * lo);
    };
    FreeBox wide = reach(b0.w, b0.h, w, b0.h);
    wide = reach(wide.w, b0.h, wide.w, h);
    FreeBox tall = reach(b0.w, b0.h, b0.w, h);
    tall = reach(b0.w, tall.h, w, tall.h);
    return wide.w * wide.h >= tall.w * tall.h ? wide : tall;
}

// 圆点在框的哪个角（和 HandlePoint 一样）：横排右上，竖排贴左边时右下、贴右边时左下
void HandleCorner(bool& right, bool& top) {
    right = !Vertical() || s_edge == kEdgeLeft;
    top = !Vertical();
}

// 自由布局里拖圆点：对角不动，长宽分别跟着鼠标（按住 Shift 不变形）
void DragFreeScale(POINT screen) {
    int item = s_scaleModule;
    const FreeBox& b0 = s_scaleBox0;
    float u = FreeUnit(), dx = (screen.x - s_scaleAt.x) / u, dy = (screen.y - s_scaleAt.y) / u;
    bool right, top;
    HandleCorner(right, top);
    float w = b0.w + (right ? dx : -dx), h = b0.h + (top ? -dy : dy);
    if ((GetKeyState(VK_SHIFT) & 0x8000) && b0.w > 0 && b0.h > 0) {
        float k = std::max(w / b0.w, h / b0.h);
        w = b0.w * k;
        h = b0.h * k;
    }
    float ax = right ? b0.x : b0.x + b0.w, ay = top ? b0.y + b0.h : b0.y;
    Mods().box[item] = GrowBox(item, b0, ax, ay, right, top, w, h);
    EditRelayout();
}

// 按下了模块角上的圆点：开始拖着改大小（双击恢复 100%）。自由布局时长宽分别改，双击恢复原来的大小
void BeginScaleDrag(int m, POINT screen) {
    if (FreeLayout()) {
        if (EditClickTwice(screen)) {
            ResetFreeBox(m);
            return;
        }
        if (BoxesChanging()) {
            s_boxStart = -1e9;
            EditRelayout();
        }
        s_scaleModule = m;
        s_scaleBox0 = Mods().box[m];
        s_scaleAt = screen;
        SetCapture(s_hwnd);
        Redraw();
        return;
    }
    if (EditClickTwice(screen)) {
        if (Mods().scale[m] != 100) {
            SetModuleScale(m, 100);
            Log(L"双击恢复了%ls的大小", PartName(m));
        }
        return;
    }
    s_scaleModule = m;
    s_scaleFromPercent = Mods().scale[m];
    s_scaleFromK = s_L.modK[m] * (TileBased(m) ? s_tileGrow : 1.0f);  // 看起来的大小
    PointF anchor, handle = HandlePoint(m, &anchor);
    PointF origin(static_cast<REAL>(s_pos.x), static_cast<REAL>(s_pos.y));
    s_scaleAnchor = anchor + origin;
    s_scaleDiag = handle - anchor;
    SetCapture(s_hwnd);
    Redraw();
}

// 按鼠标沿着对角线走了多远成比例改（拖回原处就是原来的大小），5% 一档
void DragScale(POINT screen) {
    if (FreeLayout()) {
        if (s_scaleModule >= 0) DragFreeScale(screen);
        return;
    }
    float len2 = s_scaleDiag.X * s_scaleDiag.X + s_scaleDiag.Y * s_scaleDiag.Y;
    if (s_scaleModule < 0 || len2 < 1) return;
    float dx = screen.x - s_scaleAnchor.X, dy = screen.y - s_scaleAnchor.Y;
    float along = (dx * s_scaleDiag.X + dy * s_scaleDiag.Y) / len2;
    int percent = static_cast<int>(std::lround(s_scaleFromK * along * 100 / 5)) * 5;
    SetModuleScale(s_scaleModule, percent);
}

void EndScaleDrag() {
    int m = s_scaleModule;
    s_scaleModule = -1;  // 先清掉：放开鼠标捕获时还会再进来
    if (GetCapture() == s_hwnd) ReleaseCapture();
    if (FreeLayout()) {
        const FreeBox& b = Mods().box[m];
        if (b.x != s_scaleBox0.x || b.y != s_scaleBox0.y || b.w != s_scaleBox0.w || b.h != s_scaleBox0.h) {
            Log(L"拖圆点改了%ls的大小：%.0f × %.0f", PartName(m), b.w, b.h);
            if (m == kModTray) SyncTrayStyle();
        }
    } else if (Mods().scale[m] != s_scaleFromPercent) {
        Log(L"拖动改了%ls的大小：%d%%", PartName(m), Mods().scale[m]);
    }
    Redraw();
}

// 滚轮在模块上：一格 5%（自由布局时框以中心放大缩小，不叠到别的上面）
void WheelScale(int m, int notches) {
    if (FreeLayout()) {
        const ModuleSet& mods = Mods();
        FreeBox b = mods.box[m];
        SizeF least = MinBoxSize(s_L, m);
        float k = std::pow(1.05f, static_cast<float>(notches));
        float w = std::clamp(b.w * k, least.Width, std::max(least.Width, mods.freeW));
        float h = std::clamp(b.h * k, least.Height, std::max(least.Height, mods.freeH));
        auto boxAt = [&](float t) {  // 从原来的框往放大缩小以后的走 t
            float bw = b.w + (w - b.w) * t, bh = b.h + (h - b.h) * t;
            FreeBox r{b.x + (b.w - bw) / 2, b.y + (b.h - bh) / 2, bw, bh};
            r.x = std::clamp(r.x, 0.0f, std::max(0.0f, mods.freeW - bw));
            r.y = std::clamp(r.y, 0.0f, std::max(0.0f, mods.freeH - bh));
            return r;
        };
        float lo = 0, hi = 1;
        if (!Collides(boxAt(1), m)) lo = 1;
        for (int i = 0; i < 12 && lo < 1; ++i) {
            float t = (lo + hi) / 2;
            if (Collides(boxAt(t), m)) hi = t;
            else lo = t;
        }
        if (lo > 0.01f) SetFreeBox(m, boxAt(lo));
        s_wheelScaled = s_hoverModule = m;
        if (m == kModTray) SyncTrayStyle();
        Redraw();
        return;
    }
    SetModuleScale(m, VisualPercent(m) + 5 * notches);
    s_wheelScaled = s_hoverModule = m;
    Redraw();
}

// ---- 编辑模式：拖格子之间的缝改图标间距 ----

// 图标间距改成 gap 像素（按 100% 大小算），从现在画着的间距慢慢变过去
void SetIconGap(int gap) {
    gap = std::clamp(gap, 0, kMaxIconGap);
    if (gap == s_look.iconGap) return;
    EditingLayout()->iconGap = gap;
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (s_editing) ChangeScales([&] { s_look.iconGap = gap; }, GapNow());
    }
}

// 按下了格子之间的缝：开始拖着改间距（双击恢复默认）
void BeginGapDrag(int after, POINT screen) {
    if (EditClickTwice(screen)) {
        SetIconGap(kDefaultIconGap);
        return;
    }
    s_gapDrag = after;
    s_gapFromValue = s_look.iconGap;
    s_gapAt = screen;
    SetCapture(s_hwnd);
    SetCursor(LoadCursorW(nullptr, Vertical() ? IDC_SIZENS : IDC_SIZEWE));
    Redraw();
}

// 沿着排列方向往后（右、下）拖变宽，鼠标走两个像素（按 100% 缩放算）间距变一个像素
void DragGap(POINT screen) {
    if (s_gapDrag < 0) return;
    float moved = static_cast<float>(Vertical() ? screen.y - s_gapAt.y : screen.x - s_gapAt.x);
    SetIconGap(s_gapFromValue + static_cast<int>(std::lround(moved / Px(2))));
}

void EndGapDrag() {
    s_gapDrag = -1;  // 先清掉：放开鼠标捕获时还会再进来
    if (GetCapture() == s_hwnd) ReleaseCapture();
    Redraw();
}

// 滚轮在缝上：一格一个像素（往上滚变宽）
void WheelGap(int notches) {
    SetIconGap(s_look.iconGap + notches);
    s_wheelGap = true;
    Redraw();
}

// ---- 编辑模式：保存、换回、恢复布局 ----

void LoadModules(bool preview);

void ReloadLayoutModules(bool windowsWereShown) {
    LoadModules(false);
    if (WindowsShown() != windowsWereShown) {
        s_allItems = WindowsShown() ? BuildTiles(EnumerateWindows(s_prevForeground, IconPx(), s_monitor))
                                    : std::vector<Tile>();
        s_items = GroupTiles(s_allItems);
        s_filter.clear();
        s_lockedItemsW = 0;
        s_first = 0;
        s_sel = DefaultSelection();
    }
    if (s_sel <= 0) s_sel = DefaultSelection();
}

// 一样东西现在画在屏幕上的哪里（换布局时从这里变过去）
RectF ItemScreenRect(int item) {
    RectF r = FreeLayout() ? FreeRect(item) : SeqRect(item);
    r.Offset(static_cast<REAL>(s_pos.x), static_cast<REAL>(s_pos.y));
    return r;
}

// 换成另一份布局（保存的、默认的）：显示哪些、顺序、大小、自由布局一起换，各样东西从原来的地方变过去
void ApplyLayout(const ModuleSet& next) {
    bool windowsWereShown = WindowsShown();
    RectF old[kFreeItems];
    bool had[kFreeItems];
    float oldK[kModuleCount];
    for (int i = 0; i < kFreeItems; ++i) {
        had[i] = EditPartShown(i);
        if (had[i]) old[i] = ItemScreenRect(i);
    }
    for (int m = 0; m < kModuleCount; ++m) oldK[m] = s_L.modK[m] * (TileBased(m) ? s_tileGrow : 1.0f);
    Mods() = next;
    ConfigureLayoutMedia();
    ReloadLayoutModules(windowsWereShown);
    s_scaleStart = s_gapStart = s_boxStart = s_modStart = -1e9;
    s_editHover = kPartNone;
    s_hoverModule = -1;
    FitTiles();
    UpdatePlacement();
    if (FreeLayout()) {  // 各个框从原来画的地方变过去，新出来的从很小长出来
        BoxSnap boxes = SnapBoxes();
        float u = FreeUnit();
        for (int i = 0; i < kFreeItems; ++i) {
            const FreeBox& to = Mods().box[i];
            if (!s_freePresent[i] || to.w <= 0) continue;
            const RectF& r = old[i];
            boxes.b[i] = had[i] ? FreeBox{(r.X - s_pos.x - s_L.freeX) / u, (r.Y - s_pos.y - s_L.freeY) / u, r.Width / u, r.Height / u}
                                : FreeBox{to.x + to.w * 0.475f, to.y + to.h * 0.475f, to.w * 0.05f, to.h * 0.05f};
        }
        AnimateBoxes(boxes);
    } else {  // 各模块从原来的大小变过去、从原来的地方滑过来
        ScaleSnap scales;
        for (int m = 0; m < kModuleCount; ++m) scales.k[m] = had[m] ? oldK[m] / (TileBased(m) ? s_tileGrow : 1.0f) : 0.05f;
        AnimateScales(scales);
        ScaleRelayout();
        for (int m = 0; m < kModuleCount; ++m) {
            s_modFrom[m] = PointF(0, 0);
            if (!had[m] || !ModuleShown(m)) continue;
            RectF now = ItemScreenRect(m);
            s_modFrom[m] = PointF(old[m].X + old[m].Width / 2 - (now.X + now.Width / 2),
                                  old[m].Y + old[m].Height / 2 - (now.Y + now.Height / 2));
        }
        s_modStart = NowMs();
    }
    s_scaleLayout = true;
    EditRelayout();
}

bool DefaultLayout() {
    const ModuleSet& mods = Mods();
    if (s_placed == kEdgeAll)
        return PanelLength() == ThreeBarDefaultPlacement().length &&
               ModuleSetText(mods) == ModuleSetText(ThreeBarDefaults().modules[ModuleSideOf(s_edge)]);
    if (mods.free || CustomScales()) return false;
    for (int i = 0; i < kModuleCount; ++i)
        if (mods.order[i] != i) return false;
    return true;
}

// 三边模式恢复本栏的预设，其他模式恢复模块顺序和大小。
void ResetLayout() {
    if (DefaultLayout()) return;
    if (s_placed == kEdgeAll) {
        PanelLength() = ThreeBarDefaultPlacement().length;
        ApplyLayout(ThreeBarDefaults().modules[ModuleSideOf(s_edge)]);
        Log(L"迷你任务栏恢复默认布局");
        return;
    }
    ModuleSet next = Mods();
    for (int i = 0; i < kModuleCount; ++i) next.order[i] = i;
    std::fill(next.scale, next.scale + kModuleCount, 100);
    next.free = false;
    next.freeW = next.freeH = 0;
    std::fill(next.box, next.box + kFreeItems, FreeBox());
    Log(L"迷你任务栏恢复默认布局");
    ApplyLayout(next);
}

// 把本栏布局记到草稿里的快照槽，完成编辑时和布局一起写入设置。
void SaveLayout() {
    std::wstring& saved = EditingLayout()->saved[ModuleSideOf(s_edge)];
    saved = ModuleSetText(Mods());
    s_editNote = Tr(L"已记录本栏布局");
    Redraw();
}

void RestoreLayout() {
    ModuleSet next;
    if (!ParseModuleSetText(EditingLayout()->saved[ModuleSideOf(s_edge)], next)) return;
    Log(L"迷你任务栏换回保存的布局");
    ApplyLayout(next);
}

// Ctrl+滚轮在面板空白处：全局比例每格 5%（和拖顺序布局的粗细边一样）
void WheelPanel(int notches) {
    s_glass.Extend(GrowArea());
    s_baseValid = false;
    SetPopupSize(LayoutScale() + 5 * notches, PanelLength());
    s_wheelPanel = true;
    Redraw();
}

// 编辑模式里的右键菜单：显示哪些模块、保存 / 换回 / 恢复布局、恢复位置、完成
void ShowEditMenu(POINT client) {
    if (!EditingLayout()) return;
    enum { kCmdPlace = 1, kCmdDone, kCmdCancel, kCmdUndo, kCmdSave, kCmdRestore, kCmdReset, kCmdPart = 100 };
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    std::vector<int> parts = {kModTray, kModMedia, kModIme, kModBattery, kModClock, kModVolume, kModBright, kPartRadios};
    const ModuleSet& mods = Mods();
    std::vector<bool> shown = {mods.tray,  mods.media,  mods.ime,        mods.battery,
                               mods.clock, mods.volume, mods.brightness, mods.radios};
    if (s_multiBar) {  // 底部和侧边一起：开始按钮、窗口格子也能隐藏（放到另一条上）
        parts.insert(parts.begin(), {kModStart, kModWindows});
        shown.insert(shown.begin(), {StartShown(), WindowsShown()});
    }
    for (size_t i = 0; i < parts.size(); ++i)
        AppendMenuW(menu, MF_STRING | (shown[i] ? MF_CHECKED : 0), kCmdPart + parts[i], PartName(parts[i]));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    bool saved = !EditingLayout()->saved[ModuleSideOf(s_edge)].empty();
    AppendMenuW(menu, MF_STRING, kCmdSave, Tr(L"记录本栏布局"));
    AppendMenuW(menu, MF_STRING | (saved ? 0 : MF_GRAYED), kCmdRestore, Tr(L"换回本栏记录的布局"));
    AppendMenuW(menu, MF_STRING | (DefaultLayout() ? MF_GRAYED : 0), kCmdReset, Tr(L"恢复本栏默认布局"));
    AppendMenuW(menu, MF_STRING | (AtDefaultPlace() ? MF_GRAYED : 0), kCmdPlace, Tr(L"恢复本栏默认位置"));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (s_editSession->undo.empty() ? MF_GRAYED : 0), kCmdUndo, Tr(L"撤销上一步\tCtrl+Z"));
    AppendMenuW(menu, MF_STRING, kCmdDone, Tr(L"保存并退出\tEnter / F2"));
    AppendMenuW(menu, MF_STRING, kCmdCancel, Tr(L"取消本次编辑\tEsc"));
    POINT at = {client.x + s_pos.x, client.y + s_pos.y};
    s_menuOpen = true;
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY | MenuAlign(), at.x, at.y, 0, s_hwnd,
                              nullptr);
    s_menuOpen = false;
    DestroyMenu(menu);
    if (!cmd || !s_open || !s_editing) return;
    if (cmd == kCmdDone || cmd == kCmdCancel) {
        FinishEditing(cmd == kCmdDone);
        return;
    }
    if (cmd == kCmdUndo) {
        UndoEdit();
        return;
    }
    if (!BeginEditAction()) return;
    s_editNote.clear();
    if (cmd >= kCmdPart) {
        int part = static_cast<int>(cmd) - kCmdPart;
        for (size_t i = 0; i < parts.size(); ++i)
            if (parts[i] == part) ShowPart(part, !shown[i]);
    } else if (cmd == kCmdSave) {
        SaveLayout();
    } else if (cmd == kCmdRestore) {
        RestoreLayout();
    } else if (cmd == kCmdReset) {
        ResetLayout();
    } else if (cmd == kCmdPlace) {
        ResetPlace();
    }
    EndEditAction(true);
}

// 自由布局里双击边：那个方向上去掉空白（区域刚好包住里面的东西）
void FitFreeArea(int edges) {
    ModuleSet& mods = Mods();
    bool fitX = (edges & (kResizeLeft | kResizeRight)) != 0, fitY = (edges & (kResizeTop | kResizeBottom)) != 0;
    float x0 = FLT_MAX, y0 = FLT_MAX, x1 = -FLT_MAX, y1 = -FLT_MAX;
    for (int i = 0; i < kFreeItems; ++i) {
        const FreeBox& b = mods.box[i];
        if (!s_freePresent[i] || b.w <= 0) continue;
        x0 = std::min(x0, b.x);
        y0 = std::min(y0, b.y);
        x1 = std::max(x1, b.x + b.w);
        y1 = std::max(y1, b.y + b.h);
    }
    if (x0 > x1) return;
    float dx = fitX ? -x0 : 0, dy = fitY ? -y0 : 0;
    float w = fitX ? std::max(16.0f, x1 - x0) : mods.freeW, h = fitY ? std::max(16.0f, y1 - y0) : mods.freeH;
    if (w == mods.freeW && h == mods.freeH && dx == 0 && dy == 0) return;
    for (FreeBox& b : mods.box) {
        if (b.w <= 0) continue;
        b.x += dx;
        b.y += dy;
    }
    mods.freeW = w;
    mods.freeH = h;
    Log(L"双击边去掉了自由布局区域的空白：%.0f × %.0f", w, h);
    EditRelayout();
}

// 自由布局里拖边：改那块区域的大小，里面的东西在屏幕上不动（面板只往拖的那边长，居中时另一头钉住），
// 不能小到放不下里面的东西；最厚 kMaxFreeThick，最长到屏幕
void DragFreeArea(POINT screen) {
    ModuleSet& mods = Mods();
    const FreeSnap& from = s_freeFrom;
    bool v = Vertical();
    float u = FreeUnit();
    float d[2] = {(screen.x - s_resizeAt.x) / u, (screen.y - s_resizeAt.y) / u};
    float size[2] = {from.w, from.h}, shift[2] = {0, 0};
    for (int axis = 0; axis < 2; ++axis) {
        int low = axis == 0 ? kResizeLeft : kResizeTop, high = axis == 0 ? kResizeRight : kResizeBottom;
        if (!(s_resize & (low | high))) continue;
        bool lowEdge = (s_resize & low) != 0, lengthAxis = (axis == 1) == v;
        float moved = lowEdge ? -d[axis] : d[axis], grow = moved, f = lowEdge ? 1.0f : 0.0f;  // f：框跟着挪多少
        float s0 = size[axis], least = 16 - s0;
        for (int i = 0; i < kFreeItems; ++i) {
            const FreeBox& b = from.box[i];
            if (!s_freePresent[i] || b.w <= 0) continue;
            float p = axis == 0 ? b.x : b.y, len = axis == 0 ? b.w : b.h;
            if (f > 0) least = std::max(least, -p / f);
            if (f < 1) least = std::max(least, (p + len - s0) / (1 - f));
        }
        float most = (lengthAxis ? (ScreenSide() - 2 * s_L.margin - 2 * s_L.pad) / u : kMaxFreeThick) - s0;
        if (lengthAxis && s_resizeFixed != LONG_MIN) {  // 一头钉住：另一头最多长到屏幕边
            LONG limit = v ? (s_resizeFixedLow ? s_bounds.bottom : s_bounds.top) : (s_resizeFixedLow ? s_bounds.right : s_bounds.left);
            most = std::min(most, (std::abs(limit - s_resizeFixed) - s_resizeExtra) / u - s0);
        }
        grow = std::clamp(grow, least, std::max(least, most));
        size[axis] = s0 + grow;
        shift[axis] = f * grow;
    }
    mods.freeW = size[0];
    mods.freeH = size[1];
    for (int i = 0; i < kFreeItems; ++i) {
        mods.box[i] = from.box[i];
        if (mods.box[i].w <= 0) continue;
        mods.box[i].x += shift[0];
        mods.box[i].y += shift[1];
    }
    EditRelayout();
}

void BeginResize(int edges, POINT screen) {
    // 双击边恢复：改大小的边恢复 100%，改长度的边恢复成跟着内容
    bool twice = EditClickTwice(screen);
    s_glass.Extend(GrowArea());  // 背景按最大的大小截一整条（迷你任务栏自己盖着的那块用弹出时截的）
    s_baseValid = false;
    if (FreeLayout()) {  // 自由布局：拖边改那块区域的大小，双击去掉那个方向上的空白
        if (twice) {
            FitFreeArea(edges);
            return;
        }
        if (BoxesChanging()) {
            s_boxStart = -1e9;
            EditRelayout();
        }
        const ModuleSet& mods = Mods();
        s_freeFrom.w = mods.freeW;
        s_freeFrom.h = mods.freeH;
        std::copy(mods.box, mods.box + kFreeItems, s_freeFrom.box);
        // 居中、自定义位置时拖长度的边：另一头钉住（不然两头一起动，东西堆在一头时就缩不了）
        int align = EffectiveAlign();
        bool v = Vertical();
        s_resizeFixed = LONG_MIN;
        if ((edges & LengthEdges()) && (v || align == kAlignCenter || align == kAlignCustom)) {
            s_resizeFixedLow = (edges & (v ? kResizeBottom : kResizeRight)) != 0;
            LONG lo = v ? s_pos.y : s_pos.x, size = v ? s_height : s_width;
            s_resizeFixed = s_resizeFixedLow ? lo : lo + size;
            s_resizeExtra = size - (v ? mods.freeH : mods.freeW) * FreeUnit();
        }
    } else if (twice) {
        int percent = edges & ScaleEdges() ? kDefaultPopupScale : LayoutScale();
        int length = edges & LengthEdges() ? 0 : PanelLength();
        if (percent != LayoutScale() || length != PanelLength()) {
            SetPopupSize(percent, length);
            Log(L"双击迷你任务栏的边恢复：%ls", SizeText().c_str());
        }
        return;
    }
    s_resize = edges;
    s_resizeFrom = LayoutScale();
    s_resizeLenFrom = PanelLength();
    s_resizeDist = std::max(Px(8), ScaleDistance(screen));
    s_resizeLen = Vertical() ? s_L.panelH : s_L.panelW;
    s_resizeAt = screen;
    s_resizePinned = s_align == kAlignCustom &&
                     (Vertical() ? s_pos.y <= s_bounds.top || s_pos.y + s_height >= s_bounds.bottom
                                 : s_pos.x <= s_bounds.left || s_pos.x + s_width >= s_bounds.right);
    SetCapture(s_hwnd);
    SetCursor(LoadCursorW(nullptr, ResizeCursor(edges)));
    Redraw();
}

// 编辑模式里按下了鼠标左键（client：窗口里的位置）
void EditMouseDown(int x, int y) {
    DWORD pos = GetMessagePos();
    POINT screen = {GET_X_LPARAM(pos), GET_Y_LPARAM(pos)};
    s_editNote.clear();
    s_wheelPanel = false;
    if (int m = HandleAt(x, y); m >= 0) {
        BeginScaleDrag(m, screen);
        return;
    }
    if (int edges = ResizeEdgeAt(x, y)) {
        BeginResize(edges, screen);
        return;
    }
    if (int gap = GapAt(x, y); gap >= 0) {
        BeginGapDrag(gap, screen);
        return;
    }
    int part = EditPartAt(x, y);
    if (part == kPartPanel) {
        if (EditClickTwice(screen)) ResetPlace();
        else BeginPanelMove(screen);
    } else if (part != kPartNone) {
        s_edgeClickAt = 0;
        BeginModuleDrag(part, screen);
    }
}

void DragResize(POINT screen) {
    if (FreeLayout()) {
        DragFreeArea(screen);
        return;
    }
    int percent = LayoutScale(), length = PanelLength();
    if (s_resize & ScaleEdges()) percent = static_cast<int>(std::lround(s_resizeFrom * ScaleDistance(screen) / s_resizeDist));
    bool fit = (s_resize & LengthEdges()) != 0;
    if (fit)
        length = std::clamp(  // 媒体占的不算：拖的是没有媒体时的长度
            static_cast<int>(std::lround((LengthAt(screen) - s_holderRoom) / ScreenSide() * kMaxPopupLength)), 1,
            kMaxPopupLength);
    SetPopupSize(percent, length, fit);
}

void EndResize() {
    s_resize = 0;  // 先清掉：放开鼠标捕获时还会再进来
    if (GetCapture() == s_hwnd) ReleaseCapture();
    const ModuleSet& mods = Mods();
    if (FreeLayout()) {
        bool changed = mods.freeW != s_freeFrom.w || mods.freeH != s_freeFrom.h;
        if (s_resizeFixed != LONG_MIN && changed) {
            // 钉住一头改了长度：面板中心挪了，记成自定义位置
            bool v = Vertical();
            LONG from = v ? s_bounds.top : s_bounds.left, to = v ? s_bounds.bottom : s_bounds.right;
            double center = (v ? s_pos.y + s_height / 2.0 : s_pos.x + s_width / 2.0);
            s_align = kAlignCustom;
            s_offset = std::clamp(static_cast<int>(std::lround((center - from) * kMaxPopupOffset / std::max<LONG>(1, to - from))), 0,
                                  kMaxPopupOffset);
            StorePlace();
        }
        s_resizeFixed = LONG_MIN;
        UpdatePlacement();
        if (changed) Log(L"拖边改了自由布局的区域：%.0f × %.0f", mods.freeW, mods.freeH);
    } else if (LayoutScale() != s_resizeFrom || PanelLength() != s_resizeLenFrom) {
        Log(L"拖边改了迷你任务栏：%ls", SizeText().c_str());
    }
    Redraw();
}

void EditWheel(POINT screen, int delta, bool adjust) {
    if (!EditingLayout() || s_editSession->beforeAction) return;
    int peer = PeerAt(screen);  // Windows 可能把滚轮消息发给拿着键盘焦点的另一条
    InPanel in(peer >= 0 ? peer : s_cur);
    POINT pt = screen;
    ScreenToClient(s_hwnd, &pt);
    int part = EditPartAt(pt.x, pt.y);
    if (part == kPartNone) return;
    int& rest = adjust ? s_editWheelRest : s_wheelRest;
    rest += delta;
    int up = rest / WHEEL_DELTA;
    rest %= WHEEL_DELTA;
    if (!up) return;

    int module = EditModuleAt(pt.x, pt.y, part);
    if (!adjust) {
        if (module == kModTray && TrayScrolls()) {
            FlipTray(-up);
        } else if (module == kModWindows && ItemCount() > s_visible) {
            s_first = std::clamp(s_first - up, 0, ItemCount() - s_visible);
            Redraw();
        }
        return;
    }
    if (!BeginEditAction()) return;
    s_editNote.clear();
    if (part == kPartGap) WheelGap(up);
    else if (module >= 0) WheelScale(module, up);
    else if (part == kPartPanel) WheelPanel(up);
    EndEditAction(true);
}

// 编辑模式：面板四周一圈虚线，能拖的边中间一个小把手
void DrawEditFrame(Graphics& g) {
    const Layout& L = s_L;
    const Color accent = Colors().accent;
    float inset = Px(1.5f);
    RectF r(L.panelX + inset, L.panelY + inset, L.panelW - 2 * inset, L.panelH - 2 * inset);
    GraphicsPath path;
    AddRoundRect(path, r, std::max(0.0f, L.radius - inset));
    bool target = s_dropTarget != DropState::None;
    const Color blocked(255, 232, 72, 72);
    Color border = !target || s_dropTarget == DropState::Ready ? accent : blocked;
    Pen pen(border, std::max(1.0f, Px(target ? 3.0f : 1.5f)));
    REAL dash[2] = {4, 3};
    if (!target) pen.SetDashPattern(dash, 2);
    g.DrawPath(&pen, &path);
    int edges = ResizableEdges();
    float len = Px(36), th = Px(5);
    float cx = L.panelX + L.panelW / 2, cy = L.panelY + L.panelH / 2;
    auto bar = [&](float x, float y, bool across) {
        FillRound(g, across ? RectF(x - len / 2, y - th / 2, len, th) : RectF(x - th / 2, y - len / 2, th, len), th / 2, accent);
    };
    if (edges & kResizeTop) bar(cx, r.Y, true);
    if (edges & kResizeBottom) bar(cx, r.Y + r.Height, true);
    if (edges & kResizeLeft) bar(r.X, cy, false);
    if (edges & kResizeRight) bar(r.X + r.Width, cy, false);
    // 能拖的模块：细虚线框；无法放下时，原栏的拖动框标红。
    bool busy = EditDragging();
    bool invalid = s_moveOut && (s_movePeer < 0 || s_panels[s_movePeer].v_s_dropTarget != DropState::Ready);
    for (int part = 0; part < kPartScaleEdge; ++part) {
        if (!EditPartShown(part)) continue;
        bool active = busy ? part == s_moveModule || part == s_scaleModule
                           : part == s_editHover || s_editHover == kPartHandle + part;
        Color c = part == s_moveModule && invalid ? blocked : accent;
        RectF m = EditPartRect(part);
        Tone tone(m);
        PointF shift = ModuleShift(part);  // 跟着模块画的地方走（在滑、在拖）
        m.Offset(shift.X, shift.Y);
        GraphicsPath mp;
        AddRoundRect(mp, m, std::min(PillRadius(), std::min(m.Width, m.Height) / 2));
        if (active) {
            SolidBrush fill(Color(50, c.GetR(), c.GetG(), c.GetB()));
            g.FillPath(&fill, &mp);
        }
        Pen mpen(active ? c : Colors().subtle, std::max(1.0f, Px(1)));
        if (!active) mpen.SetDashPattern(dash, 2);
        g.DrawPath(&mpen, &mp);
    }
    // 窗口格子之间的缝：鼠标在窗口那段上、正拖着缝时，每条缝里一根小竖条（竖排时是横条），指着、拖着的那根大一点
    if (s_gapDrag >= 0 || (!busy && s_hoverModule == kModWindows)) {
        bool v = Vertical();
        PointF shift = ModuleShift(kModWindows);
        float c = L.modC[kModWindows] + (v ? shift.X : shift.Y);
        for (int idx = s_first + 1; idx < s_first + s_visible && idx < ItemCount(); ++idx) {
            bool hot = idx == s_gapDrag || (s_gapDrag < 0 && s_editHover == kPartGap && idx == s_hoverGap);
            float length = L.wTile * (hot ? 0.5f : 0.34f), width = hot ? Px(4) : Px(3), at = GapCenter(idx);
            RectF gap = v ? RectF(c - length / 2, at - width / 2, length, width)
                          : RectF(at - width / 2, c - length / 2, width, length);
            FillRound(g, gap, width / 2, hot ? accent : Colors().subtle);
        }
    }
    // 自由布局里拖着模块：松开会落在哪（虚线框），对齐到的参考线
    if (FreeLayout() && s_moveModule != kPartNone && !s_moveOut) {
        Color soft(150, accent.GetR(), accent.GetG(), accent.GetB());
        if (s_moveLand.w > 0) {
            RectF land = FreeToActual(s_moveLand);
            GraphicsPath lp;
            AddRoundRect(lp, land, std::min(PillRadius(), std::min(land.Width, land.Height) / 2));
            SolidBrush fill(Color(36, accent.GetR(), accent.GetG(), accent.GetB()));
            g.FillPath(&fill, &lp);
            Pen lpen(soft, std::max(1.0f, Px(1.5f)));
            lpen.SetDashPattern(dash, 2);
            g.DrawPath(&lpen, &lp);
        }
        const ModuleSet& mods = Mods();
        float u = FreeUnit();
        Pen guide(soft, std::max(1.0f, Px(1)));
        if (s_guideX >= 0) {
            float x = L.freeX + s_guideX * u;
            g.DrawLine(&guide, x, L.freeY, x, L.freeY + mods.freeH * u);
        }
        if (s_guideY >= 0) {
            float y = L.freeY + s_guideY * u;
            g.DrawLine(&guide, L.freeX, y, L.freeX + mods.freeW * u, y);
        }
    }
    // 另一条上拖着模块过来：松开会放在哪
    for (const RectF& land : s_dropMarks) {
        if (land.Width <= 0 || land.Height <= 0) continue;
        GraphicsPath lp;
        AddRoundRect(lp, land, std::min(PillRadius(), std::min(land.Width, land.Height) / 2));
        SolidBrush fill(Color(60, accent.GetR(), accent.GetG(), accent.GetB()));
        g.FillPath(&fill, &lp);
        Pen lpen(accent, std::max(1.0f, Px(1.5f)));
        lpen.SetDashPattern(dash, 2);
        g.DrawPath(&lpen, &lp);
    }
    // 改大小的圆点：在鼠标下的模块（窗口格子那一段也算）、正在改的模块的角上，鼠标指着、拖着时大一圈
    int handle = s_scaleModule >= 0 ? s_scaleModule : busy ? -1 : s_hoverModule;
    if (handle >= 0 && EditPartShown(handle)) {
        PointF h = HandlePoint(handle);
        bool hot = s_scaleModule == handle || s_editHover == kPartHandle + handle;
        float radius = hot ? Px(6.5f) : Px(5);
        SolidBrush shadow(Color(60, 0, 0, 0));
        g.FillEllipse(&shadow, h.X - radius, h.Y - radius + Px(1), 2 * radius, 2 * radius);
        SolidBrush fill(accent);
        g.FillEllipse(&fill, h.X - radius, h.Y - radius, 2 * radius, 2 * radius);
        Pen rim(Color(255, 255, 255, 255), std::max(1.0f, Px(1.5f)));
        g.DrawEllipse(&rim, h.X - radius, h.Y - radius, 2 * radius, 2 * radius);
    }
}

HWND CycleWindow(const std::vector<HWND>& windows, HWND current, int steps) {
    const int count = static_cast<int>(windows.size());
    if (count < 2 || !steps) return nullptr;
    const auto found = std::find(windows.begin(), windows.end(), current);
    int index = found == windows.end() ? (steps > 0 ? -1 : 0) : static_cast<int>(found - windows.begin());
    return windows[(index + steps % count + count) % count];
}

bool SwitchByWheel(int hit, int steps) {
    if (!s_open || s_preview || s_startMode || hit <= 0 || hit > ItemCount() || !s_items[hit - 1].hwnd) return false;
    const Tile& item = s_items[hit - 1];
    std::vector<HWND> windows = LiveStackWindows(item);
    HWND current = item.active ? item.hwnd : nullptr;
    if (!g_settings.groupWindows && !item.appKey.empty()) {
        windows.clear();
        for (const Tile& t : s_items) {
            if (t.appKey != item.appKey || !t.hwnd || !IsWindow(t.hwnd)) continue;
            windows.push_back(t.hwnd);
            if (t.active) current = t.hwnd;
        }
        if (!current) current = item.hwnd;
    }
    HWND target = CycleWindow(windows, current, steps);
    if (!target) return false;
    ActivateWindow(target, false);
    return true;
}

LRESULT PanelProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (s_hoverOpen && (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN || msg == WM_KEYDOWN))
        EndHoverOpen();
    switch (msg) {
        case WM_NCHITTEST:
            if (s_preview) return HTTRANSPARENT;  // 预览时鼠标穿过去，还是在设置窗口上拖滑块
            break;

        case WM_SETCURSOR:
            if (s_iconPress.phase == IconPressPhase::Dragging) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
                return TRUE;
            }
            if (LOWORD(lParam) == HTCLIENT) {
                POINT pt{};
                if (!GetCursorPos(&pt) || !ScreenToClient(hwnd, &pt)) break;
                if (s_scaleModule >= 0 || HandleAt(pt.x, pt.y) >= 0) {  // 改模块大小的圆点：沿着对角线拖
                    bool nwse = Vertical() && s_edge == kEdgeLeft;
                    SetCursor(LoadCursorW(nullptr, nwse ? IDC_SIZENWSE : IDC_SIZENESW));
                    return TRUE;
                }
                if (int edges = ResizeEdgeAt(pt.x, pt.y)) {
                    SetCursor(LoadCursorW(nullptr, ResizeCursor(edges)));
                    return TRUE;
                }
                if (s_gapDrag >= 0 || GapAt(pt.x, pt.y) >= 0) {  // 格子之间的缝：沿着排列方向拖
                    SetCursor(LoadCursorW(nullptr, Vertical() ? IDC_SIZENS : IDC_SIZEWE));
                    return TRUE;
                }
                if (s_editing && EditPartAt(pt.x, pt.y) != kPartNone) {
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
                    return TRUE;
                }
            }
            break;

        case WM_MOUSEACTIVATE: {
            if (s_preview) return MA_NOACTIVATEANDEAT;  // 预览时点到它也不抢前台
            const HWND foreground = GetForegroundWindow();
            if (s_open && s_monitor && IsFullscreenApp(foreground) &&
                MonitorFromWindow(foreground, MONITOR_DEFAULTTONULL) != s_monitor) {
                NotePanel(L"副屏点击，保留全屏应用焦点");
                return MA_NOACTIVATE;  // 消息仍交给控件，需要切换程序的操作自行处理
            }
            break;
        }

        case WM_ACTIVATE: {
            const WORD activation = LOWORD(wParam);
            if (activation == WA_INACTIVE && s_iconPress.index >= 0) {
                EndIconPress(true);
                Redraw();
            }
            const int other = PanelOf(reinterpret_cast<HWND>(lParam));
            const bool peer = other >= 0 && PeerOpen(other);
            if (s_open && !s_preview) {
                if (activation != WA_INACTIVE) NotePanel(peer ? L"从同组栏获得焦点" : L"获得焦点");
                else if (peer) NotePanel(L"焦点转到同组栏");
                else if (s_trayMode) NotePanel(L"焦点交给托盘菜单");
                else if (s_startMode) NotePanel(L"焦点交给开始菜单");
                else NotePanel(L"焦点离开到外部");
            }
            if (peer && activation == WA_INACTIVE) {
                s_keyNav = false;
                HideThumb();
                return 0;
            }
            if (s_open && !s_preview && activation != WA_INACTIVE && (peer || s_hoverOpen)) {
                // 碰边弹出时也可以先拿到焦点，实际点击后才停止监听鼠标移开。
                if (activation == WA_CLICKACTIVE && s_hoverOpen) EndHoverOpen();
                SetFocus(hwnd);
                return 0;
            }
            if (s_open && s_trayMode) {
                // 右键了托盘图标：系统托盘、程序的菜单拿走前台时不收起，WatchTrayMenu 等菜单关了再看。
                // 又回到迷你任务栏上（点了它）就接着当平常的用
                if (activation != WA_INACTIVE && !Tray_Busy()) {
                    EndTrayMode();
                    SetFocus(hwnd);
                    Redraw();
                }
                return 0;
            }
            if (s_open && s_startMode) {
                // 开始菜单拿走了前台：看着它，它关了再收起
                if (activation == WA_INACTIVE) {
                    HWND to = reinterpret_cast<HWND>(lParam);
                    if (IsStartUi(to)) NoteStartSeen(to);
                    return 0;
                }
                if (!s_startSeen) return 0;
                if (activation == WA_CLICKACTIVE || MouseButtonDown()) {
                    // 开始菜单开着时点了迷你任务栏：开始菜单自己关了，接着当平常的迷你任务栏用
                    s_startClosedAt = NowMs();
                    EndStartMode();
                    SetFocus(hwnd);
                } else {
                    StartClosed(hwnd);  // 开始菜单关了，前台退回到迷你任务栏上
                }
                return 0;
            }
            if (activation == WA_INACTIVE && s_open) {
                HWND to = reinterpret_cast<HWND>(lParam);
                if (!to) to = GetForegroundWindow();
                // 刚弹出就失去前台，又没按着鼠标键（不是用户点了别处）：点别处收起后再弹出或碰边刚弹出时，
                // 前台可能马上又被刚才点过的窗口拿回去，看起来就像没反应或闪退。抢回来一次
                if (!s_refocused && NowMs() - s_shownAt < kRefocusMs && !MouseButtonDown()) {
                    s_refocused = true;
                    Log(L"迷你任务栏刚弹出就失去前台（换成 %ls %ls），抢回来", GetClassNameStr(to).c_str(),
                        GetProcessPath(to).c_str());
                    if (SetTimer(hwnd, kTimerRefocus, kRefocusDelayMs, nullptr)) return 0;
                }
                if (s_hoverOpen) {
                    s_hideAlone = true;
                    HideOne(L"碰边栏失去焦点，收起");
                    return 0;
                }
                Popup_Hide(L"失去焦点，收起");
            }
            return 0;
        }

        case WM_APP_FRAME:
            s_framePosted = false;
            Frame();
            return 0;

        case WM_APP_SHOT:
            OnShot();
            return 0;

        case WM_APP_THUMB:
            if (!ThumbAllowed() || !Thumb_IsShown(hwnd)) return 0;
            switch (static_cast<ThumbEvent>(wParam)) {
                case ThumbEvent::Enter:
                    s_hover = -1;
                    s_keyNav = false;
                    KillTimer(hwnd, kTimerThumb);
                    break;
                case ThumbEvent::Leave:
                    if (ThumbIndex() < 0) SetTimer(hwnd, kTimerThumb, kThumbHideMs, nullptr);
                    break;
                case ThumbEvent::Activate:
                case ThumbEvent::Close: {
                    HWND source = reinterpret_cast<HWND>(lParam);
                    if (!source || std::none_of(s_items.begin(), s_items.end(), [source](const Tile& tile) {
                            return tile.ContainsWindow(source);
                        })) break;
                    if (static_cast<ThumbEvent>(wParam) == ThumbEvent::Close) CloseWindows({source});
                    else if (IsWindow(source)) {
                        NotePanel(L"使用缩略图切换窗口");
                        ActivateWindow(source, false);
                    }
                    break;
                }
            }
            return 0;

        case WM_TIMER:
            if (wParam == kTimerClock) {
                if (hwnd == s_statusTimerWindow) PollPanelStatus();
            } else if (wParam == kTimerIme) {
                KillTimer(hwnd, kTimerIme);
                RefreshOpenImeIndicators();
            } else if (wParam == kTimerRefocus) {
                KillTimer(hwnd, kTimerRefocus);
                const HWND fg = GetForegroundWindow();
                if (s_open && s_refocused && fg != hwnd && !s_trayMode && !s_startMode && !s_menuOpen) {
                    const int peer = PanelOf(fg);
                    if (peer >= 0 && PeerOpen(peer)) return 0;
                    auto dismiss = [&](const wchar_t* reason) {
                        if (s_hoverOpen) {
                            s_hideAlone = true;
                            HideOne(reason);
                        } else {
                            Popup_Hide(reason);
                        }
                    };
                    if (IsFullscreenApp(fg)) {
                        dismiss(L"前台是全屏应用，收起");
                        return 0;
                    }
                    if (!SetForegroundWindow(hwnd)) ForceForeground(hwnd);
                    if (GetForegroundWindow() == hwnd) {
                        SetFocus(hwnd);
                    } else {
                        Log(L"迷你任务栏没抢回前台，收起");
                        dismiss(L"恢复焦点失败，收起");
                    }
                }
            } else if (wParam == kTimerPreview) {
                KillTimer(hwnd, kTimerPreview);
                if (s_preview) Popup_Hide();
            } else if (wParam == kTimerMediaClose) {
                SetMediaOpen(false);
            } else if (wParam == kTimerLive) {
                LiveTick();
            } else if (wParam == kTimerThumb) {
                KillTimer(hwnd, kTimerThumb);
                if (ThumbIndex() > 0) {
                    ShowThumbNow();
                } else {
                    POINT screen{};
                    if (!ThumbAllowed() || !GetCursorPos(&screen) || !Thumb_ContainsPoint(hwnd, screen)) HideThumb();
                }
            } else if (wParam == kTimerStart) {
                WatchStart();
            } else if (wParam == kTimerTrayMenu) {
                WatchTrayMenu();
            } else if (wParam == kTimerTray) {
                const auto& rules = g_settings.extra.rules;
                if (AnyModuleSet(&ModuleSet::tray) ||
                    std::any_of(rules.begin(), rules.end(), [](const auto& rule) { return rule.notify; }))
                    Tray_Request(true);
            } else if (wParam == kTimerEdge) {
                WatchEdge();
            } else if (wParam == kTimerHoverLeave) {
                WatchHoverLeave();
            }
            return 0;

        case WM_APP_APPS:
            RefreshSearchResults();
            return 0;

        case WM_APP_MEDIA:
            if (s_open && s_showMedia) {
                MediaInfo fresh = Media_Get();
                if (!(fresh == s_media)) {
                    s_media = std::move(fresh);
                    Redraw();
                }
            }
            return 0;

        case WM_APP_RADIOS:
            if (s_open) {
                s_radioFailed |= static_cast<int>(wParam);
                for (int i = 0; i < kRadioCount; ++i) s_radio[i] = Radios_Get(i);
                Redraw();
            }
            return 0;

        case WM_APP_BRIGHTNESS: {
            const auto result = Brightness_Result(wParam);
            if (result && reinterpret_cast<HMONITOR>(lParam) == s_monitor && s_drag != kBrightTrack &&
                !(s_brightnessEdited && *result >= 0)) {
                const int value = *result;
                s_brightness = value < 0 ? -1 : std::min(value, 100);
                if (value >= 0) RememberBrightness(s_monitor, s_brightness);
                else
                    s_knownBrightness.erase(std::remove_if(s_knownBrightness.begin(), s_knownBrightness.end(),
                                                           [](const auto& k) { return k.first == s_monitor; }),
                                            s_knownBrightness.end());
                Redraw();
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
            if (s_iconPress.index >= 0) {
                POINT pt{x, y};
                if (!(wParam & MK_LBUTTON)) {
                    EndIconPress(true);
                    Redraw();
                } else if (ClientToScreen(hwnd, &pt)) {
                    bool changed = TrackIconPress(pt, {x, y}, static_cast<DWORD>(GetMessageTime()), (wParam & MK_SHIFT) != 0);
                    if (s_iconPress.phase == IconPressPhase::Dragging) SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
                    if (changed) Redraw();
                }
                return 0;
            }
            if (EditDragging()) {
                // 窗口跟着大小、位置挪了，按屏幕坐标算
                DWORD pos = GetMessagePos();
                POINT screen = {GET_X_LPARAM(pos), GET_Y_LPARAM(pos)};
                if (s_resize) DragResize(screen);
                else if (s_movePanel) DragPanel(screen);
                else if (s_scaleModule >= 0) DragScale(screen);
                else if (s_gapDrag >= 0) DragGap(screen);
                else DragModule(screen);
                return 0;
            }
            if (s_editing) {  // 编辑模式里不选格子，只看鼠标下是什么能拖的
                int part = EditPartAt(x, y), module = EditModuleAt(x, y, part), gap = part == kPartGap ? GapAt(x, y) : -1;
                if (module != s_wheelScaled) s_wheelScaled = -1;
                if (gap != s_hoverGap) s_wheelGap = false;
                if (part != kPartPanel) s_wheelPanel = false;
                if (part != s_editHover || module != s_hoverModule) s_editNote.clear();
                if (part != s_editHover || module != s_hoverModule || gap != s_hoverGap) {
                    s_editHover = part;
                    s_hoverModule = module;
                    s_hoverGap = gap;
                    Redraw();
                }
                TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                return 0;
            }
            if (s_drag != kNone) {
                if (GetCapture() == hwnd) SetSliderAt(SliderOf(s_drag), x, y);
                else EndSliderDrag(true);
                return 0;
            }
            // 正在用键盘选时，位置没变的是系统补发的（比如缩略图窗口出现了、面板重新居中），不是用户在动鼠标：
            // 别打乱键盘选中的项。按屏幕坐标比，面板自己挪了位置时光标没动也算没变。
            // 不是键盘选的时候照常处理：关掉一个窗口、面板重新居中以后，悬停的格子要跟着光标下面的格子走
            POINT screen = {x, y};
            ClientToScreen(hwnd, &screen);
            if (s_keyNav && screen.x == s_lastMouse.x && screen.y == s_lastMouse.y) return 0;
            s_lastMouse = screen;
            s_keyNav = false;
            int hit = HitTest(x, y);
            int control = hit < 0 ? ControlAt(x, y) : kNone;
            int radio = hit < 0 && control == kNone ? RadioAt(x, y) : -1;
            int extra = hit < 0 && control == kNone && radio < 0 ? ExtraAt(x, y) : kExtraNone;
            bool free = hit < 0 && control == kNone && radio < 0 && extra == kExtraNone;
            int tray = free ? TrayAt(x, y) : -1;
            bool overTray = free && OverTray(x, y);
            MediaHover(IsMediaPart(extra));
            if (hit != s_hover || control != s_hoverControl || radio != s_hoverRadio || extra != s_hoverExtra ||
                tray != s_hoverTray || overTray != s_overTray) {
                if (radio != s_hoverRadio && s_hoverRadio >= 0) s_radioFailed &= ~(1 << s_radioIds[s_hoverRadio]);
                s_hover = hit;
                s_hoverControl = control;
                s_hoverRadio = radio;
                s_hoverExtra = extra;
                s_hoverTray = tray;
                s_overTray = overTray;
                if (hit >= 0) s_sel = hit;
                Redraw();
            }
            TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
            return 0;
        }

        case WM_MOUSELEAVE:
            if (s_iconPress.index >= 0) return 0;
            s_lastMouse = {INT_MIN, INT_MIN};  // 回来时哪怕在同一个位置也要重新算
            s_editHover = kPartNone;
            s_hoverModule = s_wheelScaled = s_hoverGap = -1;
            s_wheelGap = s_wheelPanel = false;
            s_editNote.clear();
            s_hover = -1;
            s_hoverControl = kNone;
            s_hoverRadio = -1;
            s_radioFailed = 0;
            s_hoverExtra = kExtraNone;
            s_hoverTray = -1;
            s_overTray = false;
            MediaHover(false);
            Redraw();
            return 0;

        case WM_LBUTTONDOWN: {
            s_ignoreLeftUp = false;
            int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
            if (s_editing) {  // 编辑模式里只能拖边、拖模块、挪面板
                if (s_anim == Anim::None && BeginEditAction()) {
                    EditMouseDown(x, y);
                    if (!EditDragging()) EndEditAction(true);  // 双击恢复或点到了空处
                }
                return 0;
            }
            int control = ControlAt(x, y);
            if ((control == kVolumeTrack || control == kBrightTrack) && SliderEnabled(SliderOf(control))) {
                s_drag = control;
                SetCapture(hwnd);
                if (GetCapture() == hwnd && s_drag == control) SetSliderAt(SliderOf(control), x, y);
                else EndSliderDrag(true);
            } else if (s_open && !s_preview) {
                const int hit = HitTest(x, y);
                const Tile* tile = hit > 0 && (!s_startMode || !s_filter.empty()) ? &s_items[hit - 1] : nullptr;
                if (tile && !tile->hwnd && tile->launch.empty()) return 0;
                const int index = tile ? hit - 1 : TrayFlipping() ? -1 : TrayPressAt(x, y);
                POINT pt{x, y};
                if (index >= 0 && ClientToScreen(hwnd, &pt)) {
                    const int distance = std::max(4, static_cast<int>(std::lround(Px(6))));
                    s_iconPress = {index, pt, static_cast<DWORD>(GetMessageTime()), distance};
                    if (tile) {
                        s_iconPress.window = tile->hwnd;
                        if (!tile->hwnd) s_iconPress.launch = tile->launch;
                    }
                    s_hover = tile ? hit : -1;
                    s_hoverControl = kNone;
                    s_hoverRadio = -1;
                    s_hoverExtra = kExtraNone;
                    s_hoverTray = tile ? -1 : index;
                    s_overTray = !tile;
                    s_keyNav = false;
                    SetCapture(hwnd);
                    if (GetCapture() != hwnd) EndIconPress(true);
                    HideThumb();
                    Redraw();
                }
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            if (std::exchange(s_ignoreLeftUp, false)) return 0;
            if (s_iconPress.index >= 0) {
                ReleaseIconPress({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}, static_cast<DWORD>(GetMessageTime()),
                                 (wParam & MK_SHIFT) != 0);
                return 0;
            }
            if (s_editing) {
                DWORD pos = GetMessagePos();
                POINT screen = {GET_X_LPARAM(pos), GET_Y_LPARAM(pos)};
                bool keep = true;
                if (s_resize) EndResize();
                else if (s_movePanel) EndPanelMove();
                else if (s_scaleModule >= 0) EndScaleDrag();
                else if (s_gapDrag >= 0) EndGapDrag();
                else if (s_moveModule != kPartNone) {
                    if (s_moveCur.x != screen.x || s_moveCur.y != screen.y) DragModule(screen);
                    keep = EndModuleDrag();
                }
                EndEditAction(keep);
                ScreenToClient(hwnd, &screen);
                s_editHover = EditPartAt(screen.x, screen.y);
                s_hoverModule = EditModuleAt(screen.x, screen.y, s_editHover);
                s_hoverGap = GapAt(screen.x, screen.y);
                Redraw();
                return 0;
            }
            if (s_drag != kNone) {
                EndSliderDrag(false);
                Redraw();
                return 0;
            }
            int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
            int control = ControlAt(x, y);
            if (control == kVolumeIcon && s_hasVolume) {
                s_muted = !s_muted;
                Volume_SetMute(s_muted);
                Redraw();
                return 0;
            }
            if (int radio = RadioAt(x, y); radio >= 0) {
                ToggleRadio(radio);
                return 0;
            }
            if (int extra = ExtraAt(x, y); extra != kExtraNone) {
                ClickExtra(extra);
                return 0;
            }
            int hit = HitTest(x, y);
            if (hit > 0 && (!s_startMode || !s_filter.empty())) return 0;  // 普通格子只由 ReleaseIconPress 激活
            if (hit >= 0) ActivateIndex(hit, (wParam & MK_SHIFT) != 0, true);
            else if (s_open && !s_preview && control == kNone && TrayAt(x, y) < 0) Popup_Hide(L"点击栏内空白，收起");
            return 0;
        }

        case WM_CAPTURECHANGED:
            if (s_iconPress.index >= 0 && reinterpret_cast<HWND>(lParam) != hwnd) {
                EndIconPress(true);
                Redraw();
            }
            if (EditDragging() && reinterpret_cast<HWND>(lParam) != hwnd) CancelEditDrag();
            if (s_drag != kNone && reinterpret_cast<HWND>(lParam) != hwnd) {
                EndSliderDrag(true);
                Redraw();
            }
            return 0;

        case WM_CANCELMODE:
            if (s_drag != kNone) {
                EndSliderDrag(true);
                Redraw();
            }
            if (s_iconPress.index >= 0) {
                EndIconPress(true);
                Redraw();
            }
            if (EditDragging()) CancelEditDrag();
            break;

        case WM_MBUTTONUP:
            if (s_editing || s_iconPress.index >= 0) return 0;
            CloseItem(HitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)));
            return 0;

        case WM_RBUTTONUP: {
            if (s_iconPress.index >= 0) return 0;
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (s_editing) {
                if (!EditDragging()) ShowEditMenu(pt);
                return 0;
            }
            int hit = HitTest(pt.x, pt.y);
            int control = hit < 0 ? ControlAt(pt.x, pt.y) : kNone;
            if (hit >= 0) ShowItemMenu(hit, pt);
            else if (control == kVolumeIcon || control == kVolumeTrack) ShowAudioMenu();
            else if (int radio = RadioAt(pt.x, pt.y); radio >= 0) OpenRadioPanel(radio);
            else ActivateTray(TrayAt(pt.x, pt.y), true);
            return 0;  // 不交给 DefWindowProc，免得它再发一次 WM_CONTEXTMENU
        }

        case WM_CONTEXTMENU:
            // 鼠标右键在上面处理了；这里是菜单键（DefWindowProc 在它松开时发来，坐标是 -1, -1）
            if (GET_X_LPARAM(lParam) == -1 && GET_Y_LPARAM(lParam) == -1 && s_open && !s_editing) ShowSelectedMenu();
            return 0;

        case WM_SYSKEYDOWN:
            // Shift+F10 和菜单键一样（F10 是系统键，不走 WM_KEYDOWN）。自己处理掉，不让 DefWindowProc 再发 WM_CONTEXTMENU、
            // 松开 F10 时进菜单模式
            if (wParam == VK_F10 && (GetKeyState(VK_SHIFT) & 0x8000)) {
                if (s_open && !s_editing) ShowSelectedMenu();
                return 0;
            }
            break;

        case WM_MOUSEWHEEL: {
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};  // 滚轮消息给的是屏幕坐标
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (s_iconPress.index >= 0) {
                if (s_iconPress.phase != IconPressPhase::Dragging) return 0;
                s_wheelRest += delta;
                const int steps = -s_wheelRest / WHEEL_DELTA;
                s_wheelRest %= WHEEL_DELTA;
                if (!steps) return 0;
                if (s_iconPress.window) {
                    s_first = std::clamp(s_first + steps, 0, std::max(0, ItemCount() - s_visible));
                    s_hover = -1;
                    Redraw();
                } else if (TrayScrolls()) FlipTray(steps);
                return 0;
            }
            if (s_editing) {
                EditWheel(pt, delta, (GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL) != 0);
                return 0;
            }
            // 关闭 Windows 的非活动窗口滚动时，缩略图上的滚轮消息也会发到有焦点的面板。
            if (Thumb_ContainsPoint(hwnd, pt)) {
                Thumb_Scroll(hwnd, delta);
                return 0;
            }
            ScreenToClient(hwnd, &pt);
            int control = ControlAt(pt.x, pt.y);
            s_wheelRest += delta;
            int up = s_wheelRest / WHEEL_DELTA;
            s_wheelRest -= up * WHEEL_DELTA;
            if (up == 0) return 0;
            if (control != kNone) {
                NudgeSlider(SliderOf(control), up);
            } else if (OverTray(pt.x, pt.y) && TrayScrolls()) {
                FlipTray(-up);  // 往下滚是下一页（往后滚）
            } else if (SwitchByWheel(HitTest(pt.x, pt.y), -up)) {
                return 0;
            } else if (ItemCount() > s_visible) {
                s_first = std::max(0, std::min(s_first - up, ItemCount() - s_visible));
                // 格子在鼠标下面挪了：重新看鼠标下是哪个，缩略图也按新位置摆
                s_hover = HitTest(pt.x, pt.y);
                if (s_hover >= 0) {
                    s_sel = s_hover;
                    s_keyNav = false;
                }
                s_thumbIdx = -1;
                Redraw();
            }
            return 0;
        }

        case WM_KEYDOWN: {
            if (!s_open || s_preview) return 0;
            // 短按 Win 弹出、开始菜单还没出来：回车、空格是要给开始菜单的（在 WM_CHAR 里记下），别打开或最小化选中的窗口
            if (s_compact && !s_startSeen && (s_startPending || s_startMode) && (wParam == VK_RETURN || wParam == VK_SPACE))
                return 0;
            // 忽略长按的重复消息，避免 Esc 取消拖动后又取消会话。
            if ((lParam & (1L << 30)) && (wParam == VK_F2 || wParam == VK_RETURN || wParam == VK_ESCAPE)) return 0;
            if (wParam == VK_F2) {
                if (s_editing) FinishEditing(true);
                else StartEditing();
                return 0;
            }
            if (s_editing) {
                if (wParam == VK_RETURN) FinishEditing(true);
                else if (wParam == VK_ESCAPE) {
                    if (s_editSession->beforeAction) CancelEditDrag();
                    else FinishEditing(false);
                } else if (wParam == 'Z' && (GetKeyState(VK_CONTROL) & 0x8000)) {
                    UndoEdit();
                }
                return 0;
            }
            const bool undoTray = wParam == 'Z' && (GetKeyState(VK_CONTROL) & 0x8000) &&
                                  !((GetKeyState(VK_SHIFT) | GetKeyState(VK_MENU)) & 0x8000);
            if (s_iconPress.index >= 0) {
                if (wParam == VK_ESCAPE || undoTray) {
                    EndIconPress(true);
                    Redraw();
                }
                return 0;
            }
            if (undoTray && s_open && !s_preview) {
                if (!(lParam & (1L << 30))) {
                    if (auto restored = Tray_UndoHide()) {
                        TrayDrag_End(false);
                        RefreshTrayPanels(&*restored);
                    }
                }
                return 0;
            }
            switch (wParam) {
                case VK_LEFT:
                    if (!FlipTrayUnderMouse(-1)) MoveSelection(-1);
                    break;
                case VK_RIGHT:
                    if (!FlipTrayUnderMouse(1)) MoveSelection(1);
                    break;
                case VK_UP:  // 竖排时上下键选
                    if (Vertical()) MoveSelection(-1);
                    break;
                case VK_DOWN:
                    if (Vertical()) MoveSelection(1);
                    break;
                case VK_TAB: MoveSelection((GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1); break;
                case VK_HOME: MoveSelection(StartShown() ? -s_sel : 1 - std::max(s_sel, 1)); break;  // 开始按钮在另一条上：第一个格子
                case VK_END: MoveSelection(ItemCount() - s_sel); break;
                case VK_SPACE:
                    if (!s_filter.empty()) break;  // 打字筛选时空格是要打的字，交给 WM_CHAR
                    [[fallthrough]];
                case VK_RETURN:
                    if (!s_filter.empty() && s_items.empty()) break;  // 没有匹配的
                    ActivateIndex(s_sel, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
                    break;
                case VK_DELETE:
                    if (s_sel > 0 && s_sel <= ItemCount() && s_items[s_sel - 1].hwnd) CloseItem(s_sel);
                    break;
                case VK_ESCAPE:
                    if (!s_filter.empty()) {  // 先清掉打的字
                        s_filter.clear();
                        ApplyFilter();
                        break;
                    }
                    // 先收起再把焦点交还给原来的窗口，随后的失活消息就不会当成“刚弹出就失去前台”
                    Popup_Hide(L"按 Esc 收起");
                    if (s_prevForeground && IsWindow(s_prevForeground)) ForceForeground(s_prevForeground);
                    break;
            }
            return 0;
        }

        case WM_CHAR: {
            if (!s_open || s_preview || s_editing || s_iconPress.index >= 0) return 0;
            if (!WindowsShown()) return 0;  // 窗口格子放到了另一条上：这一条不打字筛选
            wchar_t ch = static_cast<wchar_t>(wParam);
            if (s_compact) {  // 开始菜单模式没有显示打的字的地方：开始菜单还没出来就先记下，出来以后补发给它
                if (!s_startSeen && (s_startPending || s_startMode) && (ch >= 0x20 || ch == L'\r')) {
                    s_startTyped += ch;
                    if (s_startPending) BeginStart();  // 打字了就不等动画，马上打开开始菜单
                }
                return 0;
            }
            if (ch == L'\b') {
                if (s_filter.empty()) return 0;
                s_filter.pop_back();
                if (!s_filter.empty() && IS_HIGH_SURROGATE(s_filter.back())) s_filter.pop_back();
            } else if (ch == 0x7F) {  // Ctrl+Backspace：全删掉
                if (s_filter.empty()) return 0;
                s_filter.clear();
            } else if (ch >= 0x20 && !(ch == L' ' && s_filter.empty())) {
                s_filter += ch;
            } else {
                return 0;  // 回车、Esc、Tab 之类在 WM_KEYDOWN 里处理了
            }
            if (s_hoverOpen) EndHoverOpen();
            ApplyFilter();
            return 0;
        }

        case WM_SETFOCUS:
        case WM_INPUTLANGCHANGE:
        case WM_IME_SETCONTEXT:
            QueueImeRefresh();
            break;

        case WM_IME_NOTIFY:
            if (wParam == IMN_SETCONVERSIONMODE || wParam == IMN_SETOPENSTATUS) QueueImeRefresh();
            break;

        case WM_KEYUP:
            if (wParam == VK_SHIFT || wParam == VK_LSHIFT || wParam == VK_RSHIFT) QueueImeRefresh();
            break;

        case WM_SETTINGCHANGE:
            if (lParam) {
                const auto* area = reinterpret_cast<const wchar_t*>(lParam);
                if (wcscmp(area, L"ImmersiveColorSet") == 0) RefreshPanelTheme();
                else if (wcscmp(area, L"intl") == 0 && s_open && Mods().clock) {
                    ScaleRelayout();
                    RequestFrame();
                }
            }
            break;

        case WM_TIMECHANGE:
            if (s_open && Mods().clock) {
                ScaleRelayout();
                RequestFrame();
            }
            break;

        case WM_THEMECHANGED:
        case WM_SYSCOLORCHANGE:
        case WM_DWMCOLORIZATIONCOLORCHANGED:
            RefreshPanelTheme();
            break;

        case WM_DPICHANGED:
            if (s_open) {
                // 使用面板所在屏幕的边缘布局，避免动画跨屏时套用系统建议的位置。
                s_dpiPending = true;
                RequestFrame();
            }
            return 0;

        case WM_CLOSE:
            Popup_Hide();
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// 两个窗口共用的窗口过程：先换上消息对应的那一条。后台读完的结果（应用列表、媒体、Wi-Fi 蓝牙、亮度）只通知了
// 其中一个窗口，另一条也要，转给它
bool s_forwarding = false;

LRESULT CALLBACK PopupProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    LRESULT result;
    {
        int panel = PanelOf(hwnd);
        InPanel in(panel >= 0 ? panel : s_cur);
        result = PanelProc(hwnd, msg, wParam, lParam);
    }
    bool broadcast = msg == WM_APP_APPS || msg == WM_APP_MEDIA || msg == WM_APP_RADIOS || msg == WM_APP_BRIGHTNESS;
    if (broadcast && !s_forwarding && PanelOf(hwnd) >= 0) {
        s_forwarding = true;
        for (HWND other : s_panelHwnd)
            if (other && other != hwnd) SendMessageW(other, msg, msg == WM_APP_RADIOS ? 0 : wParam, lParam);
        s_forwarding = false;
    }
    return result;
}

std::wstring WindowAppKey(const WindowEntry& window, const PinnedApp* pin) {
    if (!window.aumid.empty()) return L"id:" + window.aumid;
    if (pin && !pin->aumid.empty()) return L"id:" + pin->aumid;
    // ApplicationFrameHost 是多个应用共用的宿主。取不到应用 ID 时，各窗口单独显示。
    if (window.exePath.empty() || NormalizeExeName(window.exePath) == L"applicationframehost.exe") return {};
    return L"exe:" + window.exePath;
}

// 固定应用打开后，窗口和其他打开的窗口一起按原先的窗口顺序排。
std::vector<Tile> BuildTiles(const std::vector<WindowEntry>& windows, const std::vector<PinnedApp>& pins) {
    std::vector<Tile> tiles;
    tiles.reserve(pins.size() + windows.size());
    std::vector<int> pinForWindow(windows.size(), -1);
    for (size_t p = 0; p < pins.size(); ++p) {
        const PinnedApp& pin = pins[p];
        int order = static_cast<int>(p);
        bool running = false;
        for (size_t i = 0; i < windows.size(); ++i) {
            if (pinForWindow[i] >= 0 || !PinMatchesWindow(pin, windows[i])) continue;
            pinForWindow[i] = order;
            running = true;
        }
        if (!running) {
            tiles.push_back({pin.name, pin.icon, nullptr, false, pin.launch, pin.name, pin.icon, {}, order});
            Tile& tile = tiles.back();
            if (!pin.aumid.empty()) tile.appKey = L"id:" + pin.aumid;
            tile.search = TileSearch(tile, NormalizeExeName(pin.launch));
        }
    }
    for (size_t i = 0; i < windows.size(); ++i) {
        const WindowEntry& w = windows[i];
        int order = pinForWindow[i];
        if (order < 0) {
            tiles.push_back({w.title, w.icon, w.hwnd, w.active, {}, {}, nullptr});
        } else {
            const PinnedApp& pin = pins[order];
            tiles.push_back({w.title, w.icon ? w.icon : pin.icon, w.hwnd, w.active, pin.launch, pin.name, pin.icon, {}, order});
        }
        Tile& tile = tiles.back();
        tile.appKey = WindowAppKey(w, order < 0 ? nullptr : &pins[order]);
        tile.search = TileSearch(tile, NormalizeExeName(w.exePath));
        if (w.titleIndex && w.title.find(L'\n') == w.title.npos) tile.searchIndex.push_back(*w.titleIndex);
    }
    return tiles;
}

std::vector<Tile> BuildTiles(const std::vector<WindowEntry>& windows) {
    return BuildTiles(windows, g_settings.showPinnedApps ? LoadPinnedApps(IconPx()) : std::vector<PinnedApp>{});
}

}  // namespace

void Popup_Init() {
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = PopupProc;
    wc.hInstance = g_instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);
    InitPanelStates();
    for (int panel = kPopupPanelCount - 1; panel >= 0; --panel) {  // 最后停在主的那条上
        Use(panel);
        s_hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kClassName, L"TaskbarPopup", WS_POPUP,
                                 0, 0, 0, 0, nullptr, nullptr, g_instance, nullptr);
        s_panelHwnd[panel] = s_hwnd;
        if (s_hwnd) {
            // 动画自己画；系统的淡入淡出会和它叠在一起，收起后马上截背景时还会截到残影
            BOOL disable = TRUE;
            DwmSetWindowAttribute(s_hwnd, DWMWA_TRANSITIONS_FORCEDISABLED, &disable, sizeof(disable));
        }
    }

    for (const wchar_t* name : {L"Microsoft YaHei UI", L"Segoe UI"}) {
        s_fontFamily = std::make_unique<FontFamily>(name);
        if (s_fontFamily->GetLastStatus() == Ok && s_fontFamily->IsAvailable()) break;
        s_fontFamily.reset();
    }
    if (!s_fontFamily) s_fontFamily.reset(FontFamily::GenericSansSerif()->Clone());

    // 托盘图标在后台读，之后每隔一会儿再读一遍
    if (AnyModuleSet(&ModuleSet::tray)) Tray_Refresh();
    // Wi-Fi 和蓝牙也先读一遍：第一次弹出时就知道这台电脑上有没有
    if (AnyModuleSet(&ModuleSet::radios) && s_hwnd) Radios_Query(s_hwnd);
    if (s_hwnd) SetTimer(s_hwnd, kTimerTray, kTrayRefreshMs, nullptr);

    // 提前读一遍固定的应用和图标，第一次弹出时就不卡
    if (g_settings.showPinnedApps) {
        POINT origin = {0, 0};
        s_look = LookFromSettings();
        s_scale = PopupScale(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY));
        LoadPinnedApps(IconPx());
    }
}

void Popup_Destroy() {
    Hook_WatchPopupClicks(false);
    DiagnosticPopupState(false);
    StopStatusTimer();
    s_editSession.reset();
    TrayDrag_End(false);
    for (int panel = kPopupPanelCount - 1; panel >= 0; --panel) {
        Use(panel);
        s_editing = false;
        EndIconPress(true);
        if (s_hwnd) StopLive();
        s_liveCapture = GlassCapture{};
        s_media = MediaInfo();  // 封面是 GDI+ 位图，要在 GDI+ 关掉之前放掉
        s_coverFrom.reset();
        s_coverScaled.reset();
        s_items.clear();
        s_allItems.clear();
        s_tray.clear();
        ReleaseCanvas();
        if (s_hwnd) DestroyWindow(s_hwnd);
        s_hwnd = nullptr;
        s_panelHwnd[panel] = nullptr;
    }
    Thumb_Destroy();
    s_scaledIcons.clear();
    Pinned_ClearCache();
    s_fontFamily.reset();
}

namespace {

// 弹在哪块屏幕上。预览弹在设置窗口所在的屏幕上（每块屏幕分别设置时改的就是它）；
// 设成跟着前台窗口时，前台是桌面、任务栏、本程序这类没有“所在屏幕”的窗口的话还是跟着鼠标。
// startMenu：短按 Win 要接着打开开始菜单，照旧跟着鼠标
HMONITOR MonitorForPopup(HWND fg, bool preview, bool startMenu = false) {
    if (s_forceMonitor && !preview) return s_forceMonitor;
    if (preview)
        if (HWND dialog = SettingsDialog_Hwnd()) return MonitorFromWindow(dialog, MONITOR_DEFAULTTONEAREST);
    if (g_settings.popupMonitor == kPopupAtActive && !startMenu && fg && IsWindowVisible(fg) && !IsIconic(fg) &&
        !IsOwnProcess(fg)) {
        std::wstring cls = GetClassNameStr(fg);
        if (cls != L"Progman" && cls != L"WorkerW" && cls != L"Shell_TrayWnd" && cls != L"Shell_SecondaryTrayWnd")
            return MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    }
    POINT pt{};
    GetCursorPos(&pt);
    return MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
}

// 按这条边那份设置定下这次显示哪些模块，读好它们现在的状态（弹出时；预览时设置窗口里改了开关也再来一遍）
void LoadModules(bool preview) {
    // 音量马上就能读到；亮度在后台读，读到之前先显示上次的值
    const ModuleSet& mods = Mods();
    EndIconPress(true);
    SyncSliders(false);
    s_brightness = -2;
    for (const auto& known : s_knownBrightness)
        if (known.first == s_monitor) s_brightness = known.second;
    if (s_sliderOn[0]) RefreshVolume();
    if (s_sliderOn[1]) Brightness_Query(s_hwnd, s_monitor);
    s_brightnessEdited = false;
    s_hoverControl = kNone;
    s_drag = kNone;
    s_wheelRest = 0;

    // Wi-Fi 和蓝牙先用上次读到的（启动时就读过一遍），这台电脑上没有的、还没读到的不放按钮；弹出以后再读一遍
    s_radioCount = 0;
    if (mods.radios && !s_compact) {
        for (int i = 0; i < kRadioCount; ++i) {
            s_radio[i] = Radios_Get(i);
            if (s_radio[i].status != kRadioMissing && s_radio[i].status != kRadioReading) s_radioIds[s_radioCount++] = i;
        }
        if (!preview) Radios_Query(s_hwnd);
    }
    s_hoverRadio = -1;
    s_radioFailed = 0;
    s_radioPolls = 0;

    // 媒体按钮看后台最近读到的有没有在放（面板宽度弹出时就定了），弹出以后再读一遍；
    // 输入法跟随当前前台的焦点；没有电池不显示电量
    s_media = mods.media ? Media_Get() : MediaInfo();
    s_mediaOpen = false;
    s_mediaFrom = 0;
    StopMediaLeave();
    SyncMediaShown();
    if (mods.media && !preview) Media_Query();
    s_showIme = mods.ime && !s_compact;
    RefreshIme();
    s_battery = mods.battery && !s_compact ? Battery_Get() : BatteryInfo{};
    s_showBattery = s_battery.present;
    s_hoverExtra = kExtraNone;

    // 先取缓存，后台结果到达后在没有拖动或菜单时更新。
    s_tray = mods.tray ? Tray_Hidden() : std::vector<TrayApp>();
    s_trayStyle = s_look.trayStyle;
    s_hoverTray = -1;
    s_overTray = false;
    s_trayPage = 0;
    s_trayFirst = 0;
    s_flipFrom = -1;
    EndTrayMode();
    if (mods.tray && !preview) Tray_Request(false);
}

void ShowPanelWindow(bool passive, bool hover) {
    // 有窗口列表的栏需要键盘焦点才能打字筛选。前台是全屏应用时，碰边只显示面板。
    const bool activate = !passive && (!hover || (WindowsShown() && !IsFullscreenApp(GetForegroundWindow())));
    if (hover) {
        s_hoverOpen = true;
        s_hoverAwayAt = 0;
        SetTimer(s_hwnd, kTimerHoverLeave, kHoverWatchMs, nullptr);
    }
    ShowWindow(s_hwnd, activate ? SW_SHOW : SW_SHOWNOACTIVATE);
    if (!activate) {
        if (hover) NotePanel(L"碰边显示，键盘焦点留在原窗口");
        return;
    }
    ForceForeground(s_hwnd);
    const HWND foreground = GetForegroundWindow();
    if (foreground == s_hwnd) SetFocus(s_hwnd);
    else {
        NotePanel(L"未获得焦点");
        Log(L"迷你任务栏没拿到前台，前台是 %ls %ls", GetClassNameStr(foreground).c_str(),
            GetProcessPath(foreground).c_str());
    }
}

// preview 是设置窗口的预览，startMenu 等弹出动画后打开系统开始菜单。
// hover 是碰边单独弹出，companion 是跟着其它面板一起弹出。
void Open(bool preview, bool startMenu, bool hover, bool companion, HMONITOR openedStartOn, int placementOverride) {
    if (!s_hwnd) return;
    const double requestedAt = preview ? -1 : NowMs();
    if (!preview) DiagnosticPopupState(true);
    if (!preview) FinishEditing(false);
    s_preview = preview;
    EndHoverOpen();
    HWND fg = GetForegroundWindow();
    HMONITOR mon = openedStartOn ? openedStartOn : MonitorForPopup(fg, preview, startMenu || hover);
    PopupPlaceFor(mon, s_edge, s_align, s_offset);
    if (preview) {
        s_edge = s_previewEdge;
        s_align = s_previewAlign;
    }
    s_placed = placementOverride >= 0 ? placementOverride : s_edge;
    s_multiBar = PopupBarCount(s_placed) > 1 && !startMenu;
    s_edge = PopupPanelEdge(s_placed, s_cur);
    s_look = preview ? s_previewLook : LookFromSettings();
    if (preview) {
        if (Vertical()) {
            const SideBarPlacement& bar = s_look.sideBar[s_edge - kEdgeLeft];
            s_align = bar.align;
            s_offset = bar.offset;
        }
    } else {
        LoadPanelAlignment(mon);
    }
    // 开始菜单靠左时会盖住贴在左边的那一列：这时从底边弹
    if (startMenu && s_edge == kEdgeLeft && !SystemTaskbarCentered()) s_edge = kEdgeBottom;
    KillTimer(s_hwnd, kTimerPreview);
    EndStartMode();
    s_compact = startMenu;
    s_startPending = startMenu && !openedStartOn;
    if (openedStartOn) {
        s_startMode = s_startSeen = true;
        s_startAt = GetTickCount();
        SetTimer(s_hwnd, kTimerStart, kStartWatchMs, nullptr);
    }
    if (s_keepPrevForeground) s_prevForeground = s_keepPrevForeground;
    else if (fg != s_hwnd) s_prevForeground = fg;
    s_keepPrevForeground = nullptr;

    // 任务栏露着时弹在它上面，藏起来时贴着屏幕底边
    MONITORINFO mi = {sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    s_monitor = mon;
    s_monitorScale = MonitorScale(mon);
    s_dpiPending = false;
    s_scale = ScaleForDpi(s_monitorScale);
    s_bounds = PanelBounds(mi, s_scale);
    LoadModules(preview);

    s_allItems = WindowsShown() ? BuildTiles(EnumerateWindows(s_prevForeground, IconPx(), s_monitor)) : std::vector<Tile>();
    s_lensAmount = s_lens = 0;
    UpdateIconAccent();
    s_items = GroupTiles(s_allItems);
    s_filter.clear();
    s_lockedItemsW = 0;
    s_scaleStart = s_gapStart = -1e9;  // 上次没放完的模块变大小、间距变的动画不要了
    s_scaleLayout = false;
    s_hoverModule = s_scaleModule = s_wheelScaled = s_hoverGap = s_gapDrag = -1;
    s_wheelGap = false;
    s_keyNav = false;
    s_menuOpen = false;
    s_lastMouse = {INT_MIN, INT_MIN};
    if (!preview) Apps_Refresh(g_mainWnd);
    FitTiles();
    FitScreen();
    UpdatePlacement();

    // 截下玻璃后面的屏幕内容：这时弹窗自己不能在屏幕上
    if (IsWindowVisible(s_hwnd)) {
        ShowWindow(s_hwnd, SW_HIDE);
        WaitForVBlank();
    }
    RECT window = {s_pos.x, s_pos.y, s_pos.x + s_width, s_pos.y + s_height};
    if (preview) window = GrowArea();  // 预览时大小会一直变
    s_glass.SetLight(s_look.light);
    s_glass.SetStyle(s_look.style);
    s_glass.SetTransparency(s_look.transparency);
    s_glass.SetTint(s_look.customTint, s_look.tint);
    s_glass.Capture(window, s_scale);
    ++s_shotSeq;  // 后台截到一半的旧背景不要
    s_liveMode = LiveCaptureMode::Unchecked;
    s_captureRetryLogged = false;
    s_still = 0;
    // 弹出动画播完再开始实时刷新背景（预览、开始菜单模式不刷新）
    if (!preview && !startMenu) SetTimer(s_hwnd, kTimerLive, static_cast<UINT>(kShowMs) + 30, nullptr);

    s_first = 0;
    s_hover = -1;
    s_sel = DefaultSelection();
    EnsureVisible(s_sel);
    s_pillIndex = -1;

    s_open = true;
    s_hideAlone = false;
    s_shownAt = NowMs();
    s_shownTick = GetTickCount64();
    UpdatePopupClickWatch();
    s_refocused = false;
    s_anim = Anim::Showing;
    s_animStart = s_shownAt;
    s_layerValid = false;
    s_lastSlide = SlideDistance();  // 还没出现就收起的话从这里收
    s_lastAlpha = 0;
    Render(SlideDistance(), 0);
    if (!preview) {
        RECT panel = PanelRectAt(s_L, s_pos);
        s_metrics = {requestedAt, -1, -1, 0, 0, s_edge};
        const wchar_t* source = hover ? L"碰边呼出" : startMenu ? L"随开始菜单呼出" : companion ? L"随同组呼出" : L"呼出";
        DiagnosticNote(std::wstring(PanelName(s_edge)) + L" " + source + L"，" + MonitorLabel(mon));
        static const wchar_t* const kEdgeNames[] = {L"底边", L"左边", L"右边"};
        Log(L"迷你任务栏%ls弹出在%ls：面板 (%ld,%ld)-(%ld,%ld)，能用的地方 (%ld,%ld)-(%ld,%ld)，窗口 %zu 个，托盘 %zu 个",
            s_cur ? L"另一条" : L"", s_edge >= 0 && s_edge <= kEdgeRight ? kEdgeNames[s_edge] : L"?", panel.left,
            panel.top, panel.right, panel.bottom, s_bounds.left, s_bounds.top, s_bounds.right, s_bounds.bottom,
            s_items.size(), s_tray.size());
    }
    ShowPanelWindow(preview || companion || openedStartOn, hover);
    RequestFrame();
    if (!s_statusTimerWindow && SetTimer(s_hwnd, kTimerClock, 1000, nullptr)) s_statusTimerWindow = s_hwnd;
    if (s_showIme) QueueImeRefresh();
    if (!preview) Attention_Update();  // 这块屏上提醒的光让给迷你任务栏
}

// 鼠标在不在这块屏幕上这一条迷你任务栏那条边上（最外面一排像素）。另一条只在设的是底部和侧边一起时才这样弹出
bool AtPopupEdge(POINT pt, HMONITOR mon) {
    MONITORINFO mi = {sizeof(mi)};
    if (!GetMonitorInfoW(mon, &mi) || !PtInRect(&mi.rcMonitor, pt)) return false;
    int placed = kEdgeBottom, align = kAlignSystem, offset = 500;
    PopupPlaceFor(mon, placed, align, offset);
    if (s_cur >= PopupBarCount(placed)) return false;
    int edge = PopupPanelEdge(placed, s_cur);
    const RECT& m = mi.rcMonitor;
    if (edge == kEdgeLeft) return pt.x <= m.left;
    if (edge == kEdgeRight) return pt.x >= m.right - 1;
    return pt.y >= m.bottom - 1;
}

bool CursorHidden() {
    CURSORINFO ci = {sizeof(ci)};
    return GetCursorInfo(&ci) && !(ci.flags & CURSOR_SHOWING);
}

// 任务栏藏着时鼠标在迷你任务栏那条边上停一下就弹出。按着鼠标键（在拖东西）、光标藏着、
// 前台是那块屏上全屏的游戏或视频时不弹；弹过一次以后鼠标要先离开那条边
void WatchEdge() {
    if (!g_settings.edgePopup || s_open || !Fullscreen_TaskbarHidden()) {
        s_edgeSince = 0;
        return;
    }
    POINT pt;
    if (!GetCursorPos(&pt)) return;
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONULL);
    if (!mon || !AtPopupEdge(pt, mon) || Taskbar_IsShownOn(mon)) {
        s_edgeSince = 0;
        s_edgeArmed = true;
        return;
    }
    HWND fg = GetForegroundWindow();
    if (!s_edgeArmed || MouseButtonDown() || CursorHidden() ||
        (IsFullscreenApp(fg) && MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST) == mon)) {
        s_edgeSince = 0;
        return;
    }
    DWORD now = GetTickCount();
    if (!s_edgeSince) {
        s_edgeSince = now ? now : 1;
        return;
    }
    if (now - s_edgeSince < kEdgeDwellMs) return;
    s_edgeSince = 0;
    s_edgeArmed = false;
    Log(L"鼠标停在屏幕边上：弹出迷你任务栏%ls", s_cur ? L"（另一条）" : L"");
    Open(false, false, true);
}

// 碰边弹出后还没操作过：鼠标离开屏幕边缘和面板一会儿就收起。
void WatchHoverLeave() {
    if (!s_open || !s_hoverOpen) {
        EndHoverOpen();
        return;
    }
    POINT pt{};
    if (!GetCursorPos(&pt)) return;
    RECT r = {s_pos.x, s_pos.y, s_pos.x + s_width, s_pos.y + s_height};
    if (PtInRect(&r, pt) || AtPopupEdge(pt, s_monitor) || Thumb_ContainsPoint(s_hwnd, pt) || s_menuOpen || s_drag != kNone ||
        s_trayMode || s_iconPress.index >= 0) {
        s_hoverAwayAt = 0;
        return;
    }
    DWORD now = GetTickCount();
    if (!s_hoverAwayAt) {
        s_hoverAwayAt = now ? now : 1;
        return;
    }
    if (now - s_hoverAwayAt < kHoverLeaveMs) return;
    Log(L"鼠标离开了迷你任务栏（鼠标停在边上弹出的），收起");
    const HWND previous = GetForegroundWindow() == s_hwnd ? s_prevForeground : nullptr;
    s_hideAlone = true;
    HideOne(L"鼠标离开边缘，收起");
    if (previous && IsWindowVisible(previous) && !IsIconic(previous)) ForceForeground(previous);
}

// 主的那条刚弹出来：设的是底部和侧边一起的话，另一条在同一块屏幕上跟着弹出（不抢前台）
// 侧边那条先弹出来、叠在了刚弹出的底部这条上：让它重新弹在底部这条上面
void MakeRoomForBottom() {
    if (!s_open || s_preview || Vertical()) return;
    RECT mine = PanelRectAt(s_L, s_pos);
    HMONITOR mon = s_monitor;
    for (int panel : kPanelSlots) {
        if (!PeerOpen(panel) || s_panels[panel].v_s_monitor != mon || s_panels[panel].v_s_edge == kEdgeBottom)
            continue;
        RECT theirs = PeerRect(panel), both;
        if (!IntersectRect(&both, &mine, &theirs)) continue;
        InPanel other(panel);
        s_keepPrevForeground = s_prevForeground;
        s_forceMonitor = mon;
        Open(false, false, false, true, nullptr, s_placed);
        s_forceMonitor = nullptr;
    }
}

void ShowCompanions() {
    if (s_cur != 0 || !s_open || s_preview || !s_multiBar) return;
    HWND prev = s_prevForeground;
    HMONITOR mon = s_monitor;
    int placed = s_placed;
    for (int panel = 1; panel < PopupBarCount(placed); ++panel) {
        InPanel other(panel);
        s_keepPrevForeground = prev;
        s_forceMonitor = mon;
        Open(false, false, false, true, nullptr, placed);
        s_forceMonitor = nullptr;
    }
}

// 主的那条（两条一起时连另一条）弹出来
void ShowMain() {
    InPanel main(0);
    Windows_BeginBatch();
    Open(false);
    if (s_multiBar) ShowCompanions();
    else MakeRoomForBottom();
    Windows_EndBatch();
}

}  // namespace

void Popup_Show() { ShowMain(); }

void Popup_RefreshCatalog(bool apps) {
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (apps) {
            RefreshSearchResults();
            continue;
        }
        if (!s_open || s_preview || s_editing || !WindowsShown()) continue;
        const int px = IconPx();
        bool changed = false;
        auto update = [&](Tile& tile) {
            if (!tile.hwnd && (tile.pinOrder >= 0 || tile.launch.empty() || tile.launch.front() == L'=')) return;
            auto icon = Catalog_Lookup(tile.hwnd, tile.launch, px);
            if (!icon || icon == tile.icon || (!tile.windows.empty() && tile.pinIcon)) return;
            tile.icon = std::move(icon);
            changed = true;
        };
        for (auto& tile : s_allItems) update(tile);
        for (auto& tile : s_items) update(tile);
        if (changed) { UpdateIconAccent(); Redraw(); }
    }
}

void Popup_TrayChanged() {
    s_trayPending = false;
    bool visible = false;
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (s_open && PanelBusy()) {
            s_trayPending = true;
            return;
        }
        if (s_open && Mods().tray) visible = true;
    }
    if (visible) RefreshTrayPanels(nullptr, true);
}

void Popup_Configure() {
    FinishEditing(false);
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (!s_hwnd) continue;
        if (g_settings.edgePopup) {
            SetTimer(s_hwnd, kTimerEdge, kEdgeWatchMs, nullptr);
        } else {
            KillTimer(s_hwnd, kTimerEdge);
            s_edgeSince = 0;
        }
    }
    Media_Configure(AnyModuleSet(&ModuleSet::media), s_panelHwnd[0]);
}

void Popup_Refresh() {
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        Redraw();
    }
}

HMONITOR Popup_Monitor() {
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (s_open && !s_preview) return s_monitor;
    }
    return nullptr;
}

void Popup_NextScreen() {
    InPanel main(0);
    if (!s_hwnd) return;
    if (GetSystemMetrics(SM_CMONITORS) < 2) {  // 只有一块屏幕：和弹出迷你任务栏的快捷键一样
        Popup_Toggle();
        return;
    }
    HMONITOR from = nullptr;
    HWND prev = nullptr;
    for (int panel : kPanelSlots) {  // 开着的那条（两条都开着时是主的）在哪块屏幕上
        InPanel in(panel);
        if (s_open && !s_preview && !from) {
            from = s_monitor;
            prev = s_prevForeground;
        }
    }
    if (!from) from = MonitorForPopup(GetForegroundWindow(), false);
    HMONITOR to = NextMonitor(from);
    if (!to) return;
    Log(L"按了在下一块屏幕弹出的快捷键：弹在%ls", MonitorLabel(to).c_str());
    bool wasOpen = false;
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (!s_hwnd || !IsWindowVisible(s_hwnd)) continue;
        wasOpen = true;
        s_hideAlone = true;
        HideNow();
    }
    if (wasOpen) {
        if (IsWindow(prev)) s_keepPrevForeground = prev;
        WaitForVBlank();  // 等屏幕上没了它再截背景
    }
    Windows_BeginBatch();
    s_forceMonitor = to;
    Open(false);
    s_forceMonitor = nullptr;
    ShowCompanions();
    Windows_EndBatch();
}

void Popup_FitTrayBoxes(ModuleSet (&sets)[kSideCount], int style) {
    int cells = static_cast<int>(s_tray.size());
    for (int panel : kPanelSlots)
        if (panel != s_cur) cells = std::max(cells, static_cast<int>(s_panels[panel].v_s_tray.size()));
    for (int side = 0; side < kSideCount; ++side) {
        ModuleSet& mods = sets[side];
        FreeBox& b = mods.box[kModTray];
        bool vertical = side != kSideBottom;
        if (!mods.free || b.w <= 0 || b.h <= 0 || TrayBoxLong(b, vertical) == (style == kTrayRow)) continue;
        float thick = vertical ? b.w : b.h, &len = vertical ? b.h : b.w, &at = vertical ? b.y : b.x;
        float& area = vertical ? mods.freeH : mods.freeW;
        if (style != kTrayRow) {  // 小图标堆叠：缩成正方形，中心不动
            at += (len - thick) / 2;
            len = thick;
            continue;
        }
        // 这条边上显示着的别的东西（大概：隐藏的不算，没电池的电量这种还是算）
        bool shown[kFreeItems] = {mods.start, mods.windows, mods.tray, mods.media, mods.ime, mods.battery, mods.clock,
                                  !vertical && mods.volume && mods.volumeCapsule, !vertical && mods.brightness && mods.brightCapsule,
                                  (mods.volume && (vertical || !mods.volumeCapsule)) ||
                                      (mods.brightness && (vertical || !mods.brightCapsule)),
                                  mods.radios};
        auto fits = [&](float from, float length) {
            if (from < -0.01f || from + length > area + 0.01f) return false;
            FreeBox t = b;
            (vertical ? t.y : t.x) = from;
            (vertical ? t.h : t.w) = length;
            for (int i = 0; i < kFreeItems; ++i) {
                const FreeBox& o = mods.box[i];
                if (i != kModTray && shown[i] && o.w > 0 && o.h > 0 && BoxesOverlap(t, o, 0)) return false;
            }
            return true;
        };
        // 一行大图标：拉长到放得下所有图标（至少两倍粗）。先试往后长、往前长、两头一起长，放不下就短一点（不短于两倍粗）；
        // 还放不下就挪到区域最后面，区域加长
        float want = std::max(2.0f, std::min(cells, kMaxTrayRow) * 40.0f / 48) * thick, least = 2 * thick;
        bool done = false;
        for (float to = want; to >= least - 0.01f && !done; to -= thick / 4)
            for (float from : {at, at + len - to, at + (len - to) / 2})
                if (fits(from, to)) {
                    at = from;
                    len = to;
                    done = true;
                    break;
                }
        if (!done) {
            at = area + kFreeGap;
            len = want;
            area = at + len;
        }
    }
}

void Popup_DisplayChanged() {
    s_knownBrightness.clear();  // 屏幕的句柄可能换了，记着的亮度对不上
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (s_hwnd && s_open) HideNow();  // 位置、大小都是按原来的屏幕算的
    }
}

PopupLook LookFromSettings() {
    const Settings& st = g_settings;
    PopupLook look;
    look.style = st.glassStyle;
    look.theme = st.theme;
    look.light = st.customTint ? ColorLuma(st.tintColor) > 150 : ThemeIsLight(look.theme, true);
    look.transparency = st.glassTransparency;
    look.radius = st.popupRadius;
    std::copy_n(st.sideBar, kSideCount - 1, look.sideBar);
    look.iconSize = st.iconSize;
    look.iconGap = st.iconGap;
    look.showTitle = st.showTitle;
    look.customTint = st.customTint;
    look.tint = st.tintColor;
    look.customAccent = st.customAccent;
    look.accent = st.accentColor;
    std::copy_n(st.modules, kSideCount, look.modules);
    look.clockSeconds = st.clockSeconds;
    look.clockWeekday = st.clockWeekday;
    look.clockDate = st.clockDate;
    look.trayStyle = st.trayStyle;
    return look;
}

namespace {

bool SameModules(const ModuleSet& a, const ModuleSet& b) {
    return a.tray == b.tray && a.volume == b.volume && a.brightness == b.brightness &&
           a.volumeCapsule == b.volumeCapsule && a.brightCapsule == b.brightCapsule && a.radios == b.radios &&
           a.media == b.media && a.ime == b.ime && a.battery == b.battery && a.clock == b.clock && a.start == b.start &&
           a.windows == b.windows && std::equal(a.order, a.order + kModuleCount, b.order) &&
           std::equal(a.scale, a.scale + kModuleCount, b.scale);
}

void PreviewLookOne(const PopupLook& look) {
    bool restyle = look.style != s_previewLook.style;
    s_previewLook = look;
    if (!s_hwnd || !s_open || !s_preview) return;
    if (restyle) {  // 各种材质模糊得不一样，要重新截背景：收起，接下来的 Popup_Preview 再弹出来
        HideNow();
        WaitForVBlank();  // 等屏幕上没了它再截，不然新背景里会有它的残影
        return;
    }
    int side = ModuleSideOf(s_edge);
    bool windowsWereShown = WindowsShown();
    bool reload = !SameModules(look.modules[side], s_look.modules[side]) || look.trayStyle != s_look.trayStyle;
    s_look = look;
    s_glass.SetLight(look.light);
    s_glass.SetTransparency(look.transparency);
    s_glass.SetTint(look.customTint, look.tint);
    if (reload) LoadModules(true);  // 改了显示哪些：重新定下这次显示的模块
    if (WindowsShown() != windowsWereShown) {
        s_allItems = WindowsShown() ? BuildTiles(EnumerateWindows(s_prevForeground, IconPx(), s_monitor))
                                    : std::vector<Tile>();
        s_items = GroupTiles(s_allItems);
        s_sel = DefaultSelection();
    }
    s_scale = PopupScale(s_monitor);  // 之前放不下屏幕缩小过的话，换了样子重新算
    FitTiles();
    FitScreen();
    s_glass.SetScale(s_scale);
    s_first = std::clamp(s_first, 0, std::max(0, ItemCount() - s_visible));
    UpdatePlacement();
    s_baseValid = false;
    s_pillIndex = -1;
    Redraw();
}

void PreviewOne(int percent, int edge, int align, bool hold) {
    if (!s_hwnd || (s_open && !s_preview)) return;  // 真的弹出着就不打扰
    // 换了边，或者设置窗口挪到了别的屏幕上：重新截背景，从新的那条边、新的屏幕弹出来
    if (s_open && (edge != s_previewEdge || MonitorForPopup(nullptr, true) != s_monitor)) {
        HideNow();
        WaitForVBlank();
    }
    if (!s_open) {
        s_previewPercent = percent;
        s_previewEdge = edge;
        s_previewAlign = align;
        Open(true);
    } else {
        const SideBarPlacement* bar = Vertical() ? &s_previewLook.sideBar[s_edge - kEdgeLeft] : nullptr;
        int actualAlign = bar ? bar->align : align;
        int actualOffset = bar ? bar->offset : s_offset;
        bool changed = percent != s_previewPercent || actualAlign != s_align || actualOffset != s_offset;
        s_previewPercent = percent;
        s_previewAlign = align;
        if (changed) {
            s_align = actualAlign;
            s_offset = actualOffset;
            s_scale = PopupScale(s_monitor);
            FitTiles();
            FitScreen();
            s_first = std::clamp(s_first, 0, std::max(0, ItemCount() - s_visible));
            UpdatePlacement();
            s_glass.SetScale(s_scale);
            Redraw();
        }
    }
    KillTimer(s_hwnd, kTimerPreview);
    if (!hold) SetTimer(s_hwnd, kTimerPreview, kPreviewHideMs, nullptr);
}

// 收起这一条（有收起动画）
void HideOne(const wchar_t* reason) {
    if (!s_open) return;
    if (s_editing) FinishEditing(false);
    s_editHover = kPartNone;
    s_drag = kNone;
    EndIconPress(true);
    if (GetCapture() == s_hwnd) ReleaseCapture();
    EndStartMode();
    EndTrayMode();
    EndHoverOpen();
    HideThumb();
    FinishPanelMetrics(reason);
    if (!s_preview) Log(L"迷你任务栏%ls收起（开了 %.0f 毫秒）", s_cur ? L"另一条" : L"", NowMs() - s_shownAt);
    s_open = false;
    UpdatePopupClickWatch();
    bool atRest = s_anim == Anim::None;
    s_hideFromSlide = atRest ? 0 : s_lastSlide;
    s_hideFromAlpha = atRest ? 255 : s_lastAlpha;
    s_anim = Anim::Hiding;
    s_animStart = NowMs();
    StopStatusTimerIfIdle();
    KillTimer(s_hwnd, kTimerIme);
    KillTimer(s_hwnd, kTimerRefocus);
    RequestFrame();
    if (!s_preview) Attention_Update();
}

void HidePeers() {
    for (int panel : kPanelSlots) {
        if (!PeerOpen(panel)) continue;
        InPanel other(panel);
        s_hideAlone = true;
        HideOne();
    }
}

}  // namespace

void Popup_PreviewLook(const PopupLook& look) {
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        PreviewLookOne(look);
    }
}

void Popup_Preview(int percent, int edge, int align, bool hold) {
    percent = std::clamp(percent, kMinPopupScale, kMaxPopupScale);
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (panel < PopupBarCount(edge)) PreviewOne(percent, edge, align, hold);
        else if (s_open && s_preview) HideOne();
    }
}

void Popup_EndPreview() {
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (s_preview && s_open) HideOne();
    }
}

void Popup_Hide(const wchar_t* reason) {
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        s_hideAlone = true;  // 已明确收起这一组，动画结束时不再收后来打开的面板
        HideOne(reason);
    }
}

std::wstring Popup_DiagnosticPerformance() {
    std::wostringstream out;
    out << std::fixed << std::setprecision(1);
    const double now = NowMs();
    const bool en = UiEnglish();
    if (s_lastSearchMs >= 0)
        out << (en ? L"Last search processing  " : L"最近一次搜索处理  ") << s_lastSearchMs << L" ms\r\n";
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (s_metrics.started < 0) continue;
        if (en) {
            const wchar_t* names[] = {L"Bottom", L"Left", L"Right"};
            out << names[ModuleSideOf(s_metrics.edge)] << L" bar";
            if (s_metrics.firstFrameMs >= 0) out << L"    First frame " << s_metrics.firstFrameMs << L" ms";
            out << L"    Background captures " << s_metrics.captures << L"\r\n";
            continue;
        }
        out << PanelName(s_metrics.edge) << L"最近一次打开";
        if (s_metrics.firstFrameMs >= 0) out << L"，首帧 " << s_metrics.firstFrameMs << L" 毫秒";
        const double elapsed = (s_metrics.elapsedMs >= 0 ? s_metrics.elapsedMs : now - s_metrics.started) / 1000;
        out << L"，后台截图 " << s_metrics.captures << L" 次";
        if (s_metrics.captures && elapsed > 0)
            out << L"（" << s_metrics.captures / elapsed << L" 次/秒，平均 " << s_metrics.pixels / s_metrics.captures
                << L" 像素/次）";
        out << L"\r\n";
    }
    return out.str();
}

void Popup_OnMouseDown(POINT screen, DWORD messageTime) {
    const HWND target = GetAncestor(WindowFromPoint(screen), GA_ROOT);
    const ULONGLONG now = GetTickCount64();
    const LONG clickDelta = static_cast<LONG>(static_cast<DWORD>(now) - messageTime);
    const DWORD clickAge = clickDelta < 0 ? 0 : static_cast<DWORD>(clickDelta);
    bool dismiss = false;
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (!s_open || s_preview) continue;
        if (target == s_hwnd || Thumb_ContainsPoint(s_hwnd, screen) || s_menuOpen || s_startMode ||
            EditDragging() || s_drag != kNone || s_iconPress.index >= 0) return;
        if (s_trayMode && (Tray_Busy() || Tray_MenuShowing() || Tray_IsMenuWindow(target))) return;
        // 快速重新打开时，队列里可能还有上一次的点击。
        dismiss |= clickAge <= now - s_shownTick;
    }
    if (dismiss) {
        Log(L"点击迷你任务栏外侧，收起");
        Popup_Hide(L"点击迷你栏外侧，收起");
    }
}

void Popup_Edit() {
    InPanel main(0);
    if (!s_hwnd) return;
    for (int panel : kPanelSlots) {  // 设置里的预览还开着：收起来再真的弹出
        InPanel in(panel);
        if (s_preview && s_open) {
            HideNow();
            WaitForVBlank();
        }
    }
    int panel = s_open ? 0 : OpenPeer();
    if (panel < 0) {
        DiagnosticNote(L"从编辑设置呼出");
        ShowMain();
        StartEditing();
    } else {
        InPanel open(panel);
        ForceForeground(s_hwnd);
        SetFocus(s_hwnd);
        StartEditing();
    }
}

void Popup_Toggle() {
    bool open = false;
    for (int panel : kPanelSlots) {
        InPanel in(panel);
        if (s_open && !s_preview) open = true;  // 设置里的预览不算弹出着
    }
    if (open) Popup_Hide(L"再次触发，收起");
    else Popup_Show();
}

namespace {

void ToggleOneEdge(int edge) {
    InPanel main(0);
    int placed = kEdgeBottom, align = kAlignSystem, offset = 500;
    HMONITOR mon = MonitorForPopup(GetForegroundWindow(), false);
    HWND previous = nullptr;
    PopupPlaceFor(mon, placed, align, offset);
    // 已有面板时沿用同一块屏幕和排列，避免鼠标跨屏后呼出同组的另一条却跑到别处。
    int active = s_open && !s_preview ? 0 : OpenPeer();
    if (active >= 0) {
        InPanel open(active);
        mon = s_monitor;
        placed = s_placed;
        previous = s_prevForeground;
    }
    if (edge < 0) {
        edge = PopupPanelEdge(placed, 0);
        if (edge == kEdgeBottom) edge = PopupPanelEdge(placed, 1);
    }
    int slot = PopupPanelForEdge(placed, edge);
    if (slot < 0) return;
    InPanel in(slot);
    if (!s_hwnd) return;
    if (s_open && !s_preview && s_edge == edge) {
        s_hideAlone = true;
        int peer = OpenPeer();
        if (peer >= 0 && GetForegroundWindow() == s_hwnd) ForceForeground(s_panelHwnd[peer]);
        HideOne(L"再次触发本栏快捷键，收起");
        return;
    }
    s_forceMonitor = mon;
    s_keepPrevForeground = previous;
    Open(false, false, false, false, nullptr, placed);
    s_forceMonitor = nullptr;
    MakeRoomForBottom();
}

}  // namespace

void Popup_ToggleEdge(PopupEdge edge) { ToggleOneEdge(edge); }
void Popup_ToggleSide() { ToggleOneEdge(-1); }

void Popup_StartMenu(DWORD vk) {
    InPanel main(0);
    HWND fg = GetForegroundWindow();
    if (s_followStart) {
        EndStartMode();
        SendWinTap(vk);
        return;
    }
    if (!s_hwnd || !Fullscreen_TaskbarHidden() || IsStartUi(fg) || s_startMode) {
        SendWinTap(vk);
        return;
    }
    bool multiScreen = GetSystemMetrics(SM_CMONITORS) > 1;
    if (!multiScreen) {
        HMONITOR mon = MonitorForPopup(fg, false, true);
        if (!Fullscreen_TaskbarHiddenOn(mon) || Taskbar_IsShownOn(mon)) {
            SendWinTap(vk);
            return;
        }
    }
    if (multiScreen) {
        // 单独弹出的侧栏也要和其余栏一起收起，短按只交给系统开一次开始菜单。
        if (Popup_Monitor()) {
            Popup_Hide();
            Fullscreen_QuietStartMenu();
            SendWinTap(vk);
            return;
        }
        s_prevForeground = fg;
        s_startAt = GetTickCount();
        s_followStart = SetTimer(s_hwnd, kTimerStart, kStartWatchMs, nullptr) != 0;
        if (s_followStart) Fullscreen_QuietStartMenu();
        SendWinTap(vk);
        return;
    }
    if (s_open && !s_preview) {
        ActivateIndex(0);  // 迷你任务栏已经开着：和点它上面的开始按钮一样
        return;
    }
    Log(L"任务栏藏着时短按 Win：先弹出迷你任务栏，再打开开始菜单");
    Open(false, true);
}

}  // namespace app
