#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2bth.h>
#include <windows.h>
#include <bluetoothapis.h>
#include <commctrl.h>
#include <string>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>
#include "ReversePlayback.h"
#include "LiveAudio.h"
#include "HeadphoneMusic.h"
#ifdef APC_WITH_OPUS
#include "HeadphoneOpus.h"
#endif
#include <deque>
#include <cstring>

#pragma comment(lib, "Ws2_32.lib")
#pragma comment(lib, "Bthprops.lib")
#pragma comment(lib, "Ole32.lib")

namespace {
using Microsoft::WRL::ComPtr;
constexpr GUID serviceId{0xf02058d3,0xc548,0x47d4,{0x8b,0xff,0xc6,0x69,0x35,0xea,0xa7,0x23}};
constexpr DWORD rate = 32000;
std::atomic_bool stopping{false};
std::thread worker;

void Check(HRESULT hr) { if (FAILED(hr)) throw hr; }
void SocketError(int code) { throw HRESULT_FROM_WIN32(code); }

struct Socket {
    SOCKET value = INVALID_SOCKET;
    ~Socket() { if (value != INVALID_SOCKET) closesocket(value); }
};

// Poll in short intervals so that Stop also cancels a pending connect or send.
void WaitWritable(SOCKET socket, DWORD timeout) {
    const auto deadline = GetTickCount64() + timeout;
    for (;;) {
        if (stopping) throw E_ABORT;
        fd_set writeSet{}, errorSet{};
        FD_SET(socket, &writeSet);
        FD_SET(socket, &errorSet);
        timeval interval{0, 100000};
        int count = select(0, nullptr, &writeSet, &errorSet, &interval);
        if (count == SOCKET_ERROR) SocketError(WSAGetLastError());
        if (count > 0) {
            int error = 0, size = sizeof(error);
            if (getsockopt(socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size)) SocketError(WSAGetLastError());
            if (error) SocketError(error);
            return;
        }
        if (GetTickCount64() >= deadline) SocketError(WSAETIMEDOUT);
    }
}

void SendAll(SOCKET socket, const char* bytes, int size) {
    while (size > 0) {
        if (stopping) throw E_ABORT;
        int sent = send(socket, bytes, size, 0);
        if (sent == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) {
            WaitWritable(socket, 3000);
            continue;
        }
        if (sent <= 0) SocketError(sent ? WSAGetLastError() : WSAECONNRESET);
        bytes += sent;
        size -= sent;
    }
}

// G.711 mu-law encodes one signed PCM sample as one octet.
uint8_t EncodeSample(int sample) {
    const int sign = sample < 0 ? 0x80 : 0;
    int biased = (std::min)(abs(sample), 32635) + 132;
    int exponent = 0;
    for (int bits = biased >> 8; bits; bits >>= 1) ++exponent;
    return static_cast<uint8_t>(~(sign | (exponent << 4) | ((biased >> (exponent + 3)) & 15)));
}

// A legacy phone waits for APC1 without sending anything.
enum class Stream { legacy, stereo, autoRoute };
Stream NegotiateStream(SOCKET socket) {
    char hello[4]{};
    int used = 0;
    const auto deadline = GetTickCount64() + 500;
    while (!stopping && GetTickCount64() < deadline) {
        int n = recv(socket, hello + used, sizeof(hello) - used, 0);
        if (n > 0) {
            used += n;
            if (used == sizeof(hello)) {
                if (std::memcmp(hello, "APC3", 4) == 0) return Stream::autoRoute;
                if (std::memcmp(hello, "APC2", 4) == 0) return Stream::stereo;
                break;
            }
        } else if (n == 0 || WSAGetLastError() != WSAEWOULDBLOCK) {
            SocketError(n == 0 ? WSAECONNRESET : WSAGetLastError());
        } else {
            Sleep(5);
        }
    }
    return Stream::legacy;
}

class LiveSender {
    const bool autoRoute;
    bool compact = false;
    bool music = false;
    bool opusRequested = false;
    bool available = true;
    bool adaptive = false;
    unsigned ceiling = 48;
    BYTE fallbackReason = 0;
    bool adaptivePeer = false, retried = false;
    ULONGLONG stableSince = 0;
    unsigned stablePackets = 0;

