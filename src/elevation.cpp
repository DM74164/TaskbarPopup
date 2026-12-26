// 以管理员身份运行。
//
// 前台是以管理员身份运行的程序（不少游戏、带反作弊的游戏、从管理员 Steam 启动的游戏）时，
// Windows 不把它收到的按键交给普通权限程序的键盘钩子：长按 Win 本程序看不到，按键直接交给系统、打开开始菜单。
// 本程序自己也以管理员身份运行就能收到。开机自启改用“任务计划程序”（最高权限、不弹 UAC），
// 从迷你任务栏启动的程序通过资源管理器以普通权限启动，免得它们也变成管理员权限。
#include "common.h"

#include <exdisp.h>
#include <sddl.h>
#include <shldisp.h>
#include <shlguid.h>
#include <taskschd.h>

namespace app {

std::wstring TokenUserSid(HANDLE token) {
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    if (!size) return {};
    std::vector<BYTE> data(size);
    if (!GetTokenInformation(token, TokenUser, data.data(), size, &size)) return {};
    LPWSTR text = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(data.data())->User.Sid, &text) || !text) return {};
    std::wstring sid(text);
    LocalFree(text);
    return sid;
}

std::wstring CurrentExePath() {
    wchar_t path[MAX_PATH * 2] = {};
    DWORD n = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    if (!n || n >= ARRAYSIZE(path)) return {};
    return std::wstring(path, n);
}

namespace {

constexpr wchar_t kTaskName[] = L"TaskbarPopup";

template <class T>
struct Ref {
    T* p = nullptr;
    Ref() = default;
    Ref(const Ref&) = delete;
    Ref& operator=(const Ref&) = delete;
    ~Ref() {
        if (p) p->Release();
    }
    T* operator->() const { return p; }
};

// 进程令牌的完整性级别（RID）。读不到返回 -1
int IntegrityOf(HANDLE process) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) return -1;
    int level = -1;
    alignas(TOKEN_MANDATORY_LABEL) BYTE buf[64];
    DWORD size = 0;
    if (GetTokenInformation(token, TokenIntegrityLevel, buf, sizeof(buf), &size)) {
        PSID sid = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buf)->Label.Sid;
        UCHAR count = *GetSidSubAuthorityCount(sid);
        if (count > 0) level = static_cast<int>(*GetSidSubAuthority(sid, count - 1));
    }
    CloseHandle(token);
    return level;
}

// 隐藏窗口运行 schtasks.exe，返回它的退出码（没能运行返回 -1）
int RunSchtasks(const std::wstring& args) {
    wchar_t sys[MAX_PATH] = {};
    DWORD n = GetSystemDirectoryW(sys, ARRAYSIZE(sys));
    if (!n || n >= ARRAYSIZE(sys)) return -1;
    std::wstring exe = std::wstring(sys) + L"\\schtasks.exe";
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return -1;
    DWORD code = static_cast<DWORD>(-1);
    if (WaitForSingleObject(pi.hProcess, 15000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
}

std::wstring XmlEscape(const std::wstring& s) {
    std::wstring out;
    for (wchar_t c : s) {
        switch (c) {
            case L'&': out += L"&amp;"; break;
            case L'<': out += L"&lt;"; break;
            case L'>': out += L"&gt;"; break;
            case L'"': out += L"&quot;"; break;
            default: out += c;
        }
    }
    return out;
}

// 通过资源管理器（普通权限）调用 ShellExecute：
// 桌面的 IShellView → IShellFolderViewDual → IShellDispatch2::ShellExecute
bool ShellExecuteViaExplorer(const std::wstring& file, const std::wstring& args, const std::wstring& dir = L"") {
    Ref<IShellWindows> windows;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&windows.p)))) return false;
    VARIANT loc;
    VariantInit(&loc);
    loc.vt = VT_I4;
    loc.lVal = CSIDL_DESKTOP;
    VARIANT empty;
    VariantInit(&empty);
    long hwnd = 0;
    Ref<IDispatch> disp;
    if (windows->FindWindowSW(&loc, &empty, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH, &disp.p) != S_OK || !disp.p) return false;
    Ref<IServiceProvider> provider;
    if (FAILED(disp->QueryInterface(IID_PPV_ARGS(&provider.p)))) return false;
    Ref<IShellBrowser> browser;
    if (FAILED(provider->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser.p)))) return false;
    Ref<IShellView> view;
    if (FAILED(browser->QueryActiveShellView(&view.p)) || !view.p) return false;
    Ref<IDispatch> background;
    if (FAILED(view->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(&background.p)))) return false;
    Ref<IShellFolderViewDual> folderView;
    if (FAILED(background->QueryInterface(IID_PPV_ARGS(&folderView.p)))) return false;
    Ref<IDispatch> appDisp;
    if (FAILED(folderView->get_Application(&appDisp.p)) || !appDisp.p) return false;
    Ref<IShellDispatch2> shell;
    if (FAILED(appDisp->QueryInterface(IID_PPV_ARGS(&shell.p)))) return false;

    BSTR bFile = SysAllocString(file.c_str());
    VARIANT vArgs, vDir, vOp, vShow;
    VariantInit(&vArgs);
    VariantInit(&vDir);
    VariantInit(&vOp);
    VariantInit(&vShow);
    if (!args.empty()) {
        vArgs.vt = VT_BSTR;
        vArgs.bstrVal = SysAllocString(args.c_str());
    }
    if (!dir.empty()) {
        vDir.vt = VT_BSTR;
        vDir.bstrVal = SysAllocString(dir.c_str());
    }
    vShow.vt = VT_I4;
    vShow.lVal = SW_SHOWNORMAL;
    HRESULT hr = shell->ShellExecute(bFile, vArgs, vDir, vOp, vShow);
    VariantClear(&vArgs);
    VariantClear(&vDir);
    SysFreeString(bFile);
    return SUCCEEDED(hr);
}

