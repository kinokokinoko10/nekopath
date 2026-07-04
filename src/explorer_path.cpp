#include <windows.h>
#include <ole2.h>
#include <exdisp.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <string>
#include "explorer_path.h"

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shlwapi.lib")

#ifdef _DEBUG
#define DBGLOG(msg) OutputDebugStringW(L"[NekoPath][ExplPath] " msg L"\n")
#define DBGLOGF(fmt, ...) do { wchar_t _buf[512]; swprintf_s(_buf, fmt, __VA_ARGS__); OutputDebugStringW(L"[NekoPath][ExplPath] "); OutputDebugStringW(_buf); OutputDebugStringW(L"\n"); } while(0)
#else
#define DBGLOG(msg)
#define DBGLOGF(fmt, ...)
#endif

template<typename T>
struct ComPtr
{
    T* p = nullptr;
    ~ComPtr() { if (p) p->Release(); }
    T* operator->() const { return p; }
    operator bool() const { return p != nullptr; }
};

static std::wstring PathFromUrl(IWebBrowser2* browser)
{
    BSTR url = nullptr;
    if (FAILED(browser->get_LocationURL(&url)) || !url)
    {
        DBGLOG(L"PathFromUrl: get_LocationURL failed");
        return {};
    }

    wchar_t path[MAX_PATH] = {};
    DWORD len = MAX_PATH;
    std::wstring result;
    if (SUCCEEDED(PathCreateFromUrlW(url, path, &len, 0)))
    {
        result = path;
        DBGLOGF(L"PathFromUrl: ok path=%s", path);
    }
    else
    {
        DBGLOGF(L"PathFromUrl: PathCreateFromUrlW failed url=%s", url);
    }

    SysFreeString(url);
    return result;
}

static std::wstring PathFromPidl(IWebBrowser2* browser)
{
    ComPtr<IServiceProvider> sp;
    if (FAILED(browser->QueryInterface(IID_IServiceProvider, (void**)&sp.p)))
    {
        DBGLOG(L"PathFromPidl: QI IServiceProvider failed");
        return {};
    }

    ComPtr<IShellBrowser> shellBrowser;
    if (FAILED(sp->QueryService(SID_STopLevelBrowser, IID_IShellBrowser, (void**)&shellBrowser.p)))
    {
        DBGLOG(L"PathFromPidl: QueryService IShellBrowser failed");
        return {};
    }

    ComPtr<IShellView> shellView;
    if (FAILED(shellBrowser->QueryActiveShellView(&shellView.p)))
    {
        DBGLOG(L"PathFromPidl: QueryActiveShellView failed");
        return {};
    }

    ComPtr<IFolderView2> folderView;
    if (FAILED(shellView->QueryInterface(IID_IFolderView2, (void**)&folderView.p)))
    {
        DBGLOG(L"PathFromPidl: QI IFolderView2 failed");
        return {};
    }

    ComPtr<IPersistFolder2> persist;
    if (FAILED(folderView->GetFolder(IID_IPersistFolder2, (void**)&persist.p)))
    {
        DBGLOG(L"PathFromPidl: GetFolder IPersistFolder2 failed");
        return {};
    }

    LPITEMIDLIST pidl = nullptr;
    if (FAILED(persist->GetCurFolder(&pidl)) || !pidl)
    {
        DBGLOG(L"PathFromPidl: GetCurFolder failed");
        return {};
    }

    wchar_t path[MAX_PATH] = {};
    std::wstring result;
    if (SHGetPathFromIDListW(pidl, path))
    {
        result = path;
        DBGLOGF(L"PathFromPidl: ok path=%s", path);
    }
    else
    {
        DBGLOG(L"PathFromPidl: SHGetPathFromIDListW failed (virtual folder?)");
    }

    CoTaskMemFree(pidl);
    return result;
}

