#include "pch.h"
#include "AudioPlaybackConnector.h"
#include "ReversePlayback.h"

static MenuFlyoutItem reverseItem{ nullptr };
static bool reverseActive = false;

LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
void SetupFlyout();
void SetupMenu();
winrt::fire_and_forget ConnectDevice(DevicePicker, std::wstring);
void SetupDevicePicker();
void SetupSvgIcon();
void UpdateNotifyIcon();

// Dispatch through the application's Win32 message loop.
bool PostToWindow(std::function<void()> callback)
{
	std::lock_guard lock(g_workMutex);
	g_work.push_back(std::move(callback));
	if (!PostMessageW(g_hWnd, WM_PLAYBACK_WORK, 0, 0))
	{
		g_work.pop_back();
		return false;
	}
	return true;
}

struct WindowThread
{
	bool queued = true;
	bool await_ready() const noexcept { return GetCurrentThreadId() == g_windowThread; }
	bool await_suspend(std::coroutine_handle<> continuation)
	{
		if (PostToWindow([continuation] { continuation.resume(); })) return true;
		queued = false;
		return false;
	}
	bool await_resume() const noexcept { return queued; }
};

void Trace(wchar_t const* message)
{
	if (!_wgetenv(L"APC_TRACE")) return;
	FILE* out = nullptr;
	if (_wfopen_s(&out, _wgetenv(L"APC_TRACE"), L"a, ccs=UTF-8") == 0)
	{
		fwprintf(out, L"%llu %s\n", GetTickCount64(), message);
		fclose(out);
	}
}