    void resetObservation() { stableSince = 0; stablePackets = 0; }

    void observeMonoDelivery() {
        if (!adaptivePeer || available || fallbackReason != 2 || retried) return;
        auto now = GetTickCount64();
        if (!stableSince) stableSince = now;
        ++stablePackets;
        auto ms = now - stableSince;
        if (ms < 30000) return;
        // Each confirmed packet window is paced by acknowledgements, capped at six in flight.
        if (stablePackets * 4000ULL >= ms * 97) {
            ceiling = 40;
            available = true;
            retried = true;
            fallbackReason = 0;
        }
        resetObservation();
    }
    unsigned inFlight = 0;
    std::deque<std::array<BYTE,291>> pending;
    int offset = 0;
public:
    explicit LiveSender(bool routing) : autoRoute(routing) {}
    bool headphoneMode() const { return compact; }

    bool musicMode() const { return music; }
    unsigned musicWindow() const { return opusMode() ? 6u : 5u; } // 240 ms at either packet duration
    bool canOfferMusic() const { return available; }
    unsigned bitrate() const { return music ? ceiling : 0; }
    bool opusMode() const { return music && opusRequested; }
    BYTE capabilities() const {
#ifdef APC_WITH_OPUS
        return 9 | fallbackReason;
#else
        return 1 | fallbackReason;
#endif
    }
    void stepDown(BYTE reason) {
        fallbackReason = reason;
        resetObservation();
        if (adaptive && ceiling == 48) ceiling = 40;
        else { available = false; music = false; }
    }

    template<size_t N> void queue(const std::array<BYTE,N>& block) {
        static_assert(N == 245 || N == 291);
        if (pending.size() >= (music && adaptive ? musicWindow() : (compact ? 2u : 3u))) {
            resetObservation();
            // Preserve a partly written block to keep the byte stream aligned.
            if (music) {
                // Keep stream alignment and start a fresh encoder at the next tier.
                stepDown(2);
                pending.erase(pending.begin() + (offset != 0), pending.end());
                return;
            }
            pending.erase(pending.begin() + (offset != 0));
        }
        auto& next = pending.emplace_back();
        std::copy(block.begin(), block.end(), next.begin());
    }

    void pump(SOCKET socket) {
        unsigned char credits[32];
        int n = recv(socket, reinterpret_cast<char*>(credits), sizeof(credits), 0);
        if (n == 0 || (n < 0 && WSAGetLastError() != WSAEWOULDBLOCK))
            SocketError(n == 0 ? WSAECONNRESET : WSAGetLastError());
        for (int i = 0; i < n; ++i) {
            if (autoRoute && (credits[i] >= 0x80 && credits[i] <= 0x86)) {
                compact = credits[i] != 0x80;
                adaptive = credits[i] >= 0x83;
                if (adaptive) adaptivePeer = true;
                if (!compact) resetObservation();
#ifdef APC_WITH_OPUS
                opusRequested = credits[i] >= 0x85;
#endif
                if (credits[i] == 0x84 || credits[i] == 0x86) ceiling = 40;
                music = credits[i] >= 0x82 && available;
                continue;
            }
            if (!credits[i] || credits[i] > inFlight) SocketError(WSAEPROTONOSUPPORT);
            inFlight -= credits[i];
        }
        while (inFlight < (music ? musicWindow() : (compact ? 6u : 10u)) && !pending.empty()) {
            const auto& block = pending.front();
            int length = 245;
            switch (block[2]) {
            case 0xfe: length = 291; break;
            case 0xfd: case 0xfc: length = 243; break;
            case 0xfb: length = 203; break;
            }
            int sent = send(socket, reinterpret_cast<const char*>(block.data()) + offset,
                            length - offset, 0);
            if (sent == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) return;
            if (sent <= 0) SocketError(sent == 0 ? WSAECONNRESET : WSAGetLastError());
            offset += sent;
            if (offset == length) {
                if (compact && block[2] == 0xff) observeMonoDelivery();
                pending.pop_front();
                offset = 0;
                ++inFlight;
            }
        }
    }
};

void Capture(SOCKET socket) {
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> endpoint;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    Check(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)));
    Check(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &endpoint));
    const Stream stream = NegotiateStream(socket);
    const bool live = stream != Stream::legacy;
    DWORD sampleRate = live ? apc2::rate : rate;
    struct CaptureEvent {
        HANDLE value = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        ~CaptureEvent() { if (value) CloseHandle(value); }
    } event;
    if (!event.value) Check(HRESULT_FROM_WIN32(GetLastError()));
    auto startCapture = [&](DWORD newRate) {
        if (client) Check(client->Stop());
        capture.Reset();
        client.Reset();
        sampleRate = newRate;
        Check(endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.GetAddressOf())));
        WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, sampleRate, sampleRate * 4, 4, 16, 0};
        Check(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK |
            AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 0, 0, &format, nullptr));
        Check(client->GetService(IID_PPV_ARGS(&capture)));
        Check(client->SetEventHandle(event.value));
        Check(client->Start());
    };
    startCapture(sampleRate);
    SendAll(socket, stream == Stream::autoRoute ? "APC3" : (live ? "APC2" : "APC1"), 4);
    apc2::Encoder encoder;
    apc2::HeadphoneEncoder headphones;
    HeadphoneMusic musicEncoder;
