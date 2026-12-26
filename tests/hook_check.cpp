#include "checks.h"
#include "../src/common.h"

namespace {

std::vector<UINT> messages;
std::vector<INPUT> inputs;
POINT popupClick{};
int passedMouseEvents = 0;
BOOL WINAPI RecordMessage(HWND, UINT msg, WPARAM wParam, LPARAM lParam) {
    messages.push_back(msg);
    if (msg == app::WM_APP_POPUP_CLICK) popupClick = {static_cast<LONG>(wParam), static_cast<LONG>(lParam)};
    return TRUE;
}
LRESULT WINAPI PassMouseEvent(HHOOK, int, WPARAM, LPARAM) {
    ++passedMouseEvents;
    return 0;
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
#define CallNextHookEx PassMouseEvent
#define SendInput RecordInput
#define GetAsyncKeyState NoModifiers
#define SetTimer FakeTimer
#define KillTimer CancelTimer
#include "../src/hook.cpp"
#undef KillTimer
#undef SetTimer
#undef GetAsyncKeyState
#undef SendInput
#undef CallNextHookEx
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

void CheckPopupMouseHook(Checks& checks) {
    using namespace app;
    MSLLHOOKSTRUCT mouse{};
    mouse.pt = {-41000, 46000};
    auto send = [&](UINT msg) { return MouseProc(HC_ACTION, msg, reinterpret_cast<LPARAM>(&mouse)); };

    send(WM_LBUTTONDOWN);
    checks.Expect(messages.empty() && passedMouseEvents == 1, "outside clicks are only observed while panels are open");
    Hook_WatchPopupClicks(true);
    send(WM_MOUSEMOVE);
    send(WM_LBUTTONUP);
    checks.Expect(send(WM_LBUTTONDOWN) == 0 && messages == std::vector<UINT>{WM_APP_POPUP_CLICK} &&
                      popupClick.x == mouse.pt.x && popupClick.y == mouse.pt.y && passedMouseEvents == 4,
                  "a mouse press reaches the popup and its original recipient with full screen coordinates");

    messages.clear();
    mouse.dwExtraInfo = kHookInputMarker;
    send(WM_RBUTTONDOWN);
    checks.Expect(messages.empty() && passedMouseEvents == 5, "the tray's own injected mouse presses are not outside clicks");
    mouse.dwExtraInfo = 0;
    s_press.state = Press::Pending;
    s_press.vk = VK_RBUTTON;
    checks.Expect(send(WM_RBUTTONDOWN) == 1 && messages.empty() && passedMouseEvents == 5,
                  "a press reserved for a mouse shortcut is not reported as an outside click");
    s_bindTimer = 14;
    TakeBindings();
    OnBindTimer(nullptr, WM_TIMER, 14, 0);
    checks.Expect(s_press.state == Press::Idle && !s_bindTimer && messages.empty(),
                  "reloading bindings clears the press and ignores a stale hold timer");
    Hook_WatchPopupClicks(false);
}
