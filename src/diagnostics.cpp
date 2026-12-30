#include "common.h"
#include "version.h"

#include <cmath>
#include <cstring>
#include <deque>
#include <iomanip>
#include <sstream>
#include <psapi.h>
#include <utility>

namespace app {
namespace {

struct Event {
    ULONGLONG at;
    std::wstring text;
};

constexpr size_t kRecentEvents = 64;
const ULONGLONG s_started = GetTickCount64();
std::deque<Event> s_events;

struct CpuTime {
    double wall = 0;
    double cpu = 0;
};

std::optional<CpuTime> s_cpuStart;
CpuTime s_cpuTotal[2];
bool s_popupOpen = false;

ULONGLONG FileTimeTicks(FILETIME time) {
    return (static_cast<ULONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

std::optional<CpuTime> ProcessCpuTime() {
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return std::nullopt;
    return CpuTime{NowMs(), (FileTimeTicks(kernel) + FileTimeTicks(user)) / 10000.0};
}

void AccumulateCpu(CpuTime& total, const CpuTime& start, const CpuTime& end) {
    total.wall += end.wall - start.wall;
    total.cpu += end.cpu - start.cpu;
}

void WriteCpu(std::wostringstream& out, const wchar_t* label, const CpuTime& total) {
    out << label << L" ";
    if (total.wall < 1000) out << (UiEnglish() ? L"Collecting samples" : L"采样不足 1 秒");
    else out << std::fixed << std::setprecision(2) << (total.cpu * 100 / total.wall)
             << (UiEnglish() ? L"% of one logical CPU over " : L"%（相对单个逻辑处理器，累计 ")
             << total.wall / 1000 << (UiEnglish() ? L" s" : L" 秒）");
    out << L"\r\n";
}

}  // namespace

void DiagnosticNote(std::wstring text) {
    if (s_events.size() == kRecentEvents) s_events.pop_front();
    s_events.push_back({GetTickCount64() - s_started, std::move(text)});
}

void DiagnosticPopupState(bool open) {
    if (s_cpuStart && open == s_popupOpen) return;
    const auto now = ProcessCpuTime();
    if (s_cpuStart && now) AccumulateCpu(s_cpuTotal[s_popupOpen], *s_cpuStart, *now);
    s_cpuStart = now;
    s_popupOpen = open;
}

std::wstring PerformanceText() {
    PROCESS_MEMORY_COUNTERS_EX mem{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem), sizeof(mem));
    DWORD handles = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles);
    std::wostringstream out;
    CpuTime total[2] = {s_cpuTotal[0], s_cpuTotal[1]};
    if (s_cpuStart) {
        if (const auto now = ProcessCpuTime()) AccumulateCpu(total[s_popupOpen], *s_cpuStart, *now);
    }
    WriteCpu(out, UiEnglish() ? L"CPU while hidden" : L"迷你栏收起时 CPU", total[0]);
    WriteCpu(out, UiEnglish() ? L"CPU while open" : L"迷你栏显示时 CPU", total[1]);
    out << (UiEnglish() ? L"Working set  " : L"工作集  ") << std::fixed << std::setprecision(1)
        << static_cast<double>(mem.WorkingSetSize) / 1048576.0 << L" MiB"
        << (UiEnglish() ? L"    Private  " : L"    私有内存  ")
        << static_cast<double>(mem.PrivateUsage) / 1048576.0 << L" MiB\r\n"
        << (UiEnglish() ? L"Handles  " : L"句柄  ") << handles
        << L"    GDI  " << GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS)
        << L"    USER  " << GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS) << L"\r\n"
        << (UiEnglish() ? L"Tray scans  " : L"托盘刷新  ") << g_trayScans.load()
        << (UiEnglish() ? L"    Icon jobs  " : L"    后台图标读取  ") << g_catalogLoads.load() << L"\r\n"
        << (SavingPower() ? (UiEnglish() ? L"Battery saver" : L"低功耗模式") : (UiEnglish() ? L"Normal mode" : L"常规模式"))
        << L"\r\n" << Popup_DiagnosticPerformance();
    return out.str();
}

std::wstring DiagnosticSummary() {
    std::wostringstream out;
    out << L"TaskbarPopup v" TP_VERSION_STR << L" | Windows 内部版本 " << WindowsBuild() << L"\r\n";
    const auto monitors = MonitorsInOrder();
    for (HMONITOR monitor : monitors) {
        MONITORINFO info{sizeof(info)};
        if (!GetMonitorInfoW(monitor, &info)) continue;
        const RECT& r = info.rcMonitor;
        out << MonitorLabel(monitor) << L" " << r.right - r.left << L"×" << r.bottom - r.top
            << L"，原点 (" << r.left << L", " << r.top << L")，DPI " << std::lround(96 * MonitorScale(monitor)) << L"\r\n";
    }
    out << L"碰边呼出 " << (g_settings.edgePopup ? L"开" : L"关")
        << L"，全屏隐藏任务栏 " << (g_settings.autoHideOnFullscreen ? L"开" : L"关") << L"\r\n";

    out << PerformanceText();

    out << L"\r\n近期操作（距启动的秒数）\r\n";
    if (s_events.empty()) out << L"暂无操作记录\r\n";
    for (const Event& event : s_events)
        out << L"+" << std::fixed << std::setprecision(3) << event.at / 1000.0 << L" 秒  " << event.text << L"\r\n";
    return out.str();
}

bool CopyDiagnosticSummary(HWND owner) {
    return CopyPlainText(owner, DiagnosticSummary());
}

bool CopyPlainText(HWND owner, const std::wstring& text) {
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) return false;
    void* data = GlobalLock(memory);
    if (!data) {
        GlobalFree(memory);
        return false;
    }
    memcpy(data, text.c_str(), bytes);
    GlobalUnlock(memory);

    bool copied = false;
    if (OpenClipboard(owner)) {
        copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
        CloseClipboard();
    }
    if (!copied) GlobalFree(memory);
    return copied;
}

}  // namespace app
