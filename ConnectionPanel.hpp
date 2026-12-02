#pragma once
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.h>
#include <dwmapi.h>
#include "BundledCable.hpp"
#pragma comment(lib, "dwmapi")

static HWND panelWindow, panelChild;
static DesktopWindowXamlSource panelSource{nullptr};
static StackPanel panelRows{nullptr};
static TextBlock panelTitle{nullptr}, panelSubtitle{nullptr}, panelMessage{nullptr};
static Button panelSwitch{nullptr};
static Flyout receiverFlyout{nullptr};
static StackPanel receiverRows{nullptr};
static TextBlock receiverMessage{nullptr};
static void RefreshPanel();
static bool sendingPage, showOtherReceivers;
static unsigned panelGeneration;
static bool offerCableSetup, cableSetupBusy;
static std::wstring panelError;
static std::vector<DeviceInformation> sources;
static std::vector<ReversePeer> receivers;

static const wchar_t* UI(const wchar_t* zh, const wchar_t* en) {
    return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE ? zh : en;
}

static auto Brush(unsigned rgb) {
    return winrt::Windows::UI::Xaml::Media::SolidColorBrush(
        winrt::Windows::UI::Color{255, BYTE(rgb >> 16), BYTE(rgb >> 8), BYTE(rgb)});
}

static TextBlock PanelText(winrt::hstring const& value, double size, unsigned color) {
    TextBlock text;
    text.Text(value);
    text.FontSize(size);
    text.Foreground(Brush(color));
    text.TextTrimming(TextTrimming::CharacterEllipsis);
    return text;
}

static winrt::fire_and_forget InstallCable() {
    if (cableSetupBusy) co_return;
    cableSetupBusy = true;
    RefreshPanel();
    co_await winrt::resume_background();
    HRESULT result = S_OK;
    bool available = false;
    try {
        bundled_cable::install();
        available = HasReverseVirtualOutput();
    } catch (...) { result = winrt::to_hresult(); }
    if (!(co_await WindowThread{})) co_return;
    cableSetupBusy = false;
    if (SUCCEEDED(result)) {
        offerCableSetup = !available;
        panelError = available ? UI(L"虚拟输出已就绪。",L"Virtual output is ready.") :
            UI(L"安装程序已关闭。完成安装后请按提示重启电脑。",L"Setup closed. Restart Windows if the installer requested it.");
    } else if (result != HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
        panelError = winrt::hresult_error(result).message().c_str();
    }
    RefreshPanel();
}

static bool ReceivingAudio() {
    for (const auto& [id, s] : g_audioPlaybackConnections)
        if (s->wasOpened && !s->opening) return true;
    return false;
}

static void AddDeviceRow(StackPanel const& rows, bool reverse, winrt::hstring const& name, winrt::hstring const& detail,
                         const wchar_t* action, bool active, std::function<void()> click) {
    Grid line;
    for (int i = 0; i < 3; ++i) {
        ColumnDefinition col;
        col.Width(i == 1 ? GridLength{1, GridUnitType::Star} : GridLength{1, GridUnitType::Auto});
        line.ColumnDefinitions().Append(col);
    }
    FontIcon icon;
    icon.Glyph(reverse ? L"\xE8EA" : L"\xE702");
    icon.FontSize(23);
    icon.Foreground(Brush(active ? 0x48dfb4 : 0x6bcdf6));
    Border tile;
    tile.Width(46); tile.Height(46); tile.CornerRadius({10,10,10,10});
    tile.Background(Brush(0x34424f)); tile.Child(icon);
    line.Children().Append(tile);
    StackPanel info;
    info.Margin({14,0,10,0}); info.VerticalAlignment(VerticalAlignment::Center);
    info.Children().Append(PanelText(name, 18, 0xf5f7fb));
    info.Children().Append(PanelText(detail, 12, active ? 0x56deba : 0xa3b4c9));
    Grid::SetColumn(info, 1); line.Children().Append(info);
    Button btn;
    btn.Content(winrt::box_value(action));
    btn.CornerRadius({6,6,6,6}); btn.MinWidth(70); btn.VerticalAlignment(VerticalAlignment::Center);
    btn.Click([click](auto const&, auto const&) { click(); });
    Grid::SetColumn(btn, 2); line.Children().Append(btn);
    Border card;
    card.CornerRadius({10,10,10,10}); card.Padding({14,12,14,12});
    card.Background(Brush(active ? 0x233a39 : 0x2b3038));
    card.BorderThickness({1,1,1,1}); card.BorderBrush(Brush(active ? 0x347e70 : 0x39414d));
    card.Child(line); rows.Children().Append(card);
}