HWINEVENTHOOK s_fgHook = nullptr;
bool s_hinted = false;

void CALLBACK OnForeground(HWINEVENTHOOK, DWORD, HWND hwnd, LONG, LONG, DWORD, DWORD) {
    if (s_hinted || IsElevated() || !g_settings.longPressPopup || !hwnd) return;
    if (!RunsAboveUs(hwnd)) return;
    Log(L"前台程序 %ls 的权限比本程序高，长按 Win 在它里面收不到", GetProcessPath(hwnd).c_str());
    s_hinted = ShowTrayBalloon(Tr(L"这个程序里长按 Win 不起作用"),
                    Tr(L"前台程序以管理员身份运行（不少游戏是这样），普通权限的 TaskbarPopup 收不到它里面的按键。"
                       L"在托盘菜单里勾选“以管理员身份运行”即可。"));
}

}  // namespace

bool IsElevated() {
    static const bool elevated = [] {
        bool result = false;
        HANDLE token = nullptr;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
            TOKEN_ELEVATION e = {};
            DWORD size = 0;
            if (GetTokenInformation(token, TokenElevation, &e, sizeof(e), &size)) result = e.TokenIsElevated != 0;
            CloseHandle(token);
        }
        return result;
    }();
    return elevated;
}

bool RunsAboveUs(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid || pid == GetCurrentProcessId()) return false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;  // 系统进程之类，判断不了
    int theirs = IntegrityOf(process);
    bool denied = theirs < 0 && GetLastError() == ERROR_ACCESS_DENIED;
    CloseHandle(process);
    if (denied) return true;  // 连令牌都不让读：比本程序高（或者受保护的进程）
    int mine = IntegrityOf(GetCurrentProcess());
    return theirs >= 0 && mine >= 0 && theirs > mine;
}

void Elevation_Init() {
    s_fgHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, OnForeground, 0, 0,
                               WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
}

void Elevation_Shutdown() {
    if (s_fgHook) UnhookWinEvent(s_fgHook);
    s_fgHook = nullptr;
}

bool RelaunchElevated() {
    const std::wstring exe = CurrentExePath();
    if (exe.empty()) return false;
    SHELLEXECUTEINFOW sei = {sizeof(sei)};
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = kRestartArg;
    sei.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&sei)) return true;
    Log(L"以管理员身份重新启动失败（%lu）", GetLastError());
    return false;
}

bool RelaunchUnelevated() {
    const std::wstring exe = CurrentExePath();
    if (!exe.empty() && ShellExecuteViaExplorer(exe, kRestartArg)) return true;
    Log(L"以普通权限重新启动失败");
    return false;
}

namespace {
bool EndsWithI(const std::wstring& s, const wchar_t* tail) {
    size_t n = wcslen(tail);
    return s.size() >= n && _wcsicmp(s.c_str() + s.size() - n, tail) == 0;
}

bool IsExplorerExe(const std::wstring& path) {
    return _wcsicmp(path.c_str(), L"explorer.exe") == 0 || EndsWithI(path, L"\\explorer.exe");
}

// 文件资源管理器本身（不带参数）：开始菜单里的“文件资源管理器”、任务栏上固定的、explorer.exe
bool IsExplorerApp(const std::wstring& target) {
    if (_wcsicmp(target.c_str(), L"shell:AppsFolder\\Microsoft.Windows.Explorer") == 0 || IsExplorerExe(target)) return true;
    if (!EndsWithI(target, L".lnk")) return false;
    Ref<IShellLinkW> link;
    Ref<IPersistFile> file;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link.p))) ||
        FAILED(link->QueryInterface(IID_PPV_ARGS(&file.p))) || FAILED(file->Load(target.c_str(), STGM_READ)))
        return false;
    wchar_t path[MAX_PATH] = {}, args[MAX_PATH] = {};
    if (link->GetPath(path, MAX_PATH, nullptr, SLGP_RAWPATH) != S_OK || FAILED(link->GetArguments(args, MAX_PATH))) return false;
    return IsExplorerExe(path) && !*args;
}

