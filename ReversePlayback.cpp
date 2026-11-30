#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2bth.h>
#include <windows.h>
#include <bluetoothapis.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>
#include "ReversePlayback.h"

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

void Capture(SOCKET socket) {
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> endpoint;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    Check(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)));
    Check(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &endpoint));
    Check(endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.GetAddressOf())));
    WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, rate, rate * 4, 4, 16, 0};
    Check(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK |
        AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 1000000, 0, &format, nullptr));
    Check(client->GetService(IID_PPV_ARGS(&capture)));
    Check(client->Start());
    SendAll(socket, "APC1", 4);
    std::vector<char> encoded;
    while (!stopping) {
        UINT32 frames = 0;
        Check(capture->GetNextPacketSize(&frames));
        if (!frames) {
            char unused;
            int n = recv(socket, &unused, 1, 0);
            if (n == 0 || (n < 0 && WSAGetLastError() != WSAEWOULDBLOCK)) SocketError(WSAECONNRESET);
            Sleep(5);
            continue;
        }
        BYTE* data = nullptr;
        DWORD flags = 0;
        Check(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr));
        encoded.resize(frames * 2);
        auto samples = reinterpret_cast<const int16_t*>(data);
        for (size_t i = 0; i < encoded.size(); ++i)
            encoded[i] = static_cast<char>((flags & AUDCLNT_BUFFERFLAGS_SILENT) ? 0xff : EncodeSample(samples[i]));
        Check(capture->ReleaseBuffer(frames));
        SendAll(socket, encoded.data(), static_cast<int>(encoded.size()));
    }
}

void Stream(BTH_ADDR phone) {
    Socket socket{::socket(AF_BTH, SOCK_STREAM, BTHPROTO_RFCOMM)};
    if (socket.value == INVALID_SOCKET) SocketError(WSAGetLastError());
    ULONG on = 1;
    if (setsockopt(socket.value, SOL_RFCOMM, SO_BTH_ENCRYPT, reinterpret_cast<const char*>(&on), sizeof(on))) SocketError(WSAGetLastError());
    if (ioctlsocket(socket.value, FIONBIO, &on)) SocketError(WSAGetLastError());
    SOCKADDR_BTH peer{};
    peer.addressFamily = AF_BTH;
    peer.btAddr = phone;
    peer.serviceClassId = serviceId;
    if (connect(socket.value, reinterpret_cast<SOCKADDR*>(&peer), sizeof(peer))) {
        int error = WSAGetLastError();
        if (error != WSAEWOULDBLOCK && error != WSAEINPROGRESS) SocketError(error);
        WaitWritable(socket.value, 15000);
    }
    Capture(socket.value);
}
}

bool StartReversePlayback(HWND owner) {
    if (worker.joinable()) return false;
    BLUETOOTH_SELECT_DEVICE_PARAMS picker{};
    picker.dwSize = sizeof(picker);
    picker.hwndParent = owner;
    wchar_t prompt[] = L"Select the paired Android phone running APC Receiver.";
    picker.pszInfo = prompt;
    picker.fShowAuthenticated = TRUE;
    picker.cNumDevices = 0;
    if (!BluetoothSelectDevices(&picker)) return false;
    BTH_ADDR phone = picker.cNumDevices ? picker.pDevices[0].Address.ullLong : 0;
    BluetoothSelectDevicesFree(&picker);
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
