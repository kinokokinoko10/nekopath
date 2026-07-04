#include <windows.h>
#include <string>
#include "inproc_inject.h"
#include "nekopath_ipc.h"

#ifdef _DEBUG
#define DBGLOGF(fmt, ...) do { wchar_t _b[512]; swprintf_s(_b, fmt, __VA_ARGS__); OutputDebugStringW(L"[NekoPath][InProc] "); OutputDebugStringW(_b); OutputDebugStringW(L"\n"); } while(0)
#define DBGLOG(msg) OutputDebugStringW(L"[NekoPath][InProc] " msg L"\n")
#else
#define DBGLOGF(fmt, ...)
#define DBGLOG(msg)
#endif

// Full path to NekoPathHelper.dll sitting next to our exe (LoadLibrary's default
// search would usually find it, but an explicit path is robust regardless of
// the current directory).
static std::wstring HelperDllPath()
{
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring p = exe;
    size_t slash = p.find_last_of(L"\\/");
    if (slash != std::wstring::npos) p.resize(slash + 1);
    p += L"NekoPathHelper.dll";
    return p;
}

bool InjectInProcess(HWND hwndDialog, const std::wstring& path)
{
    // Publish the request in shared memory.
    HANDLE hMap = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                     0, sizeof(NekoNavData), NEKOPATH_SHM_NAME);
    if (!hMap) { DBGLOG(L"CreateFileMapping failed"); return false; }

    auto* data = static_cast<NekoNavData*>(
        MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(NekoNavData)));
    if (!data) { CloseHandle(hMap); DBGLOG(L"MapViewOfFile failed"); return false; }

    ZeroMemory(data, sizeof(NekoNavData));
    wcsncpy_s(data->path, path.c_str(), _TRUNCATE);
    data->status = 0;

    // Load the helper for its module handle + hook proc address.
    HMODULE hHelper = LoadLibraryW(HelperDllPath().c_str());
    if (!hHelper) { UnmapViewOfFile(data); CloseHandle(hMap); DBGLOGF(L"LoadLibrary failed err=%lu", GetLastError()); return false; }

    HOOKPROC proc = reinterpret_cast<HOOKPROC>(GetProcAddress(hHelper, "GetMsgProc"));
    if (!proc) { FreeLibrary(hHelper); UnmapViewOfFile(data); CloseHandle(hMap); DBGLOG(L"GetProcAddress failed"); return false; }

    DWORD tid = GetWindowThreadProcessId(hwndDialog, nullptr);
    HHOOK hook = SetWindowsHookExW(WH_GETMESSAGE, proc, hHelper, tid);
    if (!hook) { FreeLibrary(hHelper); UnmapViewOfFile(data); CloseHandle(hMap); DBGLOGF(L"SetWindowsHookEx failed err=%lu", GetLastError()); return false; }

    // Trigger: the posted message is retrieved by the dialog thread's message
    // loop, the WH_GETMESSAGE hook loads our DLL there and runs the navigation.
    UINT triggerMsg = RegisterWindowMessageW(NEKOPATH_MSG_NAME);
    PostMessageW(hwndDialog, triggerMsg, 0, 0);

    // Poll for the result. Allow enough time for the helper to retry through a
    // transient ERROR_BUSY (view still initialising) before we give up and let
    // the caller fall back.
    bool ok = false;
    for (int i = 0; i < 120; ++i)  // up to ~1.2s
    {
        LONG s = data->status;
        if (s != 0) { ok = (s == 1); break; }
        Sleep(10);
    }

    UnhookWindowsHookEx(hook);
    FreeLibrary(hHelper);
    UnmapViewOfFile(data);
    CloseHandle(hMap);

    DBGLOGF(L"InjectInProcess: %s", ok ? L"success" : L"failed/timeout");
    return ok;
}
