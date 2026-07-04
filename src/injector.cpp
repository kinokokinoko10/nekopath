#include <windows.h>
#include <shlwapi.h>
#include <string>
#include "injector.h"
#include "inproc_inject.h"

#pragma comment(lib, "Shlwapi.lib")

#ifdef _DEBUG
#define DBGLOG(msg) OutputDebugStringW(L"[NekoPath][Inject] " msg L"\n")
#define DBGLOGF(fmt, ...) do { wchar_t _buf[512]; swprintf_s(_buf, fmt, __VA_ARGS__); OutputDebugStringW(L"[NekoPath][Inject] "); OutputDebugStringW(_buf); OutputDebugStringW(L"\n"); } while(0)
#else
#define DBGLOG(msg)
#define DBGLOGF(fmt, ...)
#endif

static bool IsClass(HWND hwnd, const wchar_t* cls)
{
    wchar_t buf[64] = {};
    GetClassNameW(hwnd, buf, 64);
    return wcscmp(buf, cls) == 0;
}

struct FindByClass { const wchar_t* cls; HWND result; };

static BOOL CALLBACK FindByClassCb(HWND hwnd, LPARAM lp)
{
    auto* s = reinterpret_cast<FindByClass*>(lp);
    if (IsClass(hwnd, s->cls)) { s->result = hwnd; return FALSE; }
    return TRUE;
}

static HWND FindChildClass(HWND parent, const wchar_t* cls)
{
    FindByClass s = { cls, nullptr };
    EnumChildWindows(parent, FindByClassCb, reinterpret_cast<LPARAM>(&s));
    return s.result;
}

static bool IsDescendantOf(HWND child, HWND ancestor)
{
    for (HWND h = child; h; h = GetParent(h))
        if (h == ancestor) return true;
    return false;
}

// Read another thread's focused control without AttachThreadInput (which can
// disrupt synthetic input delivery).
static HWND ThreadFocus(DWORD tid)
{
    GUITHREADINFO gti = { sizeof(gti) };
    return GetGUIThreadInfo(tid, &gti) ? gti.hwndFocus : nullptr;
}