static void FillPanel(bool reverse, StackPanel const& rows, TextBlock const& message) {
    rows.Children().Clear();
    if (reverse) {
        static const wchar_t* formats[] = {L"",L"APC1 · PCM μ-law",L"ADPCM · 196 kb/s",L"ADPCM · 49 kb/s",L"MP3 · 48 kb/s",L"MP3 · 40 kb/s",L"Opus · 48 kb/s",L"Opus · 40 kb/s"};
        if (!reverseActive) {
            Button mode;
            mode.Content(winrt::box_value(preferVirtual ? UI(L"输出：优先仅手机", L"Output: Prefer phone only") : UI(L"输出：电脑和手机", L"Output: Mirror PC")));
            mode.Click([](auto const&, auto const&) { preferVirtual = !preferVirtual; RefreshPanel(); });
            rows.Children().Append(mode);
            if (preferVirtual && (offerCableSetup || cableSetupBusy)) {
                Button setup;
                setup.Content(winrt::box_value(UI(L"安装内置虚拟声卡 · VB-CABLE",L"Install bundled VB-CABLE")));
                setup.IsEnabled(!cableSetupBusy);
                setup.Click([](auto const&, auto const&) { InstallCable(); });
                rows.Children().Append(setup);
            }
        }
        bool others = false;
        for (const auto& peer : receivers) {
            if (!peer.phoneLike && peer.address != reversePeer) {
                others = true;
                if (!showOtherReceivers) continue;
            }
            bool current = reverseActive && reversePeer == peer.address;
            std::wstring detail = peer.displayAddress;
            if (current) detail += std::wstring(L"   ·   ") + (reverseFormat < ARRAYSIZE(formats) && reverseFormat ? formats[reverseFormat] : _(L"Connecting"));
            AddDeviceRow(rows,true,winrt::hstring(peer.name), winrt::hstring(detail), current ? UI(L"停止",L"Stop") : reverseActive ? UI(L"切换",L"Switch") : UI(L"发送",L"Send"), current, [peer, current] {
                if (current) { nextReceiver = 0; StopReversePlayback(); return; }
                if (reverseActive) {
                    nextReceiver = peer.address;
                    panelError = UI(L"正在切换接收设备…",L"Switching receiver…");
                    StopReversePlayback();
                } else {
                    panelError.clear();
                    reverseActive = StartReversePlayback(g_hWnd, peer.address, preferVirtual);
                    reversePeer = reverseActive ? peer.address : 0;
                }
                RefreshPanel();
            });
        }
        if (others) {
            Button more;
            more.Content(winrt::box_value(showOtherReceivers ? UI(L"收起其他设备",L"Hide other devices") : UI(L"其他已配对设备",L"Other paired devices")));
            more.Click([](auto const&,auto const&) { showOtherReceivers = !showOtherReceivers; RefreshPanel(); });
            rows.Children().Append(more);
        }
    } else {
        for (auto const& device : sources) {
            std::wstring id(device.Id());
            auto it = g_audioPlaybackConnections.find(id);
            bool has = it != g_audioPlaybackConnections.end();
            auto detail = has ? (it->second->opening ? _(L"Connecting") : UI(L"已连接 · A2DP 接收",L"Connected · A2DP reception"))
                              : UI(L"已配对 · 接收手机音频",L"Paired · Receive phone audio");
            AddDeviceRow(rows,false,device.Name(), detail, has ? UI(L"断开",L"Disconnect") : UI(L"连接",L"Connect"), has, [device,id] {
                panelError.clear();
                auto entry = g_audioPlaybackConnections.extract(id);
                if (entry) {
                    entry.mapped()->RestoreCapture(id);
                    if (entry.mapped()->connection) entry.mapped()->connection.Close();
                } else SelectDevice(device);
                RefreshPanel();
            });
        }
    }
    message.Text(!panelError.empty() && reverse == sendingPage ? panelError.c_str() : reverse ?
        reverseActive && reverseFormat ? (reverseOutput == ReverseOutput::cable ?
            UI(L"Windows 输出选 CABLE Input 时，声音发往手机。",L"Select CABLE Input in Windows to play on your phone.") :
            reverseOutput == ReverseOutput::steam ?
            UI(L"Windows 输出选 Steam Streaming Speakers 时，声音发往手机。",L"Select Steam Streaming Speakers in Windows to play on your phone.") :
            preferVirtual ? UI(L"虚拟扬声器不可用，正同步播放电脑声音。",L"Virtual speakers unavailable. Mirroring PC audio.") :
            UI(L"镜像中：手机跟随 Windows 默认输出。",L"Mirroring the Windows default output.")) :
        UI(L"先在手机 BlueDuplex 中点「开始接收」，再选择手机发送。",L"Tap Listen in BlueDuplex on your phone before sending.") :
        sources.empty() ? UI(L"未发现音频源。可在蓝牙设置中配对手机。",L"No audio sources found. Pair your phone in Bluetooth settings.") :
        UI(L"要用手机收听电脑？点右上角「连接安卓」。",L"To listen on your phone, choose Connect Android."));
}

