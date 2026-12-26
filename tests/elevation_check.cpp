#include "checks.h"
#include "../src/common.h"

namespace {
bool truncated = false;
DWORD WINAPI ModulePath(HMODULE module, LPWSTR buffer, DWORD size) {
    return truncated ? size : GetModuleFileNameW(module, buffer, size);
}
}  // namespace

#define GetModuleFileNameW ModulePath
#include "../src/elevation.cpp"
#undef GetModuleFileNameW

void CheckElevation(Checks& checks) {
    using namespace app;
    truncated = true;
    checks.Expect(CurrentExePath().empty(), "a truncated module path is never used as a launch command");
    truncated = false;
    const std::wstring sid = TokenUserSid(GetCurrentProcessToken());
    checks.Expect(!sid.empty() && !CurrentExePath().empty(), "the process token and executable path are readable");
    const std::wstring path = L"C:\\测试 & tools\\TaskbarPopup.exe";
    checks.Expect(LogonTaskXml({}, path).empty() && LogonTaskXml(sid, {}).empty(),
                  "registration requires both the token SID and the complete executable path");
    const std::wstring xml = LogonTaskXml(sid, path);
    const std::wstring user = L"<UserId>" + sid + L"</UserId>";
    checks.Expect(xml.find(user) != std::wstring::npos && xml.find(user) != xml.rfind(user),
                  "the logon trigger and principal use the same SID");
    checks.Expect(xml.find(L"<Command>\"C:\\测试 &amp; tools\\TaskbarPopup.exe\"</Command>") != std::wstring::npos,
                  "the executable path is escaped exactly once");
    const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    // 只校验定义，绝不注册、运行或删除任务。
    const HRESULT result = RegisterLogonTask(xml, TASK_VALIDATE_ONLY);
    if (FAILED(result)) std::fprintf(stderr, "Task Scheduler validation HRESULT 0x%08lX\n", static_cast<unsigned long>(result));
    checks.Expect(SUCCEEDED(result), "Task Scheduler accepts the in-memory logon definition without registering a task");
    if (SUCCEEDED(co)) CoUninitialize();
}
