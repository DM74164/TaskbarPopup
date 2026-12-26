#include "checks.h"
#include "../src/common.h"

#include <imm.h>

namespace {

const HWND kActive = reinterpret_cast<HWND>(0x7001);
const HWND kFocused = reinterpret_cast<HWND>(0x7002);
const HWND kExternal = reinterpret_cast<HWND>(0x7003);
const HWND kDefaultIme = reinterpret_cast<HWND>(0x7004);
const HIMC kContext = reinterpret_cast<HIMC>(0x7005);
HWND queriedContext = nullptr;
bool nativeMode = false, imeOpen = true;
bool remoteNative = true, remoteOpen = true, remoteIgnoreConversionClear = false;
bool failAfterSet = false, failNextRead = false;
int released = 0, legacyQueries = 0;

DWORD WINAPI WindowThread(HWND hwnd, LPDWORD) {
    return hwnd == kExternal ? GetCurrentThreadId() + 1 : GetCurrentThreadId();
}

BOOL WINAPI FocusedWindow(DWORD thread, PGUITHREADINFO info) {
    if (thread != GetCurrentThreadId()) return FALSE;
    info->hwndActive = kActive;
    info->hwndFocus = kFocused;
    return TRUE;
}

HKL WINAPI ChineseLayout(DWORD) { return reinterpret_cast<HKL>(0x0804); }

HIMC WINAPI InputContext(HWND hwnd) {
    queriedContext = hwnd;
    return hwnd == kFocused ? kContext : nullptr;
}

BOOL WINAPI ReleaseInputContext(HWND hwnd, HIMC imc) {
    if (hwnd != kFocused || imc != kContext) return FALSE;
    ++released;
    return TRUE;
}

BOOL WINAPI ConversionStatus(HIMC, LPDWORD conversion, LPDWORD sentence) {
    if (conversion) *conversion = nativeMode ? IME_CMODE_NATIVE : 0;
    if (sentence) *sentence = 0;
    return TRUE;
}

BOOL WINAPI OpenStatus(HIMC) { return imeOpen; }

BOOL WINAPI SetConversion(HIMC, DWORD conversion, DWORD) {
    nativeMode = (conversion & IME_CMODE_NATIVE) != 0;
    return TRUE;
}

BOOL WINAPI SetOpen(HIMC, BOOL open) {
    imeOpen = open != FALSE;
    return TRUE;
}

HWND WINAPI DefaultIme(HWND window) { return window == kExternal ? kDefaultIme : nullptr; }

LRESULT WINAPI LegacyIme(HWND hwnd, UINT msg, WPARAM command, LPARAM param, UINT, UINT, PDWORD_PTR result) {
    if (hwnd != kDefaultIme || msg != WM_IME_CONTROL) return 0;
    if (command == 1) {
        ++legacyQueries;
        *result = remoteNative ? IME_CMODE_NATIVE : 0;
        return 1;
    }
    if (command == 5) {
        if (failNextRead) {
            failNextRead = false;
            return 0;
        }
        ++legacyQueries;
        *result = remoteOpen ? 1 : 0;
        return 1;
    }
    if (command == 2) {
        failNextRead = failAfterSet;
        if (!remoteIgnoreConversionClear || (param & IME_CMODE_NATIVE)) remoteNative = (param & IME_CMODE_NATIVE) != 0;
        *result = 0;
        return 1;
    }
    if (command == 6) {
        remoteOpen = param != 0;
        *result = 0;
        return 1;
    }
    return 0;
}

}  // namespace

#define GetWindowThreadProcessId WindowThread
#define GetGUIThreadInfo FocusedWindow
#define GetKeyboardLayout ChineseLayout
#define ImmGetContext InputContext
#define ImmReleaseContext ReleaseInputContext
#define ImmGetConversionStatus ConversionStatus
#define ImmGetOpenStatus OpenStatus
#define ImmSetConversionStatus SetConversion
#define ImmSetOpenStatus SetOpen
#define ImmGetDefaultIMEWnd DefaultIme
#define SendMessageTimeoutW LegacyIme
#include "../src/indicators.cpp"
#undef SendMessageTimeoutW
#undef ImmGetDefaultIMEWnd
#undef ImmSetOpenStatus
#undef ImmSetConversionStatus
#undef ImmGetOpenStatus
#undef ImmGetConversionStatus
#undef ImmReleaseContext
#undef ImmGetContext
#undef GetKeyboardLayout
#undef GetGUIThreadInfo
#undef GetWindowThreadProcessId

void CheckImeContext(Checks& checks) {
    using namespace app;
    const auto english = Ime_Get(kActive);
    checks.Expect(english.label == L"英" && english.canToggle && queriedContext == kFocused && released == 1,
                  "read the focused child window's local input context");
    checks.Expect(Ime_Toggle(kActive) && Ime_Get(kActive).label == L"中", "switch the locally focused context to Chinese");
    const int localReleases = released;
    checks.Expect(Ime_Get(kExternal).label == L"中" && legacyQueries == 2 && released == localReleases,
                  "a foreign thread uses the default IME window without borrowing a local context");
    remoteIgnoreConversionClear = true;
    failAfterSet = true;
    checks.Expect(!Ime_Toggle(kExternal) && remoteOpen, "a failed verification must not force the remote IME closed");
    failAfterSet = false;
    checks.Expect(Ime_Toggle(kExternal) && !remoteOpen && Ime_Get(kExternal).label == L"英",
                  "foreign IME toggle falls back to IMC_SETOPENSTATUS(0) when clearing NATIVE is ignored");
    remoteIgnoreConversionClear = false;
    checks.Expect(Ime_Toggle(kExternal) && remoteOpen && Ime_Get(kExternal).label == L"中",
                  "foreign IME toggle re-opens native mode cleanly");
}