static void RefreshPanel() {
    if (g_nid.hWnd) UpdateNotifyIcon();
    if (!panelRows || !IsWindowVisible(panelWindow)) return;
    FillPanel(false,panelRows,panelMessage);
    if (sendingPage) FillPanel(true,receiverRows,receiverMessage);
}

static winrt::fire_and_forget LoadPanelDevices() {
    unsigned generation = ++panelGeneration;
    bool reverse = sendingPage;
    panelError = UI(L"正在读取已配对设备…",L"Loading paired devices…");
    RefreshPanel();
    try {
        if (reverse) {
            co_await winrt::resume_background();
            bool needsSetup = bundled_cable::resource() && !HasReverseVirtualOutput();
            auto list = PairedReceivers();
            if (!(co_await WindowThread{}) || generation != panelGeneration) co_return;
            offerCableSetup = needsSetup;
            receivers = std::move(list);
        } else {
            auto list = co_await DeviceInformation::FindAllAsync(AudioPlaybackConnection::GetDeviceSelector());
            if (!(co_await WindowThread{}) || generation != panelGeneration) co_return;
            sources.clear();
            for (auto const& device : list) sources.push_back(device);
        }
        panelError.clear();
    } catch (...) {
        auto hr = E_FAIL;
        try { throw; } catch (winrt::hresult_error const& e) { hr = e.code(); } catch (...) {}
        PostToWindow([generation,hr] {
            if (generation == panelGeneration) {
                panelError = UI(L"读取设备失败 · ",L"Could not list devices · ");
                panelError += winrt::hresult_error(hr).message().c_str();
                RefreshPanel();
            }
        });
        co_return;
    }
    RefreshPanel();
}

// A non-activating window (e.g. the taskbar) can receive a click without
// sending WM_ACTIVATEAPP. Observe only button-down while the panel is open.
static HHOOK panelClickObserver;
static LRESULT CALLBACK OutsideButton(int code, WPARAM kind, LPARAM info) {
    if (code == HC_ACTION && (kind == WM_LBUTTONDOWN || kind == WM_RBUTTONDOWN ||
            kind == WM_MBUTTONDOWN || kind == WM_XBUTTONDOWN)) {
        DWORD process = 0;
        auto point = reinterpret_cast<const MSLLHOOKSTRUCT*>(info)->pt;
        GetWindowThreadProcessId(WindowFromPoint(point), &process);
        // Keep the secondary XAML flyout interactive. It owns another HWND.
        if (process != GetCurrentProcessId()) PostMessageW(panelWindow, WM_CLOSE, 0, 0);
    }
    return CallNextHookEx(nullptr, code, kind, info);
}