// Navigate the dialog to `path` through the ADDRESS BAR only.
//
// Why the address bar and not the filename field: the filename field is coupled
// to the OK/Save button. Setting a folder path there and clicking OK works on
// some dialogs but on others (e.g. Notepad's Save As) the click is interpreted
// as an actual Save -- combined with the combo's auto-completion it can resolve
// to an existing file and overwrite it. The address bar, by contrast, is a
// navigation-only control: committing a path there changes the folder and can
// never save a file. It also leaves the suggested filename untouched.
//
// Safety is enforced by focus: we press Ctrl+L to open the address bar edit and
// only send Enter after confirming that the focused control really is that edit.
// If Ctrl+L fails to focus it, we abort WITHOUT sending Enter, so a stray Enter
// can never reach the Save button.
static bool InjectViaAddressBar(HWND hwndDialog, const std::wstring& path)
{
    // The address bar is built slightly after the dialog first becomes
    // foreground, so on a fresh dialog it may not exist on the first look.
    // Wait briefly for it rather than giving up (which would skip navigation).
    HWND abRoot = nullptr;
    for (int i = 0; i < 60; ++i)  // up to ~600ms, checked every 10ms so a
    {                              // ready address bar is found near-instantly
        abRoot = FindChildClass(hwndDialog, L"Address Band Root");
        if (abRoot) break;
        Sleep(10);
    }
    if (!abRoot)
    {
        DBGLOG(L"InjectViaAddressBar: no Address Band Root, abort");
        return false;
    }

    DWORD dialogThread = GetWindowThreadProcessId(hwndDialog, nullptr);

    // We inject on the dialog's own foreground event, so it is already the
    // foreground window and will receive our keystrokes. We deliberately do NOT
    // use AttachThreadInput here: attaching our input queue to the dialog thread
    // was found to stop Ctrl+L from ever reaching some dialogs (e.g. Notepad's
    // Save As). Instead we read the dialog thread's focus via GetGUIThreadInfo,
    // which needs no attach. If the dialog is not actually foreground, Ctrl+L
    // goes elsewhere, the address bar never focuses, and we abort safely.
    if (GetForegroundWindow() != hwndDialog)
    {
        DBGLOG(L"InjectViaAddressBar: dialog not foreground, abort");
        return false;
    }

    auto sendKey = [](WORD vk, bool up) {
        INPUT in = {};
        in.type = INPUT_KEYBOARD; in.ki.wVk = vk;
        in.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
        SendInput(1, &in, sizeof(INPUT));
    };
    // Release any modifier that may still be held (from the shortcut used to
    // open the dialog, or a key the user is leaning on): a stray Shift/Alt would
    // turn our Ctrl+L into Ctrl+Shift+L / Ctrl+Alt+L and not open the address bar.
    auto clearModifiers = [&]() {
        for (WORD vk : { VK_SHIFT, VK_LSHIFT, VK_RSHIFT, VK_MENU, VK_LMENU, VK_RMENU, VK_LWIN, VK_RWIN, VK_CONTROL, VK_LCONTROL, VK_RCONTROL })
            if (GetAsyncKeyState(vk) & 0x8000) sendKey(vk, true);
    };
    auto sendCtrlL = [&]() {
        clearModifiers();           Sleep(8);
        sendKey(VK_CONTROL, false); Sleep(8);
        sendKey('L', false);        Sleep(8);
        sendKey('L', true);         Sleep(8);
        sendKey(VK_CONTROL, true);
    };

    // Ctrl+L opens and focuses the address bar edit. Poll frequently so we react
    // the instant the address bar takes focus -- this keeps the address bar open
    // for the shortest possible time (minimal on-screen flicker). Only send a
    // second Ctrl+L if the first clearly did nothing after a generous wait;
    // spamming Ctrl+L is what makes the address bar visibly open/close/flicker.
    HWND edit = nullptr;
    for (int attempt = 0; attempt < 3 && !edit; ++attempt)
    {
        sendCtrlL();
        for (int i = 0; i < 45; ++i)  // up to ~450ms per attempt, checked every 10ms
        {
            HWND f = ThreadFocus(dialogThread);
            if (f && IsClass(f, L"Edit") && IsDescendantOf(f, abRoot)) { edit = f; break; }
            Sleep(10);
        }
        if (!edit)
        {
            HWND f = ThreadFocus(dialogThread);
            wchar_t fc[64] = {};
            if (f) GetClassNameW(f, fc, 64);
            DBGLOGF(L"InjectViaAddressBar: attempt %d, focus=%p cls=%s", attempt, (void*)f, fc);
        }
    }

    if (!edit)
    {
        // Address bar never took focus -- do NOT send Enter (it could hit Save).
        DBGLOG(L"InjectViaAddressBar: address bar edit not focused, abort (no Enter sent)");
        return false;
    }

    // Set the path without global typing.
    SendMessageW(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(path.c_str()));

    // Re-confirm focus is still the address bar edit right before committing,
    // so Enter is guaranteed to be a navigation, never a Save.
    if (ThreadFocus(dialogThread) != edit)
    {
        DBGLOG(L"InjectViaAddressBar: focus moved before commit, abort (no Enter sent)");
        return false;
    }

    sendKey(VK_RETURN, false); Sleep(8);
    sendKey(VK_RETURN, true);

    DBGLOGF(L"InjectViaAddressBar: navigated to %s", path.c_str());
    return true;
}

void InjectPath(HWND hwndDialog, const std::wstring& path)
{
    if (!IsWindow(hwndDialog) || path.empty())
    {
        DBGLOG(L"InjectPath: invalid hwnd or empty path, abort");
        return;
    }

    // Only navigate to a verified directory. This is a hard safety gate: the
    // injection must never be able to act on a file path.
    if (!PathIsDirectoryW(path.c_str()))
    {
        DBGLOGF(L"InjectPath: not an existing directory, abort path=%s", path.c_str());
        return;
    }

    DBGLOGF(L"InjectPath: hwnd=%p path=%s", (void*)hwndDialog, path.c_str());

    // Preferred: in-process navigation via injected helper DLL. Instant and
    // flicker-free (IShellBrowser::BrowseObject). Falls back to the keyboard
    // address-bar method if injection is not possible (e.g. protected process).
    if (InjectInProcess(hwndDialog, path))
    {
        DBGLOG(L"InjectPath: in-process navigation succeeded");
        return;
    }

    DBGLOG(L"InjectPath: in-process unavailable, falling back to address bar");
    if (InjectViaAddressBar(hwndDialog, path))
        DBGLOG(L"InjectPath: address bar navigation succeeded");
    else
        DBGLOG(L"InjectPath: navigation failed (safe: nothing was saved)");
}