int APIENTRY wWinMain(_In_ HINSTANCE hInstance,
	_In_opt_ HINSTANCE hPrevInstance,
	_In_ LPWSTR    lpCmdLine,
	_In_ int       nCmdShow)
{
	UNREFERENCED_PARAMETER(hPrevInstance);
	UNREFERENCED_PARAMETER(lpCmdLine);
	UNREFERENCED_PARAMETER(nCmdShow);

	wil::unique_handle instance(CreateMutexExW(nullptr, L"Local\\AudioPlaybackConnector-ysc3839", 0, SYNCHRONIZE));
	if (!instance || GetLastError() == ERROR_ALREADY_EXISTS)
		return instance ? EXIT_SUCCESS : EXIT_FAILURE;

	g_hInst = hInstance;

	winrt::init_apartment();

	bool supported = false;
	try
	{
		using namespace winrt::Windows::Foundation::Metadata;

		supported = ApiInformation::IsTypePresent(winrt::name_of<DesktopWindowXamlSource>()) &&
			ApiInformation::IsTypePresent(winrt::name_of<AudioPlaybackConnection>());
	}
	catch (winrt::hresult_error const&)
	{
		supported = false;
		LOG_CAUGHT_EXCEPTION();
	}
	if (!supported)
	{
		TaskDialog(nullptr, nullptr, _(L"Unsupported Operating System"), nullptr, _(L"AudioPlaybackConnector is not supported on this operating system version."), TDCBF_OK_BUTTON, TD_ERROR_ICON, nullptr);
		return EXIT_FAILURE;
	}

	WNDCLASSEXW wcex = {
		.cbSize = sizeof(wcex),
		.lpfnWndProc = WndProc,
		.hInstance = hInstance,
		.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_AUDIOPLAYBACKCONNECTOR)),
		.hCursor = LoadCursorW(nullptr, IDC_ARROW),
		.lpszClassName = L"AudioPlaybackConnector",
		.hIconSm = wcex.hIcon
	};

	RegisterClassExW(&wcex);

	// When parent window size is 0x0 or invisible, the dpi scale of menu is incorrect. Here we set window size to 1x1 and use WS_EX_LAYERED to make window looks like invisible.
	g_hWnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TOPMOST, L"AudioPlaybackConnector", nullptr, WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, hInstance, nullptr);
	FAIL_FAST_LAST_ERROR_IF_NULL(g_hWnd);
	FAIL_FAST_IF_WIN32_BOOL_FALSE(SetLayeredWindowAttributes(g_hWnd, 0, 0, LWA_ALPHA));

	DesktopWindowXamlSource desktopSource;
	auto desktopSourceNative2 = desktopSource.as<IDesktopWindowXamlSourceNative2>();
	winrt::check_hresult(desktopSourceNative2->AttachToWindow(g_hWnd));
	winrt::check_hresult(desktopSourceNative2->get_WindowHandle(&g_hWndXaml));

	g_xamlCanvas = Canvas();
	desktopSource.Content(g_xamlCanvas);

	g_windowThread = GetCurrentThreadId();
	LoadSettings();
	Trace(g_reconnect ? L"Loaded reconnect settings" : L"No reconnect");
	SetupFlyout();
	SetupMenu();
	SetupDevicePicker();
	SetupSvgIcon();

	g_nid.hWnd = g_niid.hWnd = g_hWnd;
	wcscpy_s(g_nid.szTip, _(L"AudioPlaybackConnector"));
	UpdateNotifyIcon();

	WM_TASKBAR_CREATED = RegisterWindowMessageW(L"TaskbarCreated");
	LOG_LAST_ERROR_IF(WM_TASKBAR_CREATED == 0);

	PostMessageW(g_hWnd, WM_CONNECTDEVICE, 0, 0);

	MSG msg;
	while (GetMessageW(&msg, nullptr, 0, 0))
	{
		BOOL processed = FALSE;
		winrt::check_hresult(desktopSourceNative2->PreTranslateMessage(&msg, &processed));
		if (!processed)
		{
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
	}

	return static_cast<int>(msg.wParam);
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_PLAYBACK_WORK:
		{
			std::function<void()> callback;
			{
				std::lock_guard lock(g_workMutex);
				if (g_work.empty()) break;
				callback = std::move(g_work.front());
				g_work.pop_front();
			}
			callback();
		}
		break;
	case WM_REVERSE_DONE:
		JoinReversePlayback();
		reverseActive = false;
		reverseItem.Text(_(L"Send PC audio to Android"));
		if (FAILED(static_cast<HRESULT>(lParam)))
		{
			wchar_t message[240];
			swprintf_s(message, L"Open APC Receiver on your phone, choose this PC, then try again.\nWindows error 0x%08X", static_cast<unsigned>(lParam));
			MessageBoxW(hWnd, message, L"AudioPlaybackConnector", MB_OK | MB_ICONWARNING);
		}
		break;
	case WM_DESTROY:
		StopReversePlayback();
		JoinReversePlayback();
		{
			SaveSettings();
			auto sessions = std::move(g_audioPlaybackConnections);
			for (auto const& entry : sessions)
			{
				auto const& session = entry.second;
				session->RestoreCapture(entry.first);
				if (session->connection) session->connection.Close();
				g_devicePicker.SetDisplayStatus(session->device, {}, DevicePickerDisplayStatusOptions::None);
			}
		}
		Shell_NotifyIconW(NIM_DELETE, &g_nid);
		PostQuitMessage(0);
		break;
	case WM_SETTINGCHANGE:
		if (lParam && CompareStringOrdinal(reinterpret_cast<LPCWCH>(lParam), -1, L"ImmersiveColorSet", -1, TRUE) == CSTR_EQUAL)
		{
			UpdateNotifyIcon();
		}
		break;
	case WM_NOTIFYICON:
		switch (LOWORD(lParam))
		{
		case NIN_SELECT:
		case NIN_KEYSELECT:
		{
			using namespace winrt::Windows::UI::Popups;

			RECT iconRect;
			auto hr = Shell_NotifyIconGetRect(&g_niid, &iconRect);
			if (FAILED(hr))
			{
				LOG_HR(hr);
				break;
			}

			auto dpi = GetDpiForWindow(hWnd);
			Rect rect = {
				static_cast<float>(iconRect.left * USER_DEFAULT_SCREEN_DPI / dpi),
				static_cast<float>(iconRect.top * USER_DEFAULT_SCREEN_DPI / dpi),
				static_cast<float>((iconRect.right - iconRect.left) * USER_DEFAULT_SCREEN_DPI / dpi),
				static_cast<float>((iconRect.bottom - iconRect.top) * USER_DEFAULT_SCREEN_DPI / dpi)
			};

			SetWindowPos(hWnd, HWND_TOPMOST, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), SWP_HIDEWINDOW);
			SetForegroundWindow(hWnd);
			g_devicePicker.Show(rect, Placement::Above);
		}
		break;
		case WM_RBUTTONUP: // Menu activated by mouse click
			g_menuFocusState = FocusState::Pointer;
			break;
		case WM_CONTEXTMENU:
		{
			if (g_menuFocusState == FocusState::Unfocused)
				g_menuFocusState = FocusState::Keyboard;

			auto dpi = GetDpiForWindow(hWnd);
			Point point = {
				static_cast<float>(GET_X_LPARAM(wParam) * USER_DEFAULT_SCREEN_DPI / dpi),
				static_cast<float>(GET_Y_LPARAM(wParam) * USER_DEFAULT_SCREEN_DPI / dpi)
			};

			SetWindowPos(g_hWndXaml, 0, 0, 0, 0, 0, SWP_NOZORDER | SWP_SHOWWINDOW);
			SetWindowPos(g_hWnd, HWND_TOPMOST, 0, 0, 1, 1, SWP_SHOWWINDOW);
			SetForegroundWindow(hWnd);

			g_xamlMenu.ShowAt(g_xamlCanvas, point);
		}
		break;
		}
		break;
	case WM_CONNECTDEVICE:
		if (g_reconnect)
		{
			for (const auto& i : g_lastDevices)
			{
				ConnectDevice(g_devicePicker, i);
			}
			g_lastDevices.clear();
		}
		break;
	default:
		if (WM_TASKBAR_CREATED && message == WM_TASKBAR_CREATED)
		{
			UpdateNotifyIcon();
		}
		return DefWindowProcW(hWnd, message, wParam, lParam);
	}
	return 0;
}

