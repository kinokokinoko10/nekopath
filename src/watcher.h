#pragma once
#include <windows.h>
#include <string>

class Watcher
{
public:
    void OnForeground(HWND hwnd);
    void SetEnabled(bool enabled) { m_enabled = enabled; }
    bool IsEnabled() const { return m_enabled; }

private:
    enum class State { Idle, Stage1, Stage2 };

    bool         m_enabled       = true;
    State        m_state         = State::Idle;
    HWND         m_dialogHwnd   = nullptr;
    std::wstring m_savedPath;
    std::wstring m_candidatePath; // path cached from Explorer visits in any state

    static bool IsFileDialog(HWND hwnd);
    static bool IsExplorer(HWND hwnd);
    void Reset();
};