#ifdef APC_WITH_OPUS
    HeadphoneOpus opusEncoder;
#endif
    unsigned encodingRate = 0;
    LiveSender sender(stream == Stream::autoRoute);
    bool lastCompact = false;
    std::vector<char> encoded;
    while (!stopping) {
        DWORD wantedRate = sender.opusMode() ? 48000 : (live ? apc2::rate : rate);
        if (sampleRate != wantedRate) {
            try {
                startCapture(wantedRate);
            } catch (HRESULT) {
                if (!sender.opusMode()) throw;
                // Some endpoints cannot provide the full-rate loopback format.
                while (sender.musicMode()) sender.stepDown(4);
                capture.Reset();
                client.Reset();
                startCapture(apc2::rate);
            }
            musicEncoder.stop();
#ifdef APC_WITH_OPUS
            opusEncoder.stop();
#endif
            encodingRate = 0;
            encoder.discardPartial();
            headphones.reset();
        }
        UINT32 frames = 0;
        Check(capture->GetNextPacketSize(&frames));
        if (!frames) {
            if (live) sender.pump(socket);
            else {
                char unused;
                int n = recv(socket, &unused, 1, 0);
                if (n == 0 || (n < 0 && WSAGetLastError() != WSAEWOULDBLOCK)) SocketError(WSAECONNRESET);
            }
            if (WaitForSingleObject(event.value, 20) == WAIT_FAILED) Check(HRESULT_FROM_WIN32(GetLastError()));
            continue;
        }
        BYTE* data = nullptr;
        DWORD flags = 0;
        Check(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr));
        auto samples = reinterpret_cast<const int16_t*>(data);
        bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
        if (live) {
            bool compact = sender.headphoneMode();
            if (compact != lastCompact || (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY)) {
                encoder.discardPartial();
                headphones.reset();
            }
            lastCompact = compact;
            if (sender.musicMode()) {
                try {
                    auto emit = [&](const auto& block) {
                        if (sender.bitrate() == encodingRate) sender.queue(block);
                    };
#ifdef APC_WITH_OPUS
                    if (sender.opusMode()) {
                        if (encodingRate != sender.bitrate()) {
                            opusEncoder.start(sender.bitrate());
                            encodingRate = sender.bitrate();
                        }
                        opusEncoder.encode(samples, frames, silent, emit);
                    } else
#endif
                    {
                        if (encodingRate != sender.bitrate()) {
                            musicEncoder.stop();
                            musicEncoder.start(sender.bitrate());
                            encodingRate = sender.bitrate();
                        }
                        musicEncoder.encode(data, frames, silent, emit);
                    }
                } catch (HRESULT) {
                    sender.stepDown(4);
#ifdef APC_WITH_OPUS
                    opusEncoder.stop();
#endif
                    musicEncoder.stop();
                    encodingRate = 0;
                    headphones.reset();
                }
            }
            if (!sender.musicMode() && encodingRate) {
                musicEncoder.stop();
                encodingRate = 0;
                headphones.reset();
            }
            if (!sender.musicMode() && sampleRate == apc2::rate) {
                for (UINT32 i = 0; i < frames; ++i) {
                    int16_t left = silent ? 0 : samples[2*i], right = silent ? 0 : samples[2*i+1];
                    if (compact) {
                        if (headphones.append(left, right)) {
                            headphones.block[4] = sender.canOfferMusic() ? 1 : 0;
                            // Last low nibble is padding in the 479-nibble mono payload.
                            headphones.block.back() = (headphones.block.back() & 0xf0) | sender.capabilities();
                            sender.queue(headphones.block);
                        }
                    } else if (encoder.append(left, right))
                        sender.queue(encoder.block);
                }
            }
        } else {
            encoded.resize(frames * 2);
            for (size_t i = 0; i < encoded.size(); ++i)
                encoded[i] = static_cast<char>(silent ? 0xff : EncodeSample(samples[i]));
        }
        Check(capture->ReleaseBuffer(frames));
        if (live) sender.pump(socket);
        else SendAll(socket, encoded.data(), static_cast<int>(encoded.size()));
    }
}

