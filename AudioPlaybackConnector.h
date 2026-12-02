#pragma once

#include "capture/AudioStreamPlatform.hpp"
#include <functional>
#include <mutex>
#include <deque>
#include <coroutine>

#include "resource.h"

using namespace winrt::Windows::Data::Json;
using namespace winrt::Windows::Devices::Enumeration;
using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::Media::Audio;
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Hosting;
namespace fs = std::filesystem;

constexpr UINT WM_NOTIFYICON = WM_APP + 1;
constexpr UINT WM_CONNECTDEVICE = WM_APP + 2;

HINSTANCE g_hInst;
HWND g_hWnd;
HWND g_hWndXaml;
Canvas g_xamlCanvas = nullptr;
Flyout g_xamlFlyout = nullptr;
MenuFlyout g_xamlMenu = nullptr;
FocusState g_menuFocusState = FocusState::Unfocused;

struct PlaybackSession
{
	DeviceInformation device{ nullptr };
	AudioPlaybackConnection connection{ nullptr };
	bool opening = false;
	bool wasOpened = false;
	std::unique_ptr<apc::audio::AudioStreamPlatform> capture;
	bool captureMuted = false;
	void RestoreCapture(std::wstring const& id)
	{
		if (captureMuted && capture && capture->SetSessionMute(id, false))
			captureMuted = false;
	}
};
using Session = std::shared_ptr<PlaybackSession>;
DWORD g_windowThread;
constexpr UINT WM_PLAYBACK_WORK = WM_APP + 3;
std::mutex g_workMutex;
std::deque<std::function<void()>> g_work;
std::unordered_map<std::wstring, Session> g_audioPlaybackConnections;
HICON g_hIconLight = nullptr;
HICON g_hIconActive = nullptr, g_hIconActiveLight = nullptr;
HICON g_hIconDark = nullptr;
NOTIFYICONDATAW g_nid = {
	.cbSize = sizeof(g_nid),
	.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP,
	.uCallbackMessage = WM_NOTIFYICON,
	.uVersion = NOTIFYICON_VERSION_4
};
NOTIFYICONIDENTIFIER g_niid = {
	.cbSize = sizeof(g_niid)
};
UINT WM_TASKBAR_CREATED = 0;
bool g_reconnect = false;
std::vector<std::wstring> g_lastDevices;

#include "Util.hpp"
#include "I18n.hpp"
#include "SettingsUtil.hpp"
#include "Direct2DSvg.hpp"
