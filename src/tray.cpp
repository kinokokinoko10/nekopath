#include <windows.h>
#include <shellapi.h>
#include "tray.h"
#include "../resource.h"

static const UINT   WM_TRAYICON = WM_USER + 1;
static const UINT   TRAY_UID    = 1;
static const WCHAR* kWndClass   = L"NekoPathMsg";
static const WCHAR* kAppTitle   = L"NekoPath";

static const int IDM_ENABLED = 2001;
static const int IDM_STARTUP  = 2002;
static const int IDM_EXIT     = 2003;

// 有効           = enabled
// スタートアップ登録 = startup registration
// 終了           = exit
static const WCHAR kLabelEnabled[] = { 0x6709, 0x52b9, 0 };
static const WCHAR kLabelStartup[] = { 0x30b9, 0x30bf, 0x30fc, 0x30c8, 0x30a2, 0x30c3, 0x30d7, 0x767b, 0x9332, 0 };
static const WCHAR kLabelExit[]    = { 0x7d42, 0x4e86, 0 };

static HINSTANCE      g_hInstance = nullptr;
static HWND           g_hwnd      = nullptr;
static NOTIFYICONDATA g_nid       = {};
static TrayCallbacks  g_cb        = {};
static bool           g_enabled   = true;
static bool           g_startup   = false;

static HICON LoadTrayIcon()
{
    return static_cast<HICON>(LoadImageW(
        g_hInstance, MAKEINTRESOURCEW(IDI_NEKOPATH),
        IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
}

static void UpdateTooltip()
{
    const wchar_t* tip = g_enabled ? L"NekoPath [ON]" : L"NekoPath [OFF]";
    wcsncpy_s(g_nid.szTip, tip, _countof(g_nid.szTip));
    g_nid.hIcon = LoadTrayIcon();
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

static void ShowContextMenu(HWND hwnd)
{
    HMENU hMenu = CreatePopupMenu();
    AppendMenuW(hMenu, MF_STRING | MF_GRAYED, 0, kAppTitle);
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);

    UINT enabledFlag = g_enabled ? (MF_STRING | MF_CHECKED) : MF_STRING;
    AppendMenuW(hMenu, enabledFlag, IDM_ENABLED, kLabelEnabled);

    UINT startupFlag = g_startup ? (MF_STRING | MF_CHECKED) : MF_STRING;
    AppendMenuW(hMenu, startupFlag, IDM_STARTUP, kLabelStartup);

    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, IDM_EXIT, kLabelExit);

    SetForegroundWindow(hwnd);
    POINT pt;
    GetCursorPos(&pt);
    TrackPopupMenu(hMenu, TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(hMenu);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_TRAYICON)
    {
        // VERSION_4: イベント種別は LOWORD(lParam)、アイコンIDは HIWORD(lParam)
        switch (LOWORD(lParam))
        {
        case WM_CONTEXTMENU:
        case WM_RBUTTONUP:
            ShowContextMenu(hwnd);
            break;
        case WM_LBUTTONDBLCLK:
            g_enabled = !g_enabled;
            if (g_cb.onToggleEnabled) g_cb.onToggleEnabled(g_enabled);
            UpdateTooltip();
            break;
        }
        return 0;
    }

    if (msg == WM_COMMAND)
    {
        switch (LOWORD(wParam))
        {
        case IDM_ENABLED:
            g_enabled = !g_enabled;
            if (g_cb.onToggleEnabled) g_cb.onToggleEnabled(g_enabled);
            UpdateTooltip();
            break;
        case IDM_STARTUP:
            g_startup = !g_startup;
            if (g_cb.onToggleStartup) g_cb.onToggleStartup(g_startup);
            break;
        case IDM_EXIT:
            if (g_cb.onExit) g_cb.onExit();
            PostQuitMessage(0);
            break;
        }
        return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool TrayInit(HINSTANCE hInstance, TrayCallbacks cb, bool initialEnabled, bool initialStartup)
{
    g_hInstance = hInstance;
    g_cb        = cb;
    g_enabled = initialEnabled;
    g_startup = initialStartup;

    WNDCLASSEXW wc   = {};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInstance;
    wc.lpszClassName = kWndClass;
    if (!RegisterClassExW(&wc)) return false;

    g_hwnd = CreateWindowExW(0, kWndClass, kWndClass, 0,
        0, 0, 0, 0, HWND_MESSAGE, nullptr, hInstance, nullptr);
    if (!g_hwnd) return false;

    g_nid.cbSize           = sizeof(g_nid);
    g_nid.hWnd             = g_hwnd;
    g_nid.uID              = TRAY_UID;
    g_nid.uFlags           = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon            = LoadTrayIcon();
    wcsncpy_s(g_nid.szTip, L"NekoPath [ON]", _countof(g_nid.szTip));
    Shell_NotifyIconW(NIM_ADD, &g_nid);

    // Windows 10/11 で右クリック・バルーン通知を正しく動作させるために必要
    g_nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &g_nid);

    return true;
}

void TrayDestroy()
{
    Shell_NotifyIconW(NIM_DELETE, &g_nid);
    if (g_hwnd) DestroyWindow(g_hwnd);
}

void TrayUpdateEnabled(bool enabled)
{
    g_enabled = enabled;
    UpdateTooltip();
}
