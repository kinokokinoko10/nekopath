#include <windows.h>
#include "watcher.h"
#include "explorer_path.h"
#include "injector.h"

#ifdef _DEBUG
#define DBGLOG(msg) OutputDebugStringW(L"[NekoPath][Watch] " msg L"\n")
#define DBGLOGF(fmt, ...) do { wchar_t _buf[512]; swprintf_s(_buf, fmt, __VA_ARGS__); OutputDebugStringW(L"[NekoPath][Watch] "); OutputDebugStringW(_buf); OutputDebugStringW(L"\n"); } while(0)
#else
#define DBGLOG(msg)
#define DBGLOGF(fmt, ...)
#endif

bool Watcher::IsFileDialog(HWND hwnd)
{
    if (!IsWindow(hwnd)) return false;

    wchar_t cls[64] = {};
    GetClassNameW(hwnd, cls, 64);
    if (wcscmp(cls, L"#32770") != 0) return false;

    // Check title first: exclude confirmation/overwrite dialogs regardless of child controls.
    // U+78BA = confirm(kakumin), U+4E0A = overwrite(uwagaki)
    wchar_t title[128] = {};
    GetWindowTextW(hwnd, title, 128);
    bool isConfirm = wcsstr(title, L"Confirm") != nullptr ||
                     wcschr(title, (wchar_t)0x78BA) != nullptr;
    if (isConfirm)
    {
        DBGLOGF(L"IsFileDialog: hwnd=%p rejected as confirmation dialog title=%s", (void*)hwnd, title);
        return false;
    }

    if (FindWindowExW(hwnd, nullptr, L"DirectUIHWND", nullptr))
    {
        DBGLOGF(L"IsFileDialog: hwnd=%p matched via DirectUIHWND title=%s", (void*)hwnd, title);
        return true;
    }
    if (GetDlgItem(hwnd, 0x047C))
    {
        DBGLOGF(L"IsFileDialog: hwnd=%p matched via legacy edit 0x047C", (void*)hwnd);
        return true;
    }
    if (FindWindowExW(hwnd, nullptr, L"ComboBoxEx32", nullptr))
    {
        DBGLOGF(L"IsFileDialog: hwnd=%p matched via ComboBoxEx32", (void*)hwnd);
        return true;
    }

    // Fallback: title contains save/open keywords
    // U+4FDD (ho=save), U+958B (kai=open)
    if (wcsstr(title, L"Save") || wcsstr(title, L"Open") ||
        wcschr(title, (wchar_t)0x4FDD) ||
        wcschr(title, (wchar_t)0x958B))
    {
        DBGLOGF(L"IsFileDialog: hwnd=%p matched via title=%s", (void*)hwnd, title);
        return true;
    }

    DBGLOGF(L"IsFileDialog: hwnd=%p #32770 no match title=%s", (void*)hwnd, title);
    return false;
}

// Map any Explorer-related window to its top-level frame (CabinetWClass).
// Switching to a Win11 tabbed Explorer sometimes raises a foreground event for
// the active tab (ShellTabWindowClass) rather than the frame, so we accept both
// and normalise to the frame that GetExplorerPath expects.
static HWND ExplorerFrame(HWND hwnd)
{
    wchar_t cls[64] = {};
    GetClassNameW(hwnd, cls, 64);
    if (wcscmp(cls, L"CabinetWClass") == 0)        return hwnd;
    if (wcscmp(cls, L"ShellTabWindowClass") == 0)  return GetAncestor(hwnd, GA_ROOT);
    return nullptr;
}

bool Watcher::IsExplorer(HWND hwnd)
{
    return ExplorerFrame(hwnd) != nullptr;
}

void Watcher::Reset()
{
    m_state      = State::Idle;
    m_dialogHwnd = nullptr;
    m_savedPath.clear();
    // m_candidatePath is intentionally NOT cleared on reset
    // so it remains available for the next dialog that opens
    DBGLOG(L"Reset");
}