static void DismissPanel(HWND hwnd) {
    if (panelClickObserver) UnhookWindowsHookEx(std::exchange(panelClickObserver, nullptr));
    if (!IsWindowVisible(hwnd)) return;
    ShowWindow(hwnd, SW_HIDE);
    if (sendingPage && receiverFlyout) receiverFlyout.Hide();
}

static LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_CLOSE || (msg == WM_KEYDOWN && w == VK_ESCAPE) || (msg == WM_ACTIVATEAPP && !w)) {
        DismissPanel(hwnd);
        return 0;
    }
    if (msg == WM_SIZE && panelChild) MoveWindow(panelChild,0,0,LOWORD(l),HIWORD(l),TRUE);
    if (msg == WM_DPICHANGED) {
        auto r = reinterpret_cast<RECT*>(l);
        SetWindowPos(hwnd,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER);
        return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

static void ShowConnectionPanel() {
    try {
        if (!panelWindow) {
            WNDCLASSW cls{};
            cls.lpfnWndProc = PanelProc; cls.hInstance = g_hInst;
            cls.hCursor = LoadCursorW(nullptr, IDC_ARROW); cls.lpszClassName = L"BlueDuplexPanel";
            cls.hIcon = LoadIconW(g_hInst,MAKEINTRESOURCEW(IDI_AUDIOPLAYBACKCONNECTOR));
            RegisterClassW(&cls);
            panelWindow = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST,cls.lpszClassName,L"BlueDuplex",WS_POPUP | WS_BORDER,0,0,1,1,nullptr,nullptr,g_hInst,nullptr);
            winrt::check_bool(panelWindow != nullptr);
            int rounded = 2;
            DwmSetWindowAttribute(panelWindow,33,&rounded,sizeof(rounded));
            panelSource = DesktopWindowXamlSource();
            auto native = panelSource.as<IDesktopWindowXamlSourceNative2>();
            winrt::check_hresult(native->AttachToWindow(panelWindow));
            winrt::check_hresult(native->get_WindowHandle(&panelChild));
            using winrt::Windows::UI::Xaml::Markup::XamlReader;
            auto root = XamlReader::Load(LR"(<Grid xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" RequestedTheme="Dark" Background="#1E222A" Padding="22">
<Grid.RowDefinitions><RowDefinition Height="Auto"/><RowDefinition Height="*"/><RowDefinition Height="Auto"/></Grid.RowDefinitions>
<Grid><StackPanel><TextBlock Text="BlueDuplex" Foreground="#91ADC8" FontSize="12"/><TextBlock x:Name="Title" FontSize="26"/><TextBlock x:Name="Subtitle" Foreground="#B1C1D4" Margin="0,4,0,14"/></StackPanel>
<Button x:Name="Switch" HorizontalAlignment="Right" VerticalAlignment="Top" Margin="0,6,0,0" Background="#65C8F3" Foreground="#102238" CornerRadius="8" Padding="16,9"/></Grid>
<ScrollViewer Grid.Row="1" VerticalScrollBarVisibility="Auto"><StackPanel Spacing="12"><StackPanel x:Name="Rows" Spacing="10"/><Border Background="#252A33" Padding="16" CornerRadius="10"><TextBlock x:Name="Message" Foreground="#B3C4D8" TextWrapping="Wrap"/></Border></StackPanel></ScrollViewer>
<Grid Grid.Row="2" Margin="0,12,0,0" BorderThickness="0,1,0,0" BorderBrush="#39404A" Padding="0,12,0,0"><Button x:Name="Settings" HorizontalAlignment="Left" Background="Transparent" Foreground="#74D0FA"/></Grid></Grid>)").as<Grid>();
            panelRows = root.FindName(L"Rows").as<StackPanel>();
            panelTitle = root.FindName(L"Title").as<TextBlock>();
            panelSubtitle = root.FindName(L"Subtitle").as<TextBlock>();
            panelMessage = root.FindName(L"Message").as<TextBlock>();
            panelSwitch = root.FindName(L"Switch").as<Button>();
            panelTitle.Text(UI(L"连接", L"Connect"));
            panelSubtitle.Text(UI(L"手机音频 → 电脑   ·   A2DP",L"Phone audio → PC   ·   A2DP"));
            panelSwitch.Content(winrt::box_value(UI(L"连接安卓  ›",L"Connect Android  ›")));
            auto secondary = XamlReader::Load(LR"(<Grid xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" RequestedTheme="Dark" Background="#222932" CornerRadius="10" Padding="14" Width="330" MaxHeight="360">
<Grid.RowDefinitions><RowDefinition Height="Auto"/><RowDefinition Height="*"/></Grid.RowDefinitions>
<StackPanel><TextBlock x:Name="SendTitle" FontSize="19"/><TextBlock Text="Bluetooth RFCOMM" Foreground="#8AB9D4" Margin="0,3,0,12"/></StackPanel>
<ScrollViewer Grid.Row="1" VerticalScrollBarVisibility="Auto"><StackPanel Spacing="10"><StackPanel x:Name="Devices" Spacing="8"/><TextBlock x:Name="Hint" Foreground="#ACBBD0" TextWrapping="Wrap"/></StackPanel></ScrollViewer></Grid>)").as<Grid>();
            secondary.FindName(L"SendTitle").as<TextBlock>().Text(UI(L"发送电脑音频到安卓", L"Send PC audio to Android"));
            receiverRows = secondary.FindName(L"Devices").as<StackPanel>();
            receiverMessage = secondary.FindName(L"Hint").as<TextBlock>();
            receiverFlyout = Flyout();
            receiverFlyout.Content(secondary);
            receiverFlyout.ShouldConstrainToRootBounds(false);
            receiverFlyout.Placement(winrt::Windows::UI::Xaml::Controls::Primitives::FlyoutPlacementMode::RightEdgeAlignedTop);
            receiverFlyout.Closed([](auto const&, auto const&) {
                sendingPage = false;
                if (IsWindowVisible(panelWindow)) LoadPanelDevices();
            });
            panelSwitch.Click([](auto const&,auto const&) {
                sendingPage = true;
                LoadPanelDevices();
                receiverFlyout.ShowAt(panelSwitch);
            });
            auto settings = root.FindName(L"Settings").as<Button>();
            settings.Content(winrt::box_value(_(L"Bluetooth Settings")));
            settings.Click([](auto const&,auto const&) {winrt::Windows::System::Launcher::LaunchUriAsync(Uri(L"ms-settings:bluetooth"));});
            panelSource.Content(root);
        }
        POINT p; GetCursorPos(&p);
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),&monitor);
        auto r = monitor.rcWork;
        SetWindowPos(panelWindow,HWND_TOPMOST,p.x,p.y,0,0,SWP_NOSIZE | SWP_NOACTIVATE);
        int dpi = GetDpiForWindow(panelWindow);
        int width = (std::min)(LONG(MulDiv(500,dpi,96)),r.right-r.left);
        int height = (std::min)(LONG(MulDiv(410,dpi,96)),r.bottom-r.top);
        SetWindowPos(panelWindow,HWND_TOPMOST,std::clamp<LONG>(p.x-width+24,r.left,r.right-width),std::clamp<LONG>(p.y-height-8,r.top,r.bottom-height),width,height,SWP_SHOWWINDOW);
        ShowWindow(panelChild,SW_SHOW); SetForegroundWindow(panelWindow);
        if (!panelClickObserver) {
            panelClickObserver = SetWindowsHookExW(WH_MOUSE_LL, OutsideButton, g_hInst, 0);
            LOG_LAST_ERROR_IF(!panelClickObserver);
        }
        sendingPage = false; showOtherReceivers = false;
        LoadPanelDevices();
    } catch (...) {
        LOG_CAUGHT_EXCEPTION();
        MessageBoxW(g_hWnd,winrt::hresult_error(winrt::to_hresult()).message().c_str(),L"BlueDuplex",MB_OK|MB_ICONWARNING);
    }
}