void SetupFlyout()
{
	TextBlock textBlock;
	textBlock.Text(_(L"All connections will be closed.\nExit anyway?"));
	textBlock.Margin({ 0, 0, 0, 12 });

	static CheckBox checkbox;
	checkbox.IsChecked(g_reconnect);
	checkbox.Content(winrt::box_value(_(L"Reconnect on next start")));

	Button button;
	button.Content(winrt::box_value(_(L"Exit")));
	button.HorizontalAlignment(HorizontalAlignment::Right);
	button.Click([](const auto&, const auto&) {
		g_reconnect = checkbox.IsChecked().Value();
		PostMessageW(g_hWnd, WM_CLOSE, 0, 0);
	});

	StackPanel stackPanel;
	stackPanel.Children().Append(textBlock);
	stackPanel.Children().Append(checkbox);
	stackPanel.Children().Append(button);

	Flyout flyout;
	flyout.ShouldConstrainToRootBounds(false);
	flyout.Content(stackPanel);

	g_xamlFlyout = flyout;
}

void SetupMenu()
{
	// https://docs.microsoft.com/en-us/windows/uwp/design/style/segoe-ui-symbol-font
	FontIcon settingsIcon;
	settingsIcon.Glyph(L"\xE713");

	MenuFlyoutItem settingsItem;
	settingsItem.Text(_(L"Bluetooth Settings"));
	settingsItem.Icon(settingsIcon);
	settingsItem.Click([](const auto&, const auto&) {
		winrt::Windows::System::Launcher::LaunchUriAsync(Uri(L"ms-settings:bluetooth"));
	});

	FontIcon closeIcon;
	closeIcon.Glyph(L"\xE8BB");

	MenuFlyoutItem exitItem;
	exitItem.Text(_(L"Exit"));
	exitItem.Icon(closeIcon);
	exitItem.Click([](const auto&, const auto&) {
		if (g_audioPlaybackConnections.size() == 0)
		{
			PostMessageW(g_hWnd, WM_CLOSE, 0, 0);
			return;
		}

		RECT iconRect;
		auto hr = Shell_NotifyIconGetRect(&g_niid, &iconRect);
		if (FAILED(hr))
		{
			LOG_HR(hr);
			return;
		}

		auto dpi = GetDpiForWindow(g_hWnd);

		SetWindowPos(g_hWnd, HWND_TOPMOST, iconRect.left, iconRect.top, 0, 0, SWP_HIDEWINDOW);
		g_xamlCanvas.Width(static_cast<float>((iconRect.right - iconRect.left) * USER_DEFAULT_SCREEN_DPI / dpi));
		g_xamlCanvas.Height(static_cast<float>((iconRect.bottom - iconRect.top) * USER_DEFAULT_SCREEN_DPI / dpi));

		g_xamlFlyout.ShowAt(g_xamlCanvas);
	});

	MenuFlyout menu;
	reverseItem = MenuFlyoutItem();
	reverseItem.Text(_(L"Send PC audio to Android"));
	reverseItem.Click([](auto const&, auto const&) {
		if (reverseActive) { StopReversePlayback(); return; }
		reverseActive = StartReversePlayback(g_hWnd);
		if (reverseActive) reverseItem.Text(_(L"Stop sending PC audio"));
	});
	menu.Items().Append(reverseItem);
	menu.Items().Append(settingsItem);
	menu.Items().Append(exitItem);
	menu.Opened([](const auto& sender, const auto&) {
		auto menuItems = sender.as<MenuFlyout>().Items();
		auto itemsCount = menuItems.Size();
		if (itemsCount > 0)
		{
			menuItems.GetAt(itemsCount - 1).Focus(g_menuFocusState);
		}
		g_menuFocusState = FocusState::Unfocused;
	});
	menu.Closed([](const auto&, const auto&) {
		ShowWindow(g_hWnd, SW_HIDE);
	});

	g_xamlMenu = menu;
}