// Return the top-level frame window that owns this browser's tab.
// On Windows 11 the tab lives inside a ShellTabWindowClass child of the
// CabinetWClass frame, so IWebBrowser2::get_HWND may report the tab rather
// than the frame. Mapping through IShellBrowser::GetWindow + GetAncestor
// gives the frame regardless of OS version.
static HWND FrameWindowOf(IWebBrowser2* browser, HWND* outTabWnd)
{
    if (outTabWnd) *outTabWnd = nullptr;

    ComPtr<IServiceProvider> sp;
    if (SUCCEEDED(browser->QueryInterface(IID_IServiceProvider, (void**)&sp.p)))
    {
        ComPtr<IShellBrowser> shellBrowser;
        if (SUCCEEDED(sp->QueryService(SID_STopLevelBrowser, IID_IShellBrowser, (void**)&shellBrowser.p)))
        {
            HWND tabWnd = nullptr;
            if (SUCCEEDED(shellBrowser->GetWindow(&tabWnd)) && tabWnd)
            {
                if (outTabWnd) *outTabWnd = tabWnd;
                return GetAncestor(tabWnd, GA_ROOT);
            }
        }
    }

    // Fallback to the legacy path if the service route is unavailable
    HWND hwnd = nullptr;
    browser->get_HWND(reinterpret_cast<SHANDLE_PTR*>(&hwnd));
    if (outTabWnd) *outTabWnd = hwnd;
    return hwnd ? GetAncestor(hwnd, GA_ROOT) : nullptr;
}

std::wstring GetExplorerPath(HWND hwndExplorer)
{
    DBGLOGF(L"GetExplorerPath: hwnd=%p", (void*)hwndExplorer);

    ComPtr<IShellWindows> shellWindows;
    HRESULT hr = CoCreateInstance(CLSID_ShellWindows, nullptr,
        CLSCTX_ALL, IID_IShellWindows, (void**)&shellWindows.p);
    if (FAILED(hr))
    {
        DBGLOGF(L"GetExplorerPath: CoCreateInstance failed hr=0x%08X", (unsigned)hr);
        return {};
    }

    long count = 0;
    shellWindows->get_Count(&count);
    DBGLOGF(L"GetExplorerPath: shell window count=%ld", count);

    // On Win11 a single frame owns multiple tabs (one IShellWindows entry each);
    // only the active tab's window is visible. Prefer the visible tab, but keep
    // the first frame match as a fallback for single-tab / older layouts.
    ComPtr<IWebBrowser2> fallback;

    for (long i = 0; i < count; ++i)
    {
        VARIANT vi = {};
        vi.vt   = VT_I4;
        vi.lVal = i;

        ComPtr<IDispatch> disp;
        if (FAILED(shellWindows->Item(vi, &disp.p))) continue;

        ComPtr<IWebBrowser2> browser;
        if (FAILED(disp->QueryInterface(IID_IWebBrowser2, (void**)&browser.p))) continue;

        HWND tabWnd = nullptr;
        HWND frame  = FrameWindowOf(browser.p, &tabWnd);
        DBGLOGF(L"GetExplorerPath: index=%ld tab=%p frame=%p visible=%d",
                i, (void*)tabWnd, (void*)frame, tabWnd ? IsWindowVisible(tabWnd) : 0);
        if (frame != hwndExplorer) continue;

        if (tabWnd && !IsWindowVisible(tabWnd))
        {
            // Inactive tab of the target frame — remember it only if we have nothing yet
            if (!fallback.p) { fallback.p = browser.p; browser.p = nullptr; }
            continue;
        }

        DBGLOGF(L"GetExplorerPath: matched active tab index=%ld", i);
        std::wstring path = PathFromUrl(browser.p);
        if (path.empty())
        {
            DBGLOG(L"GetExplorerPath: URL method failed, trying PIDL");
            path = PathFromPidl(browser.p);
        }
        if (!path.empty()) return path;
    }

    if (fallback.p)
    {
        DBGLOG(L"GetExplorerPath: no visible tab matched, using fallback frame match");
        std::wstring path = PathFromUrl(fallback.p);
        if (path.empty()) path = PathFromPidl(fallback.p);
        if (!path.empty()) return path;
    }

    DBGLOGF(L"GetExplorerPath: hwnd=%p not found in IShellWindows", (void*)hwndExplorer);
    return {};
}