// Android may assign a new RFCOMM channel whenever the receiver starts.
SOCKADDR_BTH ResolvePeer(BTH_ADDR phone) {
    SOCKADDR_BTH peer{};
    peer.addressFamily = AF_BTH;
    peer.btAddr = phone;
    wchar_t address[64];
    DWORD length = ARRAYSIZE(address);
    if (WSAAddressToStringW(reinterpret_cast<SOCKADDR*>(&peer), sizeof(peer), nullptr, address, &length))
        SocketError(WSAGetLastError());
    GUID service = serviceId;
    WSAQUERYSETW query{};
    query.dwSize = sizeof(query);
    query.dwNameSpace = NS_BTH;
    query.lpszContext = address;
    query.lpServiceClassId = &service;
    HANDLE lookup = nullptr;
    if (WSALookupServiceBeginW(&query, LUP_FLUSHCACHE | LUP_RETURN_ADDR, &lookup)) SocketError(WSAGetLastError());
    struct EndLookup { HANDLE handle; ~EndLookup() { WSALookupServiceEnd(handle); } } cleanup{lookup};
    std::vector<BYTE> buffer(2048);
    for (;;) {
        DWORD size = static_cast<DWORD>(buffer.size());
        auto result = reinterpret_cast<WSAQUERYSETW*>(buffer.data());
        result->dwSize = sizeof(*result);
        if (WSALookupServiceNextW(lookup, LUP_RETURN_ADDR, &size, result)) {
            int error = WSAGetLastError();
            if (error == WSAEFAULT && size > buffer.size()) { buffer.resize(size); continue; }
            SocketError(error);
        }
        for (DWORD i = 0; i < result->dwNumberOfCsAddrs; ++i) {
            auto remote = result->lpcsaBuffer[i].RemoteAddr;
            if (!remote.lpSockaddr || remote.iSockaddrLength < sizeof(peer)) continue;
            auto resolved = reinterpret_cast<const SOCKADDR_BTH*>(remote.lpSockaddr);
            if (resolved->addressFamily == AF_BTH && resolved->btAddr == phone && resolved->port >= 1 && resolved->port <= 30) {
                peer.port = resolved->port;
                return peer;
            }
        }
    }
}

