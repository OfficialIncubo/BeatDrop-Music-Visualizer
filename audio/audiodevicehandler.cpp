#include "common.h"
#include <atomic>

namespace {
    std::mutex sourceMutex;
    AudioSource selected;
    std::atomic<unsigned> revision{0};

    bool SetSelection(const AudioSource& source) {
        std::lock_guard<std::mutex> guard(sourceMutex);
        if (selected.microphone == source.microphone && selected.id == source.id) return false;
        selected = source;
        selected.revision = ++revision;
        return true;
    }

    void AddEndpoints(IMMDeviceEnumerator* enumerator, bool input, std::vector<AudioSourceItem>& items) {
        IMMDeviceCollection* devices = nullptr;
        if (FAILED(enumerator->EnumAudioEndpoints(input ? eCapture : eRender, DEVICE_STATE_ACTIVE, &devices))) return;
        ReleaseOnExit releaseList(devices);
        UINT count = 0;
        if (FAILED(devices->GetCount(&count))) return;
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* device = nullptr;
            if (FAILED(devices->Item(i, &device))) continue;
            ReleaseOnExit releaseDevice(device);
            LPWSTR id = nullptr;
            if (FAILED(device->GetId(&id))) continue;
            CoTaskMemFreeOnExit freeId(id);
            PROPVARIANT name{};
            PropVariantClearOnExit clearName(&name);
            IPropertyStore* properties = nullptr;
            if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &properties))) {
                ReleaseOnExit releaseStore(properties);
                properties->GetValue(PKEY_Device_FriendlyName, &name);
            }
            std::wstring label = input ? L"[IN] " : L"[OUT] ";
            for (auto c = name.vt == VT_LPWSTR && name.pwszVal && *name.pwszVal ? name.pwszVal : id; *c; ++c) {
                if (*c == L'&') label += L'&';
                label += *c < 32 ? L' ' : *c;
            }
            items.push_back({{input, id}, label});
        }
    }
}

AudioSource CurrentAudioSource() {
    std::lock_guard<std::mutex> guard(sourceMutex);
    return selected;
}

bool GetCaptureMicFlag() {
    std::lock_guard<std::mutex> guard(sourceMutex);
    return selected.microphone;
}

void LoadAudioSource(const wchar_t* ini) {
    wchar_t value[1024]{};
    DWORD length = GetPrivateProfileStringW(L"settings", L"szAudioDevice", L"out:", value, ARRAYSIZE(value), ini);
    bool input = wcsncmp(value, L"in:", 3) == 0;
    if (length >= ARRAYSIZE(value) - 1 || (!input && wcsncmp(value, L"out:", 4) != 0))
        SetSelection({});
    else
        SetSelection({input, value + (input ? 3 : 4)});
}

bool SelectAudioSource(const AudioSource& source, const wchar_t* ini) {
    if (SetSelection(source)) NotifyAudioCaptureSourceChanged();
    const auto value = (source.microphone ? L"in:" : L"out:") + source.id;
    return WritePrivateProfileStringW(L"settings", L"szAudioDevice", value.c_str(), ini) != FALSE;
}

std::vector<AudioSourceItem> ListAudioSources() {
    std::vector<AudioSourceItem> items{
        {{false, {}}, L"Default speaker device"},
        {{true, {}}, L"Default microphone device"}
    };
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(apartment) && apartment != RPC_E_CHANGED_MODE) return items;
    struct ComCleanup {
        bool initialized;
        ~ComCleanup() { if (initialized) CoUninitialize(); }
    } cleanup{SUCCEEDED(apartment)};
    IMMDeviceEnumerator* enumerator = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) {
        ReleaseOnExit release(enumerator);
        AddEndpoints(enumerator, false, items);
        AddEndpoints(enumerator, true, items);
    }
    return items;
}

AudioDeviceHandler::~AudioDeviceHandler() {
    if (enumerator) enumerator->Release();
}

bool AudioDeviceHandler::SelectionChanged() const {
    return source.revision != revision.load();
}

HRESULT AudioDeviceHandler::Resolve(IMMDevice** device) {
    *device = nullptr;
    if (!enumerator) {
        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
        if (FAILED(hr)) return hr;
    }
    const EDataFlow flow = source.microphone ? eCapture : eRender;
    IMMDevice* pinned = nullptr;
    if (!source.id.empty() && SUCCEEDED(enumerator->GetDevice(source.id.c_str(), &pinned))) {
        IMMEndpoint* endpoint = nullptr;
        DWORD state = 0;
        if (SUCCEEDED(pinned->GetState(&state)) && state == DEVICE_STATE_ACTIVE &&
            SUCCEEDED(pinned->QueryInterface(IID_PPV_ARGS(&endpoint)))) {
            ReleaseOnExit release(endpoint);
            EDataFlow actual;
            if (SUCCEEDED(endpoint->GetDataFlow(&actual)) && actual == flow) {
                *device = pinned;
                return S_OK;
            }
        }
        pinned->Release();
    }
    // Keep the ID so the next health check can restore a reconnected endpoint.
    return enumerator->GetDefaultAudioEndpoint(flow, eConsole, device);
}
