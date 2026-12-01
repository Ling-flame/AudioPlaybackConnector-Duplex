#pragma once
#include <mfapi.h>
#include <mftransform.h>
#include <mferror.h>
#include <wmcodecdsp.h>
#include <wrl/client.h>
#include <array>
#include <cstring>
#pragma comment(lib,"mfuuid")
#pragma comment(lib,"wmcodecdspuuid")

// Two 24 ms MPEG-2 Layer III frames at 24 kHz stereo.
class HeadphoneMusic {
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    HMODULE platform = nullptr;
    decltype(&MFStartup) startup = nullptr;
    decltype(&MFShutdown) shutdown = nullptr;
    decltype(&MFCreateSample) createSample = nullptr;
    decltype(&MFCreateMemoryBuffer) createBuffer = nullptr;
    bool started = false;
    Ptr<IMFTransform> encoder;
    Ptr<IMFSample> output;
    Ptr<IMFMediaBuffer> bytes;
    std::array<BYTE,291> packet{};
    DWORD frameBytes = 144;
    unsigned frames = 0;
    uint16_t sequence = 0;
    LONGLONG samplePosition = 0;
    static void check(HRESULT hr) { if (FAILED(hr)) throw hr; }
public:
    void stop() {
        output.Reset(); bytes.Reset(); encoder.Reset();
        if (started) { shutdown(); started = false; }
        if (platform) { FreeLibrary(platform); platform = nullptr; }
        frames = 0; sequence = 0; samplePosition = 0;
    }
    ~HeadphoneMusic() { stop(); }
    void start(unsigned kbps = 48) {
        frameBytes = 3 * kbps;
        platform = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!platform) throw HRESULT_FROM_WIN32(GetLastError());
        startup = reinterpret_cast<decltype(startup)>(GetProcAddress(platform, "MFStartup"));
        shutdown = reinterpret_cast<decltype(shutdown)>(GetProcAddress(platform, "MFShutdown"));
        createSample = reinterpret_cast<decltype(createSample)>(GetProcAddress(platform, "MFCreateSample"));
        createBuffer = reinterpret_cast<decltype(createBuffer)>(GetProcAddress(platform, "MFCreateMemoryBuffer"));
        if (!startup || !shutdown || !createSample || !createBuffer) throw E_NOTIMPL;
        check(startup(MF_VERSION, MFSTARTUP_LITE));
        started = true;
        check(CoCreateInstance(CLSID_MP3ACMCodecWrapper, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&encoder)));
        for (DWORD i = 0;; ++i) {
            Ptr<IMFMediaType> type;
            check(encoder->GetOutputAvailableType(0, i, &type));
            UINT32 rate=0, channels=0, bps=0;
            type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
            type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels);
            type->GetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, &bps);
            if (rate == 24000 && channels == 2 && bps == 125 * kbps) {
                check(encoder->SetOutputType(0, type.Get(), 0));
                break;
            }
        }
        Ptr<IMFMediaType> pcm;
        check(encoder->GetInputAvailableType(0, 0, &pcm));
        check(encoder->SetInputType(0, pcm.Get(), 0));
        MFT_OUTPUT_STREAM_INFO info{};
        check(encoder->GetOutputStreamInfo(0, &info));
        check(createSample(&output));
        check(createBuffer((std::max)(DWORD(8192), info.cbSize), &bytes));
        check(output->AddBuffer(bytes.Get()));
        check(encoder->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0));
        check(encoder->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0));
        packet[2] = kbps == 40 ? 0xfd : 0xfe;
    }
    template<class Emit>
    void encode(const BYTE* pcm, UINT32 count, bool silent, Emit emit) {
        Ptr<IMFSample> input;
        Ptr<IMFMediaBuffer> buffer;
        DWORD length = count * 4;
        check(createSample(&input));
        check(createBuffer(length, &buffer));
        BYTE* data;
        check(buffer->Lock(&data, nullptr, nullptr));
        if (silent) std::memset(data, 0, length); else std::memcpy(data, pcm, length);
        check(buffer->Unlock());
        check(buffer->SetCurrentLength(length));
        check(input->AddBuffer(buffer.Get()));
        auto time = [](LONGLONG n) { return n * 10000000 / 24000; };
        check(input->SetSampleTime(time(samplePosition)));
        check(input->SetSampleDuration(time(samplePosition + count) - time(samplePosition)));
        samplePosition += count;
        check(encoder->ProcessInput(0, input.Get(), 0));
        for (;;) {
            check(bytes->SetCurrentLength(0));
            MFT_OUTPUT_DATA_BUFFER result{0,output.Get(),0,nullptr};
            DWORD flags = 0;
            HRESULT hr = encoder->ProcessOutput(0, 1, &result, &flags);
            if (result.pEvents) result.pEvents->Release();
            if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) return;
            check(hr);
            DWORD used;
            check(bytes->GetCurrentLength(&used));
            if (!used || used % frameBytes) throw MF_E_INVALID_STREAM_DATA;
            check(bytes->Lock(&data, nullptr, nullptr));
            for (DWORD offset = 0; offset < used; offset += frameBytes) {
                std::memcpy(packet.data() + 3 + frameBytes*frames, data + offset, frameBytes);
                if (++frames == 2) {
                    packet[0] = static_cast<BYTE>(sequence);
                    packet[1] = static_cast<BYTE>(sequence++ >> 8);
                    frames = 0;
                    emit(packet);
                }
            }
            check(bytes->Unlock());
        }
    }
};
