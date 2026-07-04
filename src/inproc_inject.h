#pragma once
#include <windows.h>
#include <string>

// Navigate the file dialog to `path` by injecting NekoPathHelper.dll into the
// dialog's process and calling IShellBrowser::BrowseObject there. Instant and
// flicker-free. Returns true only if the in-process navigation confirmed
// success; on any failure the caller should fall back to another method.
bool InjectInProcess(HWND hwndDialog, const std::wstring& path);
