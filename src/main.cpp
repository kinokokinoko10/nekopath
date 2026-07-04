#include <windows.h>
#include <objbase.h>
#include "watcher.h"
#include "tray.h"
#include "startup.h"

static HWINEVENTHOOK g_hook    = nullptr;
static Watcher       g_watcher;

static void CALLBACK WinEventProc(
    HWINEVENTHOOK, DWORD event, HWND hwnd,
    LONG idObject, LONG idChild, DWORD, DWORD)
{
    if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;
    if (event == EVENT_SYSTEM_FOREGROUND || event == EVENT_SYSTEM_DIALOGSTART)
        g_watcher.OnForeground(hwnd);
}

static void OnToggleEnabled(bool enabled)
{
    g_watcher.SetEnabled(enabled);
}

static void OnToggleStartup(bool enabled)
{
    SetStartupRegistered(enabled);
}

static void OnExit()
{
    // PostQuitMessage は TrayDestroy より後に呼ぶため tray.cpp 側で実行済み
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int)
{
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, L"NekoPath_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        CloseHandle(hMutex);
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    // Hook both FOREGROUND and DIALOGSTART to catch modern dialogs
    // that may not fire FOREGROUND (e.g. packaged app file pickers)
    g_hook = SetWinEventHook(
        EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_DIALOGSTART,
        nullptr, WinEventProc,
        0, 0,
        WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    bool startupRegistered = IsStartupRegistered();

    TrayCallbacks cb = {};
    cb.onToggleEnabled = OnToggleEnabled;
    cb.onToggleStartup = OnToggleStartup;
    cb.onExit          = OnExit;
    TrayInit(hInstance, cb, /*initialEnabled=*/true, startupRegistered);

    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0))
    {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    TrayDestroy();
    if (g_hook) UnhookWinEvent(g_hook);
    CoUninitialize();
    ReleaseMutex(hMutex);
    CloseHandle(hMutex);
    return 0;
}