void Stream(BTH_ADDR phone) {
    Socket socket{::socket(AF_BTH, SOCK_STREAM, BTHPROTO_RFCOMM)};
    if (socket.value == INVALID_SOCKET) SocketError(WSAGetLastError());
    ULONG on = 1;
    if (setsockopt(socket.value, SOL_RFCOMM, SO_BTH_ENCRYPT, reinterpret_cast<const char*>(&on), sizeof(on))) SocketError(WSAGetLastError());
    if (ioctlsocket(socket.value, FIONBIO, &on)) SocketError(WSAGetLastError());
    auto peer = ResolvePeer(phone);
    if (stopping) throw E_ABORT;
    if (connect(socket.value, reinterpret_cast<SOCKADDR*>(&peer), sizeof(peer))) {
        int error = WSAGetLastError();
        if (error != WSAEWOULDBLOCK && error != WSAEINPROGRESS) SocketError(error);
        WaitWritable(socket.value, 15000);
    }
    Capture(socket.value);
}
// Enumerate Classic Bluetooth pairing records without a discovery inquiry. A
// paired phone can accept RFCOMM connections while it is not discoverable.
BTH_ADDR ChoosePhone(HWND owner) {
    BLUETOOTH_DEVICE_SEARCH_PARAMS search{sizeof(search)};
    search.fReturnAuthenticated = TRUE;
    search.fReturnRemembered = TRUE;
    search.fReturnConnected = TRUE;
    BLUETOOTH_DEVICE_INFO device{sizeof(device)};
    std::vector<BLUETOOTH_DEVICE_INFO> paired;
    auto handle = BluetoothFindFirstDevice(&search, &device);
    DWORD error = handle ? ERROR_SUCCESS : GetLastError();
    if (handle) {
        do {
            if (device.fAuthenticated || device.fRemembered) paired.push_back(device);
        } while (BluetoothFindNextDevice(handle, &device));
        error = GetLastError();
        BluetoothFindDeviceClose(handle);
    }
    if (error != ERROR_NO_MORE_ITEMS && error != ERROR_SUCCESS) Check(HRESULT_FROM_WIN32(error));

    std::stable_sort(paired.begin(), paired.end(), [](const auto& a, const auto& b) {
        return static_cast<bool>(a.fConnected) > static_cast<bool>(b.fConnected);
    });
    std::vector<std::wstring> labels;
    std::vector<TASKDIALOG_BUTTON> buttons;
    labels.reserve(paired.size());
    for (auto const& item : paired) {
        wchar_t address[20];
        auto b = item.Address.rgBytes;
        swprintf_s(address, L"%02X:%02X:%02X:%02X:%02X:%02X", b[5], b[4], b[3], b[2], b[1], b[0]);
        labels.push_back(std::wstring(item.szName) + L"\n" + address);
        buttons.push_back({100 + static_cast<int>(buttons.size()), labels.back().c_str()});
    }
    const bool chinese = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE;
    TASKDIALOGCONFIG ui{sizeof(ui)};
    ui.hwndParent = owner;
    ui.pszWindowTitle = L"AudioPlaybackConnector";
    ui.pszMainInstruction = chinese ? L"选择运行 APC Receiver 的手机" : L"Choose the phone running APC Receiver";
    if (paired.empty()) ui.pszContent = chinese ? L"未找到已配对设备。请先在 Windows 蓝牙设置中配对手机。" :
        L"No paired devices found. Pair the phone in Windows Bluetooth settings first.";
    ui.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
    ui.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    ui.cButtons = static_cast<UINT>(buttons.size());
    ui.pButtons = buttons.data();
    int selected = IDCANCEL;
    Check(TaskDialogIndirect(&ui, &selected, nullptr, nullptr));
    if (selected < 100 || static_cast<size_t>(selected - 100) >= paired.size()) return 0;
    return paired[selected - 100].Address.ullLong;
}

}

bool StartReversePlayback(HWND owner) {
    if (worker.joinable()) return false;
    BTH_ADDR phone = 0;
    try { phone = ChoosePhone(owner); }
    catch (HRESULT hr) {
        wchar_t message[128];
        swprintf_s(message, L"Could not list paired Bluetooth devices (0x%08X).", static_cast<unsigned>(hr));
        MessageBoxW(owner, message, L"AudioPlaybackConnector", MB_OK | MB_ICONWARNING);
        return false;
    }
    if (!phone) return false;
    stopping = false;
    worker = std::thread([owner, phone] {
        HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(result)) {
            WSADATA data{};
            int error = WSAStartup(MAKEWORD(2, 2), &data);
            result = HRESULT_FROM_WIN32(error);
            if (!error) {
                try { Stream(phone); }
                catch (HRESULT hr) { result = hr; }
                catch (...) { result = E_FAIL; }
                WSACleanup();
            }
            CoUninitialize();
        }
        PostMessageW(owner, WM_REVERSE_DONE, 0, stopping ? S_OK : result);
    });
    return true;
}

void StopReversePlayback() { stopping = true; }
void JoinReversePlayback() { if (worker.joinable()) worker.join(); }
