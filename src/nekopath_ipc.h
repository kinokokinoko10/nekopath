#pragma once
#include <windows.h>

// Contract shared between NekoPath.exe and NekoPathHelper.dll.
//
// The helper DLL is injected into the file dialog's process and navigates it
// in-process via IShellBrowser::BrowseObject (instant, no visual artifact).
// The two sides communicate through a named shared-memory block and a
// system-wide registered window message.

// Named file mapping carrying the request. "Local\" scope is enough because the
// dialog runs in the same user session.
#define NEKOPATH_SHM_NAME  L"Local\\NekoPath_Nav_Shm_v1"

// RegisterWindowMessage name. Posting this message to the dialog triggers the
// injected hook to perform the navigation.
#define NEKOPATH_MSG_NAME  L"NekoPath_Nav_Trigger_v1"

struct NekoNavData
{
    wchar_t     path[1024];  // target folder (absolute)
    volatile LONG status;    // 0 = pending, 1 = success, 2 = failed
};
