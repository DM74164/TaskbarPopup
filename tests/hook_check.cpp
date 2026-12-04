#include "checks.h"
#include "../src/common.h"

namespace {

std::vector<UINT> messages;
std::vector<INPUT> inputs;
BOOL WINAPI RecordMessage(HWND, UINT msg, WPARAM, LPARAM) {
    messages.push_back(msg);
    return TRUE;
}
UINT WINAPI RecordInput(UINT count, LPINPUT batch, int) {
    inputs.insert(inputs.end(), batch, batch + count);
    return count;
}
SHORT WINAPI NoModifiers(int) { return 0; }
UINT_PTR WINAPI FakeTimer(HWND, UINT_PTR, UINT, TIMERPROC) { return 14; }
BOOL WINAPI CancelTimer(HWND, UINT_PTR) { return TRUE; }

}  // namespace

#define PostMessageW RecordMessage
#define SendInput RecordInput
#define GetAsyncKeyState NoModifiers
#define SetTimer FakeTimer
#define KillTimer CancelTimer
#include "../src/hook.cpp"
#undef KillTimer
#undef SetTimer
#undef GetAsyncKeyState
#undef SendInput
#undef PostMessageW

void CheckWinKey(Checks& checks) {
    using namespace app;
    Hook_Configure(true, 800);
    Hook_SetTaskbarHidden(true);
    KBDLLHOOKSTRUCT win{};
    win.vkCode = VK_LWIN;
    win.flags = LLKHF_EXTENDED;
    win.time = 100;
    checks.Expect(HandleKey(WM_KEYDOWN, win), "Win key-down is held pending");
    win.time = 200;
    checks.Expect(HandleKey(WM_KEYUP, win), "Win key-up is consumed on short press while hidden");
    checks.Expect(messages == std::vector<UINT>{WM_APP_WINTAP} && inputs.empty(),
                  "one short-press request is sent to the Start menu path");

    messages.clear();
    win.time = 300;
    checks.Expect(HandleKey(WM_KEYDOWN, win), "second Win key-down begins a hold");
    OnLongPressTimer(nullptr, WM_TIMER, s_timer, win.time + 800);
    win.time += 900;
    checks.Expect(HandleKey(WM_KEYUP, win), "releasing a long press does not leak Win to Windows");
    checks.Expect(messages == std::vector<UINT>{WM_APP_LONGPRESS} && inputs.empty(),
                  "a long press sends one mini taskbar request and no native Start tap");

    messages.clear();
    win.time += 100;
    KBDLLHOOKSTRUCT letter{};
    letter.vkCode = 'E';
    letter.time = win.time + 50;
    HandleKey(WM_KEYDOWN, win);
    checks.Expect(HandleKey(WM_KEYDOWN, letter), "the hook replays the Win shortcut as a pair");
    checks.Expect(!HandleKey(WM_KEYUP, win) && messages.empty() && inputs.size() == 2 &&
                      inputs[0].ki.wVk == VK_LWIN && inputs[1].ki.wVk == 'E',
                  "Win+E keeps its native behavior in the hidden-taskbar mode");
}