// 按 Win+E 时打开的位置（文件夹选项里“打开文件资源管理器时打开”）
std::wstring ExplorerStartFolder() {
    DWORD to = 0, size = sizeof(to);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"LaunchTo",
                 RRF_RT_REG_DWORD, nullptr, &to, &size);
    if (to == 1) return L"shell:MyComputerFolder";
    if (to == 3) return L"shell:Downloads";
    constexpr wchar_t kHome[] = L"shell:::{f874310e-b6b7-47dc-bc84-b9e6b38f5903}";  // Win11 的“主文件夹”
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (SUCCEEDED(SHParseDisplayName(kHome, nullptr, &pidl, 0, nullptr))) {
        CoTaskMemFree(pidl);
        return kHome;
    }
    return L"shell:::{679f85cb-0220-4080-b29b-5540cc05aab6}";  // Win10 的“快速访问”
}
}  // namespace

void LaunchAsUser(const std::wstring& target, const std::wstring& args, const std::wstring& dir) {
    AllowSetForegroundWindow(ASFW_ANY);  // 让新启动的程序能拿到前台
    // 不带参数启动文件资源管理器：改成打开 Win+E 打开的那个位置，由正在运行的资源管理器在自己的进程里开窗口。
    // 另起一个 explorer.exe 进程的话，有的电脑上（装了 Wallpaper Engine 之类）桌面图标会被藏掉
    if (args.empty() && IsExplorerApp(target)) {
        LaunchAsUser(ExplorerStartFolder());
        return;
    }
    if (IsElevated()) {
        if (ShellExecuteViaExplorer(target, args, dir)) return;
        // 资源管理器没在运行（正在重启）时不能退回到自己启动：那样启动的程序也是管理员权限
        Log(L"通过资源管理器以普通权限启动失败：%ls", target.c_str());
        const wchar_t* text = Tr(L"资源管理器还没准备好，稍后再试一次。");
        // 资源管理器不在时托盘气泡也出不来，改用对话框（勿扰模式下气泡可能不弹出来，所以也响一声）
        if (ShowTrayBalloon(Tr(L"暂时无法启动"), text))
            MessageBeep(MB_ICONWARNING);
        else
            MessageBoxW(nullptr, text, L"TaskbarPopup", MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
        return;
    }
    SHELLEXECUTEINFOW sei = {sizeof(sei)};
    sei.lpFile = target.c_str();
    sei.lpParameters = args.empty() ? nullptr : args.c_str();
    sei.lpDirectory = dir.empty() ? nullptr : dir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    ShellExecuteExW(&sei);
}

namespace {
int s_taskExists = -1;  // 查过一次就记下（托盘菜单每次弹出都要问，schtasks 慢）；本程序建、删时跟着改
}  // namespace

bool AdminTask_Exists() {
    if (s_taskExists < 0) s_taskExists = RunSchtasks(std::wstring(L"/Query /TN \"") + kTaskName + L"\"") == 0;
    return s_taskExists == 1;
}

bool AdminTask_Run() { return RunSchtasks(std::wstring(L"/Run /TN \"") + kTaskName + L"\"") == 0; }

// 建任务时用的程序路径记在设置文件里，程序换了位置时就知道任务过时了
bool AdminTask_MatchesExe() {
    SettingsFileGuard guard;
    wchar_t path[MAX_PATH * 2] = {};
    GetPrivateProfileStringW(L"State", L"AdminTaskExe", L"", path, ARRAYSIZE(path), SettingsFile().c_str());
    return *path && CompareStringOrdinal(path, -1, CurrentExePath().c_str(), -1, TRUE) == CSTR_EQUAL;
}

namespace {
void RememberTaskExe(const wchar_t* path) {
    SettingsFileGuard guard;
    EnsureUnicodeIni();
    WritePrivateProfileStringW(L"State", L"AdminTaskExe", path, SettingsFile().c_str());
}

std::wstring LogonTaskXml(const std::wstring& sid, const std::wstring& exe) {
    if (sid.empty() || exe.empty()) return {};
    const std::wstring account = XmlEscape(sid);
    // 不能用 schtasks 的默认设置：用电池时不启动、运行 72 小时后强制结束、优先级偏低
    return
        L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
        L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
        L"<RegistrationInfo><Description>TaskbarPopup: start at logon as administrator</Description></RegistrationInfo>\r\n"
        L"<Triggers><LogonTrigger><Enabled>true</Enabled><UserId>" + account + L"</UserId></LogonTrigger></Triggers>\r\n"
        L"<Principals><Principal id=\"Author\"><UserId>" + account +
        L"</UserId><LogonType>InteractiveToken</LogonType><RunLevel>HighestAvailable</RunLevel></Principal></Principals>\r\n"
        L"<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>"
        L"<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries><StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
        L"<AllowHardTerminate>true</AllowHardTerminate><StartWhenAvailable>false</StartWhenAvailable>"
        L"<IdleSettings><StopOnIdleEnd>false</StopOnIdleEnd><RestartOnIdle>false</RestartOnIdle></IdleSettings>"
        L"<AllowStartOnDemand>true</AllowStartOnDemand><Enabled>true</Enabled><Hidden>false</Hidden>"
        L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit><Priority>4</Priority></Settings>\r\n"
        L"<Actions Context=\"Author\"><Exec><Command>\"" + XmlEscape(exe) + L"\"</Command></Exec></Actions>\r\n"
        L"</Task>\r\n";
}

// 直接把 XML 交给本机任务计划程序，不经临时目录，也不让另一个进程按路径重开文件。
HRESULT RegisterLogonTask(const std::wstring& xml, TASK_CREATION mode) {
    if (xml.empty()) return E_INVALIDARG;
    // 与 levels.cpp 一样在本地定义 CLSID，避免为 GUID 引入额外的链接库。
    constexpr CLSID scheduler = {0x0f87369f, 0xa4e5, 0x4cfc, {0xbd, 0x3e, 0x73, 0xe6, 0x15, 0x45, 0x72, 0xdd}};
    Ref<ITaskService> service;
    HRESULT hr = CoCreateInstance(scheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&service.p));
    if (FAILED(hr)) return hr;
    VARIANT empty{};
    hr = service->Connect(empty, empty, empty, empty);
    if (FAILED(hr)) return hr;

    Ref<ITaskFolder> root;
    BSTR folder = SysAllocString(L"\\");
    if (!folder) return E_OUTOFMEMORY;
    hr = service->GetFolder(folder, &root.p);
    SysFreeString(folder);
    if (FAILED(hr)) return hr;

    Ref<IRegisteredTask> task;
    BSTR name = SysAllocString(kTaskName);
    BSTR definition = SysAllocString(xml.c_str());
    hr = name && definition ? root->RegisterTask(name, definition, mode, empty, empty,
                                                 TASK_LOGON_INTERACTIVE_TOKEN, empty, &task.p)
                            : E_OUTOFMEMORY;
    SysFreeString(definition);
    SysFreeString(name);
    return hr;
}
}  // namespace