bool IsCurrent(std::wstring const& id, Session const& session)
{
	auto it = g_audioPlaybackConnections.find(id);
	return it != g_audioPlaybackConnections.end() && it->second == session;
}

winrt::fire_and_forget RecoverCapture(std::wstring id, Session session, AudioPlaybackConnection connection)
{
	using namespace apc::audio;
	AudioStreamRecoveryState state;
	auto delay = AudioStreamRecoveryPolicy::SampleInterval;
	if (!session->capture) session->capture = CreateWindowsAudioStreamPlatform();
	for (;;)
	{
		co_await winrt::resume_after(delay);
		if (!(co_await WindowThread{}) || !IsCurrent(id, session) || session->connection != connection)
			co_return;
		auto sample = session->capture->Observe(id).Sample;
		if (!session->captureMuted && sample.Peak > AudioStreamRecoveryPolicy::SilencePeak)
		{
			Trace(L"Capture audio verified");
			co_return;
		}
		auto decision = AudioStreamRecoveryPolicy::Step(state, sample, std::chrono::steady_clock::now(), false);
		if (decision.Action == AudioStreamAction::Mute && !sample.SessionMuted && !session->captureMuted)
		{
			session->captureMuted = session->capture->SetSessionMute(id, true);
			if (session->captureMuted) Trace(L"Restarting A2DP capture session");
		}
		else if (decision.Action == AudioStreamAction::Unmute || (session->captureMuted && state.Phase != AudioStreamPhase::KickMuted))
		{
			session->RestoreCapture(id);
		}
		delay = decision.NextWake;
	}
}

winrt::fire_and_forget OpenSession(std::wstring id, Session session)
{
	if (session->opening || !IsCurrent(id, session)) co_return;
	session->opening = true;
	auto delay = std::chrono::seconds(2);
	for (;;)
	{
		g_devicePicker.SetDisplayStatus(session->device, _(L"Connecting"), DevicePickerDisplayStatusOptions::ShowProgress | DevicePickerDisplayStatusOptions::ShowDisconnectButton);
		if (session->wasOpened)
		{
			session->RestoreCapture(id);
			if (session->connection)
			{
				try { std::exchange(session->connection, nullptr).Close(); }
				CATCH_LOG();
			}
			co_await winrt::resume_after(delay);
			if (!(co_await WindowThread{}) || !IsCurrent(id, session)) co_return;
			delay = (std::min)(delay * 2, std::chrono::seconds(30));
		}

		std::wstring error;
		bool denied = false;
		try
		{
			auto connection = AudioPlaybackConnection::TryCreateFromId(id);
			if (!connection) winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED));
			session->connection = connection;
			connection.StateChanged([id, weak = std::weak_ptr<PlaybackSession>(session)](auto const& sender, auto const&) {
				bool closed = false;
				try { closed = sender.State() == AudioPlaybackConnectionState::Closed; }
				catch (winrt::hresult_error const&) { return; }
				if (!closed) return;
				PostToWindow([id, weak, sender] {
					auto current = weak.lock();
					if (!current || !IsCurrent(id, current) || current->connection != sender || current->opening) return;
					OpenSession(id, current);
				});
			});
			co_await connection.StartAsync();
			auto result = co_await connection.OpenAsync();
			Trace((L"Open status " + std::to_wstring(int(result.Status()))).c_str());
			switch (result.Status())
			{
			case AudioPlaybackConnectionOpenResultStatus::Success: break;
			case AudioPlaybackConnectionOpenResultStatus::RequestTimedOut: error = _(L"The request timed out"); break;
			case AudioPlaybackConnectionOpenResultStatus::DeniedBySystem: denied = true; error = _(L"The operation was denied by the system"); break;
			default: winrt::throw_hresult(FAILED(result.ExtendedError()) ? static_cast<HRESULT>(result.ExtendedError()) : E_FAIL);
			}
		}
		catch (winrt::hresult_error const& ex) { error = ex.message(); Trace(error.c_str()); }
		if (!(co_await WindowThread{}) || !IsCurrent(id, session)) co_return;
		if (error.empty() && session->connection)
		{
			// OpenAsync may complete before the Opened state notification arrives.
			for (int wait = 0; wait < 12 && session->connection.State() != AudioPlaybackConnectionState::Opened; ++wait)
			{
				co_await winrt::resume_after(std::chrono::milliseconds(250));
				if (!(co_await WindowThread{}) || !IsCurrent(id, session)) co_return;
			}
			if (session->connection.State() == AudioPlaybackConnectionState::Opened)
				break;
			error = _(L"The request timed out");
		}
		Trace(error.c_str());
		if (denied || !session->wasOpened)
		{
			g_audioPlaybackConnections.erase(id);
			if (session->connection) session->connection.Close();
			g_devicePicker.SetDisplayStatus(session->device, error.empty() ? _(L"Unknown error") : error, DevicePickerDisplayStatusOptions::ShowRetryButton);
			co_return;
		}
	}
	Trace(L"Opened");
	session->wasOpened = true;
	session->opening = false;
	RecoverCapture(id, session, session->connection);
	g_devicePicker.SetDisplayStatus(session->device, _(L"Connected"), DevicePickerDisplayStatusOptions::ShowDisconnectButton);
}

