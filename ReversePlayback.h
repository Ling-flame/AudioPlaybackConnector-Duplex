#pragma once
#include <windows.h>

// Completion is posted to the owning window with an HRESULT in lParam.
constexpr UINT WM_REVERSE_DONE = WM_APP + 4;
bool StartReversePlayback(HWND owner);
void StopReversePlayback();
void JoinReversePlayback();