bool AdminTask_Set(bool enabled) {
    if (!enabled) {
        bool gone = !AdminTask_Exists() || RunSchtasks(std::wstring(L"/Delete /TN \"") + kTaskName + L"\" /F") == 0;
        if (gone) {
            RememberTaskExe(nullptr);
            s_taskExists = 0;
        }
        return gone;
    }
    const std::wstring exe = CurrentExePath();
    const std::wstring xml = LogonTaskXml(TokenUserSid(GetCurrentProcessToken()), exe);
    const HRESULT hr = RegisterLogonTask(xml, TASK_CREATE_OR_UPDATE);
    if (FAILED(hr)) {
        Log(L"创建开机自启的计划任务失败（0x%08lX）", static_cast<unsigned long>(hr));
        return false;
    }
    RememberTaskExe(exe.c_str());
    s_taskExists = 1;
    return true;
}

// 普通权限时删不了最高权限的计划任务：弹 UAC 让 schtasks 去删
bool AdminTask_DeleteElevated() {
    wchar_t sys[MAX_PATH] = {};
    DWORD n = GetSystemDirectoryW(sys, ARRAYSIZE(sys));
    if (!n || n >= ARRAYSIZE(sys)) return false;
    std::wstring exe = std::wstring(sys) + L"\\schtasks.exe";
    std::wstring args = std::wstring(L"/Delete /TN \"") + kTaskName + L"\" /F";
    SHELLEXECUTEINFOW sei = {sizeof(sei)};
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei) || !sei.hProcess) {
        Log(L"删除开机自启的计划任务失败（%lu）", GetLastError());
        return false;
    }
    WaitForSingleObject(sei.hProcess, 15000);
    CloseHandle(sei.hProcess);
    s_taskExists = -1;
    bool gone = !AdminTask_Exists();
    if (gone) RememberTaskExe(nullptr);
    return gone;
}

}  // namespace app
