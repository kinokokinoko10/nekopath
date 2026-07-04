#pragma once
#include <windows.h>
#include <shobjidl_core.h>
#include <string>

void InjectPath(HWND hwndDialog, const std::wstring& path);
