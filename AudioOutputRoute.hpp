#pragma once
#include <windows.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include <algorithm>
#include "ReversePlayback.h"

// Windows exposes no documented desktop API to set a system default. Keep
// this optional PolicyConfig ABI isolated; mirror mode only uses Core Audio.
namespace audio_route {
using Microsoft::WRL::ComPtr;
struct __declspec(uuid("f8679f50-850a-41cf-9c72-430f290290c8")) Policy : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, WAVEFORMATEX*, WAVEFORMATEX*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, INT64*, INT64*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, INT64*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR, ERole) = 0;
};
inline constexpr GUID policyClass{0x870af99c,0x171d,0x4f9e,{0xaf,0x0d,0xe6,0x3d,0xf4,0x0c,0x2b,0xc9}};

inline std::wstring idOf(IMMDevice* device) {
    LPWSTR id = nullptr;
    if (!device || FAILED(device->GetId(&id))) return {};
    std::wstring result(id);
    CoTaskMemFree(id);
    return result;
}

class OutputRoute {
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<Policy> policy;
    std::wstring saved[2];
    bool armed = false;
public:
    std::wstring pinned;
    explicit OutputRoute(IMMDeviceEnumerator* enumerator) : devices(enumerator) {}
    OutputRoute(const OutputRoute&) = delete;

    std::wstring defaultId(ERole role = eMultimedia) const {
        ComPtr<IMMDevice> device;
        devices->GetDefaultAudioEndpoint(eRender, role, &device);
        return idOf(device.Get());
    }

    struct Candidate {
        std::wstring id;
        ReverseOutput kind;
    };
    std::vector<Candidate> virtualOutputs() const {
        ComPtr<IMMDeviceCollection> endpoints;
        UINT count = 0;
        if (FAILED(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &endpoints)) ||
            FAILED(endpoints->GetCount(&count))) return {};
        std::vector<Candidate> found;
        for (UINT i = 0; i < count; ++i) {
            ComPtr<IMMDevice> device;
            ComPtr<IPropertyStore> properties;
            if (FAILED(endpoints->Item(i, &device)) || FAILED(device->OpenPropertyStore(STGM_READ, &properties))) continue;
            auto matches = [&](const PROPERTYKEY& key, PCWSTR expected) {
                PROPVARIANT value{};
                properties->GetValue(key, &value);
                bool equal = value.vt == VT_LPWSTR && !_wcsicmp(value.pwszVal, expected);
                PropVariantClear(&value);
                return equal;
            };
            ReverseOutput kind;
            if (matches(PKEY_DeviceInterface_FriendlyName, L"Steam Streaming Speakers"))
                kind = ReverseOutput::steam;
            else if (matches(PKEY_DeviceInterface_FriendlyName, L"VB-Audio Virtual Cable") &&
                     matches(PKEY_Device_DeviceDesc, L"CABLE Input"))
                kind = ReverseOutput::cable;
            else continue;
            auto id = idOf(device.Get());
            if (!id.empty()) found.push_back({std::move(id), kind});
        }
        std::stable_sort(found.begin(), found.end(), [](const Candidate& a, const Candidate& b) {
            return a.kind < b.kind;
        });
        return found;
    }

    bool select(const std::wstring& target) {
        for (int i = 0; i < 2; ++i) {
            saved[i] = defaultId(static_cast<ERole>(i));
            if (saved[i].empty()) return false;
        }
        if (FAILED(CoCreateInstance(policyClass, nullptr, CLSCTX_ALL, IID_PPV_ARGS(policy.ReleaseAndGetAddressOf())))) return false;
        pinned = target;
        armed = true;
        for (int i = 0; i < 2; ++i) {
            auto role = static_cast<ERole>(i);
            if (defaultId(role) != target && FAILED(policy->SetDefaultEndpoint(target.c_str(), role))) {
                restore();
                return false;
            }
        }
        return true;
    }

    void restore() {
        if (!armed) return;
        armed = false;
        // Snapshot before writing: changing one role may also move the other.
        bool revert[2];
        for (int i = 0; i < 2; ++i)
            revert[i] = saved[i] != pinned && defaultId(static_cast<ERole>(i)) == pinned;
        for (int i = 0; i < 2; ++i)
            if (revert[i]) policy->SetDefaultEndpoint(saved[i].c_str(), static_cast<ERole>(i));
        pinned.clear();
    }
    ~OutputRoute() { restore(); }
};
}
