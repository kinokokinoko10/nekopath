// NekoPathHelper.dll
//
// Injected into a file dialog's process (via WH_GETMESSAGE hook) so that folder
// navigation can be performed IN-PROCESS. The common file dialog returns its
// IShellBrowser in response to CWM_GETISHELLBROWSER (WM_USER+7), but that
// interface pointer is only valid inside the owning process -- hence this DLL.
// IShellBrowser::BrowseObject then changes the folder instantly, with none of
// the address-bar flicker of the keyboard-driven fallback.

#include <windows.h>
#include <shlobj.h>
#include <stdio.h>
#include "nekopath_ipc.h"

#pragma comment(lib, "shell32.lib")

// CWM_GETISHELLBROWSER: undocumented but long-stable message the common file
// dialog answers with its IShellBrowser*.
static const UINT CWM_GETISHELLBROWSER = WM_USER + 7;

static UINT g_triggerMsg = 0;

// Max times we re-post the trigger to retry on ERROR_BUSY before giving up.
static const int kMaxRetries = 40;

static void Navigate(HWND hDialog, WPARAM retry)
{
    HANDLE hMap = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, NEKOPATH_SHM_NAME);
    if (!hMap) return;

    auto* data = static_cast<NekoNavData*>(
        MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(NekoNavData)));
    if (data && data->status == 0)  // only until a terminal result is set
    {
        IShellBrowser* psb =
            reinterpret_cast<IShellBrowser*>(SendMessageW(hDialog, CWM_GETISHELLBROWSER, 0, 0));
        if (!psb)
        {
            data->status = 2; // no shell browser -> caller falls back
        }
        else
        {
            PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(data->path);
            if (!pidl)
            {
                data->status = 3;
            }
            else
            {
                HRESULT hr = psb->BrowseObject(pidl, SBSP_ABSOLUTE | SBSP_SAMEBROWSER);
                ILFree(pidl);
                if (SUCCEEDED(hr))
                {
                    data->status = 1;
                }
                else if (hr == HRESULT_FROM_WIN32(ERROR_BUSY) && (int)retry < kMaxRetries)
                {
                    // The view is mid-initialisation. We must NOT Sleep here (the
                    // busy state clears on this same UI thread), so re-post the
                    // trigger and let the thread pump other messages before we
                    // try again. Leave status pending.
                    PostMessageW(hDialog, g_triggerMsg, retry + 1, 0);
                }
                else
                {
                    data->status = 4; // genuine failure -> caller falls back
                }
            }
        }
    }
    if (data) UnmapViewOfFile(data);
    CloseHandle(hMap);
}

extern "C" __declspec(dllexport)
LRESULT CALLBACK GetMsgProc(int code, WPARAM wParam, LPARAM lParam)
{
    if (code == HC_ACTION && g_triggerMsg)
    {
        MSG* msg = reinterpret_cast<MSG*>(lParam);
        if (msg && msg->message == g_triggerMsg)
            Navigate(msg->hwnd, msg->wParam);
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hInst);
        g_triggerMsg = RegisterWindowMessageW(NEKOPATH_MSG_NAME);
    }
    return TRUE;
}