void SelectDevice(DeviceInformation const& device)
{
	Trace(device ? L"SelectDevice" : L"No device");
	if (!device) return;
	std::wstring id(device.Id());
	if (g_audioPlaybackConnections.contains(id)) return;
	auto session = std::make_shared<PlaybackSession>();
	session->device = device;
	g_audioPlaybackConnections.emplace(id, session);
	OpenSession(id, session);
}

winrt::fire_and_forget ConnectDevice(DevicePicker, std::wstring id)
{
	try
	{
		auto device = co_await DeviceInformation::CreateFromIdAsync(id);
		if (co_await WindowThread{}) SelectDevice(device);
	}
	CATCH_LOG();
}

void SetupDevicePicker()
{
	g_devicePicker = DevicePicker();
	winrt::check_hresult(g_devicePicker.as<IInitializeWithWindow>()->Initialize(g_hWnd));
	g_devicePicker.Filter().SupportedDeviceSelectors().Append(AudioPlaybackConnection::GetDeviceSelector());
	g_devicePicker.DevicePickerDismissed([](const auto&, const auto&) {
		SetWindowPos(g_hWnd, nullptr, 0, 0, 0, 0, SWP_NOZORDER | SWP_HIDEWINDOW);
	});
	g_devicePicker.DeviceSelected([](const auto&, const auto& args) {
		PostToWindow([device = args.SelectedDevice()] { SelectDevice(device); });
	});
	g_devicePicker.DisconnectButtonClicked([](const auto&, const auto& args) {
		PostToWindow([device = args.Device()] {
			auto entry = g_audioPlaybackConnections.extract(std::wstring(device.Id()));
			if (entry) entry.mapped()->RestoreCapture(entry.key());
			if (entry && entry.mapped()->connection) entry.mapped()->connection.Close();
			g_devicePicker.SetDisplayStatus(device, {}, DevicePickerDisplayStatusOptions::None);
		});
	});
}

void SetupSvgIcon()
{
	auto hRes = FindResourceW(g_hInst, MAKEINTRESOURCEW(1), L"SVG");
	FAIL_FAST_LAST_ERROR_IF_NULL(hRes);

	auto size = SizeofResource(g_hInst, hRes);
	FAIL_FAST_LAST_ERROR_IF(size == 0);

	auto hResData = LoadResource(g_hInst, hRes);
	FAIL_FAST_LAST_ERROR_IF_NULL(hResData);

	auto svgData = reinterpret_cast<const char*>(LockResource(hResData));
	FAIL_FAST_IF_NULL_ALLOC(svgData);

	const std::string_view svg(svgData, size);
	const int width = GetSystemMetrics(SM_CXSMICON), height = GetSystemMetrics(SM_CYSMICON);

	g_hIconLight = SvgTohIcon(svg, width, height, { 0, 0, 0, 1 });
	g_hIconDark = SvgTohIcon(svg, width, height, { 1, 1, 1, 1 });
}

void UpdateNotifyIcon()
{
	DWORD value = 0, cbValue = sizeof(value);
	LOG_IF_WIN32_ERROR(RegGetValueW(HKEY_CURRENT_USER, LR"(Software\Microsoft\Windows\CurrentVersion\Themes\Personalize)", L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &cbValue));
	g_nid.hIcon = value != 0 ? g_hIconLight : g_hIconDark;

	if (!Shell_NotifyIconW(NIM_MODIFY, &g_nid))
	{
		if (Shell_NotifyIconW(NIM_ADD, &g_nid))
		{
			FAIL_FAST_IF_WIN32_BOOL_FALSE(Shell_NotifyIconW(NIM_SETVERSION, &g_nid));
		}
		else
		{
			LOG_LAST_ERROR();
		}
	}
}
