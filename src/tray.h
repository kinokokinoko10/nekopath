#pragma once
#include <windows.h>

struct TrayCallbacks
{
    void (*onToggleEnabled)(bool enabled);
    void (*onToggleStartup)(bool enabled);
    void (*onExit)();
};

bool TrayInit(HINSTANCE hInstance, TrayCallbacks cb, bool initialEnabled, bool initialStartup);
void TrayDestroy();
void TrayUpdateEnabled(bool enabled);