// Resolve the folder to inject. We re-query the last Explorer's CURRENT folder
// live, because the user typically focuses Explorer and *then* navigates to the
// target inside it -- and in-Explorer navigation raises no foreground event, so
// the value cached at focus time is stale. Fall back to the cached path if the
// live query fails (Explorer closed, virtual folder, etc.).
std::wstring Watcher::ResolveTargetPath()
{
    if (m_lastExplorerFrame && IsWindow(m_lastExplorerFrame))
    {
        std::wstring live = GetExplorerPath(m_lastExplorerFrame);
        if (!live.empty())
        {
            DBGLOGF(L"ResolveTargetPath: live=%s", live.c_str());
            return live;
        }
    }
    return m_candidatePath;
}

void Watcher::OnForeground(HWND hwnd)
{
    if (!m_enabled) return;

    wchar_t dbgCls[64] = {};
    wchar_t dbgTitle[128] = {};
    GetClassNameW(hwnd, dbgCls, 64);
    GetWindowTextW(hwnd, dbgTitle, 128);
    DBGLOGF(L"OnForeground: hwnd=%p class=%s title=%s state=%d", (void*)hwnd, dbgCls, dbgTitle, (int)m_state);

    // Always cache Explorer path regardless of current state.
    // This handles the "Explorer first, then dialog" workflow, and accepts both
    // the frame (CabinetWClass) and the active tab (ShellTabWindowClass).
    if (HWND frame = ExplorerFrame(hwnd))
    {
        m_lastExplorerFrame = frame;
        std::wstring path = GetExplorerPath(frame);
        if (!path.empty())
        {
            m_candidatePath = path;
            DBGLOGF(L"OnForeground: cached candidate path=%s", path.c_str());
        }
    }

    if (m_state != State::Idle && m_dialogHwnd && !IsWindow(m_dialogHwnd))
    {
        DBGLOG(L"OnForeground: dialog gone, reset");
        Reset();
    }

    switch (m_state)
    {
    case State::Idle:
        if (IsFileDialog(hwnd))
        {
            m_dialogHwnd = hwnd;
            if (!m_candidatePath.empty())
            {
                // Explorer was visited before the dialog opened: inject the
                // Explorer's current folder immediately.
                std::wstring target = ResolveTargetPath();
                DBGLOGF(L"OnForeground: Idle dialog detected, injecting path=%s", target.c_str());
                InjectPath(m_dialogHwnd, target);
                m_candidatePath.clear();
                Reset();
            }
            else
            {
                m_state = State::Stage1;
                DBGLOGF(L"OnForeground: Idle->Stage1 dialog=%p", (void*)hwnd);
            }
        }
        break;

    case State::Stage1:
        if (hwnd == m_dialogHwnd)
        {
            DBGLOG(L"OnForeground: Stage1, same dialog refocused");
        }
        else if (IsExplorer(hwnd))
        {
            // Path already cached above; use it
            if (!m_candidatePath.empty())
            {
                m_savedPath = m_candidatePath;
                m_state     = State::Stage2;
                DBGLOGF(L"OnForeground: Stage1->Stage2 path=%s", m_savedPath.c_str());
            }
        }
        else if (IsFileDialog(hwnd))
        {
            m_dialogHwnd = hwnd;
            m_savedPath.clear();
            DBGLOGF(L"OnForeground: Stage1 switched to new dialog=%p", (void*)hwnd);
        }
        break;

    case State::Stage2:
        if (hwnd == m_dialogHwnd)
        {
            std::wstring target = ResolveTargetPath();
            DBGLOGF(L"OnForeground: Stage2 inject path=%s", target.c_str());
            InjectPath(m_dialogHwnd, target);
            Reset();
        }
        else if (IsExplorer(hwnd))
        {
            if (!m_candidatePath.empty())
            {
                m_savedPath = m_candidatePath;
                DBGLOGF(L"OnForeground: Stage2 updated path=%s", m_savedPath.c_str());
            }
        }
        else if (IsFileDialog(hwnd))
        {
            m_dialogHwnd = hwnd;
            DBGLOGF(L"OnForeground: Stage2 switched dialog=%p", (void*)hwnd);
        }
        break;
    }
}
