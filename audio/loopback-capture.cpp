// loopback-capture.cpp

#include "common.h"
#include "../vis_milk2/recording.h"
#include "audiodevicehandler.h"
#include <algorithm>
#include <atomic>
#include <endpointvolume.h>
#include <memory>
#include <vector>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "avrt.lib")

extern bool GetCaptureMicFlag();

namespace
{
    std::atomic<UINT32> captureSampleRate{TARGET_SAMPLE_RATE};
    constexpr DWORD healthCheckMs = 500;
    constexpr DWORD packetStallMs = 3 * healthCheckMs;
    constexpr DWORD reconnectDelayMs = 2 * healthCheckMs;

    HANDLE SourceChangeEvent()
    {
        struct SourceEvent {
            HANDLE handle = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            ~SourceEvent() { if (handle) CloseHandle(handle); }
        };
        // The worker is joined before process shutdown.
        static const SourceEvent event;
        return event.handle;
    }
    enum class CaptureMode { Inactive, Timer, Event, Minimum };
    enum class ShortPeriodStatus { Available, Unavailable, RetryLimit };
    struct SpeakerPeriodTrial {
        UINT32 requestedFrames = 0;
        UINT32 nextFrames = 0;
        bool stepped = false;
    };
    constexpr DWORD initialModeRetryMs = 30000;
    constexpr DWORD maximumModeRetryMs = 120000;
    constexpr unsigned maxShortPeriodRetries = 3;
    // Internal result asking the worker to reopen in the next faster mode.
    constexpr HRESULT retryFasterCapture = S_FALSE;
    std::atomic<CaptureMode> activeCaptureMode[2]{CaptureMode::Inactive, CaptureMode::Inactive};
    std::atomic<ShortPeriodStatus> shortPeriodStatus[2]{ShortPeriodStatus::Available, ShortPeriodStatus::Available};
    std::atomic<unsigned> shortPeriodAttempts[2]{};
    std::atomic<ULONGLONG> shortPeriodDeadline[2]{};
    std::mutex shortPeriodDetailsMutex;
    ShortPeriodDetails unavailableShortPeriodDetails[2];

    void MarkShortPeriodUnavailable(bool microphone, ShortPeriodDetails details, HRESULT error)
    {
        std::lock_guard<std::mutex> lock(shortPeriodDetailsMutex);
        if (!details.reason) {
            details.reason = L"WASAPI rejected the short-period stream";
            details.error = error;
        }
        unavailableShortPeriodDetails[microphone] = details;
        shortPeriodStatus[microphone].store(ShortPeriodStatus::Unavailable);
    }

    bool IsShortPeriodUnsupported(HRESULT hr)
    {
        return hr == AUDCLNT_E_UNSUPPORTED_FORMAT || hr == AUDCLNT_E_INVALID_DEVICE_PERIOD ||
            hr == E_NOINTERFACE;
    }

    constexpr ULONGLONG latencyRefreshMs = 250;
    constexpr ULONGLONG latencyExpiresMs = 1000;
    constexpr unsigned latencyValueBits = 24;
    constexpr UINT64 latencyValueMask = (1ULL << latencyValueBits) - 1;

    // Each reading packs the tick in the high bits and the measurement in the low bits.
    std::atomic<UINT64> captureLatencies[2]{};

    class CaptureLatencyMeter {
    public:
        explicit CaptureLatencyMeter(bool microphone) : state(captureLatencies[microphone]) {
            LARGE_INTEGER frequency{};
            if (QueryPerformanceFrequency(&frequency) && frequency.QuadPart > 0) {
                qpcTo100ns = 10000000.0 / frequency.QuadPart;
            }
        }

        ~CaptureLatencyMeter() {
            state.store(0);
        }

        void Observe(UINT64 packetTime100ns, DWORD flags) {
            if (!packetTime100ns || !qpcTo100ns ||
                (flags & (AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR | AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY))) {
                return;
            }

            LARGE_INTEGER counter;
            if (!QueryPerformanceCounter(&counter)) return;
            // WASAPI timestamps the first frame in units of 100 ns.
            const double microseconds = (counter.QuadPart * qpcTo100ns - packetTime100ns) / 10.0;
            if (microseconds < 0 || microseconds >= latencyValueMask - 1) return;

            const ULONGLONG now = GetTickCount64();
            if (now - publishedAt >= latencyExpiresMs) {
                publishedAt = 0;
                sumMicroseconds = 0;
                count = 0;
            }
            sumMicroseconds += microseconds;
            ++count;
            if (publishedAt && now - publishedAt < latencyRefreshMs) return;

            const auto average = static_cast<unsigned>(sumMicroseconds / count + 0.5);
            state.store((now << latencyValueBits) | average);
            publishedAt = now;
            sumMicroseconds = 0;
            count = 0;
        }

    private:
        std::atomic<UINT64>& state;
        double qpcTo100ns = 0;
        double sumMicroseconds = 0;
        unsigned count = 0;
        ULONGLONG publishedAt = 0;
    };

    bool SupportsLoopbackEvents()
    {
        using GetVersion = LONG (WINAPI*)(OSVERSIONINFOW*);
        const auto ntdll = GetModuleHandleW(L"ntdll.dll");
        const auto getVersion = ntdll ?
            reinterpret_cast<GetVersion>(GetProcAddress(ntdll, "RtlGetVersion")) : nullptr;
        OSVERSIONINFOW version{};
        version.dwOSVersionInfoSize = sizeof(version);
        return getVersion && getVersion(&version) == 0 &&
            (version.dwMajorVersion > 10 || (version.dwMajorVersion == 10 && version.dwBuildNumber >= 15063));
    }

    CaptureMode PreferredMode(bool microphone, bool keepLegacyFormat)
    {
        if (keepLegacyFormat) return CaptureMode::Timer;
        if (microphone) return CaptureMode::Minimum;
        return SupportsLoopbackEvents() ? CaptureMode::Minimum : CaptureMode::Timer;
    }

    HRESULT GetShortCapturePeriod(IAudioClient3* client, const WAVEFORMATEX* format,
        bool microphone, SpeakerPeriodTrial& speakerTrial, UINT32& periodFrames, ShortPeriodDetails& details)
    {
        details.sampleRate = format->nSamplesPerSec;
        UINT32 fundamentalFrames = 0, maximumFrames = 0;
        const HRESULT hr = client->GetSharedModeEnginePeriod(format, &details.defaultFrames, &fundamentalFrames,
            &details.minimumFrames, &maximumFrames);
        if (FAILED(hr)) {
            details.minimumFrames = details.defaultFrames = 0;
            details.reason = L"WASAPI could not query the periods";
            details.error = hr;
            return hr;
        }
        if (!details.sampleRate || details.sampleRate / TARGET_SAMPLE_RATE > 1) {
            details.reason = L"Capture sample rate is unsupported in Short period";
            return AUDCLNT_E_UNSUPPORTED_FORMAT;
        }
        if (!details.minimumFrames || !details.defaultFrames) {
            details.reason = L"Driver returned an invalid period";
            return AUDCLNT_E_INVALID_DEVICE_PERIOD;
        }
        if (details.minimumFrames >= details.defaultFrames) {
            details.reason = L"Driver minimum is no shorter than default";
            return AUDCLNT_E_INVALID_DEVICE_PERIOD;
        }
        periodFrames = details.minimumFrames;
        if (!microphone) {
            if (!fundamentalFrames || details.minimumFrames % fundamentalFrames ||
                details.minimumFrames > maximumFrames) {
                details.reason = L"Driver returned an invalid period increment";
                return AUDCLNT_E_INVALID_DEVICE_PERIOD;
            }
            const auto upperLimit = (std::min)(maximumFrames, details.defaultFrames - 1);
            const UINT32 requested = speakerTrial.requestedFrames;
            if (requested >= details.minimumFrames && requested <= upperLimit && requested % fundamentalFrames == 0) {
                periodFrames = requested;
            }
            const UINT64 next = static_cast<UINT64>(periodFrames) + fundamentalFrames;
            speakerTrial.nextFrames = next <= upperLimit ? static_cast<UINT32>(next) : 0;
        }
        return S_OK;
    }

    HRESULT QueryShortCapturePeriod(IAudioClient* client, const WAVEFORMATEX* format, bool microphone,
        UINT32& periodFrames, ShortPeriodDetails& details)
    {
        IAudioClient3* lowLatency = nullptr;
        const HRESULT hr = client->QueryInterface(__uuidof(IAudioClient3), reinterpret_cast<void**>(&lowLatency));
        if (FAILED(hr)) {
            details.reason = L"WASAPI could not open IAudioClient3";
            details.error = hr;
            return hr;
        }
        ReleaseOnExit releaseLowLatency(lowLatency);
        SpeakerPeriodTrial speakerTrial;
        return GetShortCapturePeriod(lowLatency, format, microphone, speakerTrial, periodFrames, details);
    }

    // A shared render stream can request a shorter endpoint period while
    // standard loopback continues to capture the mix. It writes only silence.
    class SilentRenderStream {
    public:
        ~SilentRenderStream() {
            if (running) client->Stop();
            if (render) render->Release();
            if (client) client->Release();
            if (event) CloseHandle(event);
        }

        HRESULT Start(IMMDevice* device, const WAVEFORMATEX* format, UINT32 periodFrames) {
            IAudioClient* base = nullptr;
            HRESULT hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                reinterpret_cast<void**>(&base));
            if (FAILED(hr)) return hr;
            ReleaseOnExit releaseBase(base);
            hr = base->QueryInterface(__uuidof(IAudioClient3), reinterpret_cast<void**>(&client));
            if (FAILED(hr)) return hr;
            hr = client->InitializeSharedAudioStream(AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                periodFrames, format, nullptr);
            if (FAILED(hr)) return hr;
            hr = client->GetBufferSize(&bufferFrames);
            if (FAILED(hr)) return hr;
            event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (!event) return HRESULT_FROM_WIN32(GetLastError());
            hr = client->SetEventHandle(event);
            if (FAILED(hr)) return hr;
            hr = client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&render));
            if (FAILED(hr)) return hr;
            hr = Fill();
            if (FAILED(hr)) return hr;
            hr = client->Start();
            running = SUCCEEDED(hr);
            return hr;
        }

        HRESULT Fill() const {
            UINT32 padding = 0;
            HRESULT hr = client->GetCurrentPadding(&padding);
            if (FAILED(hr) || padding >= bufferFrames) return hr;
            const UINT32 frames = bufferFrames - padding;
            BYTE* data = nullptr;
            hr = render->GetBuffer(frames, &data);
            if (FAILED(hr)) return hr;
            return render->ReleaseBuffer(frames, AUDCLNT_BUFFERFLAGS_SILENT);
        }

        HANDLE WakeEvent() const { return event; }

    private:
        IAudioClient3* client = nullptr;
        IAudioRenderClient* render = nullptr;
        HANDLE event = nullptr;
        UINT32 bufferFrames = 0;
        bool running = false;
    };
}

UINT32 ReadAudioCaptureSampleRate()
{
    return captureSampleRate.load(std::memory_order_relaxed);
}

void NotifyAudioCaptureSourceChanged()
{
    if (const HANDLE event = SourceChangeEvent())
        SetEvent(event);
}

bool ReadAudioCaptureLatency(bool microphone, double& milliseconds)
{
    const UINT64 reading = captureLatencies[microphone].load();
    if (!reading || GetTickCount64() - (reading >> latencyValueBits) >= latencyExpiresMs)
        return false;
    milliseconds = (reading & latencyValueMask) / 1000.0;
    return true;
}

const wchar_t* ReadAudioCaptureMode(bool microphone)
{
    switch (activeCaptureMode[microphone].load()) {
    case CaptureMode::Minimum: return L"Short period";
    case CaptureMode::Event: return L"Event-driven";
    case CaptureMode::Timer: return L"Timer-driven";
    default: return nullptr;
    }
}

ShortPeriodRetryInfo ReadShortPeriodRetryInfo(bool microphone)
{
    const auto status = shortPeriodStatus[microphone].load();
    const auto* label = status == ShortPeriodStatus::Unavailable ? L"unavailable" :
        status == ShortPeriodStatus::RetryLimit ? L"retries exhausted" : nullptr;
    return {shortPeriodAttempts[microphone].load(), maxShortPeriodRetries,
        shortPeriodDeadline[microphone].load(), label};
}

bool ReadUnavailableShortPeriod(bool microphone, ShortPeriodDetails& details)
{
    if (shortPeriodStatus[microphone].load() != ShortPeriodStatus::Unavailable) return false;
    std::lock_guard<std::mutex> lock(shortPeriodDetailsMutex);
    details = unavailableShortPeriodDetails[microphone];
    return details.reason != nullptr;
}

static HRESULT LoopbackCapture(
    IMMDevice *pMMDevice,
    AudioDeviceHandler& handler,
    HMMIO hFile,
    bool bInt16,
    bool microphone,
    CaptureMode mode,
    bool isFallback,
    DWORD retryAfterMs,
    SpeakerPeriodTrial& speakerTrial,
    ShortPeriodDetails& periodDetails,
    bool& started,
    HANDLE hStartedEvent,
    HANDLE hStopEvent,
    PUINT32 pnFrames,
    PDWORD pRetryDelayMs
);

HRESULT WriteWaveHeader(HMMIO hFile, LPCWAVEFORMATEX pwfx, MMCKINFO *pckRIFF, MMCKINFO *pckData);
HRESULT FinishWaveFile(HMMIO hFile, MMCKINFO *pckRIFF, MMCKINFO *pckData);

bool IsRecoverableAudioClientError(HRESULT hr) {
    return hr == AUDCLNT_E_DEVICE_INVALIDATED ||
        hr == AUDCLNT_E_RESOURCES_INVALIDATED ||
        hr == AUDCLNT_E_SERVICE_NOT_RUNNING ||
        hr == AUDCLNT_E_DEVICE_IN_USE;
}

DWORD WINAPI LoopbackCaptureThreadFunction(LPVOID pContext) {
    LoopbackCaptureThreadFunctionArguments *pArgs =
        (LoopbackCaptureThreadFunctionArguments*)pContext;

    pArgs->hr = CoInitialize(NULL);
    if (FAILED(pArgs->hr)) {
        ERR(L"CoInitialize failed: hr = 0x%08x", pArgs->hr);
        if (pArgs->pMMDevice) {
            pArgs->pMMDevice->Release();
            pArgs->pMMDevice = NULL;
        }
        return 0;
    }
    CoUninitializeOnExit cuoe;

    AudioDeviceHandler handler;
    const HRESULT deviceInit = handler.Initialize();
    if (FAILED(deviceInit))
        LOG(L"Audio device monitoring could not initialize: hr = 0x%08x", deviceInit);

    DWORD retryDelayMs = 100;
    DWORD recoveryMinimumMs = 0;
    DWORD eventRetryMs = initialModeRetryMs;
    DWORD shortPeriodRetryMs = initialModeRetryMs;
    unsigned shortPeriodRetries = 0;
    SpeakerPeriodTrial speakerTrial;
    bool reacquireDevice = false;
    bool hasStarted = false;
    bool microphone = GetCaptureMicFlag();
    shortPeriodStatus[microphone].store(ShortPeriodStatus::Available);
    shortPeriodAttempts[microphone].store(0);
    const bool keepLegacyFormat = pArgs->hFile || pArgs->bInt16;
    auto preferred = PreferredMode(microphone, keepLegacyFormat);
    auto mode = preferred;
    while (true) {
        if (reacquireDevice) {
            // Give reconfiguring drivers a period and pace retries for a
            // missing or inaccessible endpoint independently of its period.
            const DWORD delay = microphone == GetCaptureMicFlag()
                ? (std::max)(retryDelayMs, recoveryMinimumMs) : 0;
            const HANDLE events[]{pArgs->hStopEvent, SourceChangeEvent()};
            const DWORD waitResult = WaitForMultipleObjects(events[1] ? 2 : 1, events, FALSE, delay);
            if (waitResult == WAIT_OBJECT_0) {
                pArgs->hr = S_OK;
                break;
            }
            if (waitResult != WAIT_TIMEOUT && waitResult != WAIT_OBJECT_0 + 1) {
                pArgs->hr = waitResult == WAIT_FAILED ? HRESULT_FROM_WIN32(GetLastError()) : E_UNEXPECTED;
                break;
            }

            // The thread owns this reference independently from CPrefs.  Drop
            // it once before receiving the replacement endpoint.
            if (pArgs->pMMDevice) {
                pArgs->pMMDevice->Release();
                pArgs->pMMDevice = NULL;
            }

            const bool nextMicrophone = GetCaptureMicFlag();
            if (microphone != nextMicrophone) {
                microphone = nextMicrophone;
                preferred = mode = PreferredMode(microphone, keepLegacyFormat);
                eventRetryMs = shortPeriodRetryMs = initialModeRetryMs;
                shortPeriodRetries = 0;
                shortPeriodStatus[microphone].store(ShortPeriodStatus::Available);
                shortPeriodAttempts[microphone].store(0);
            }
            // Retry creating the enumerator too if the audio service was unavailable.
            if (!handler.m_pEnumerator) handler.Initialize();
            const HRESULT recoveryHr = handler.ResetToDefaultDevice(
                &pArgs->pMMDevice, microphone ? eCapture : eRender);
            if (FAILED(recoveryHr)) {
                pArgs->hr = recoveryHr;
                recoveryMinimumMs = reconnectDelayMs;
                continue;
            }

            ResetAudioBuf();
            LOG(L"Audio device recovery succeeded; restarting capture");
            reacquireDevice = false;
            recoveryMinimumMs = 0;
            speakerTrial = {};
        }

        bool started = false;
        speakerTrial.nextFrames = 0;
        ShortPeriodDetails periodDetails;
        const auto attemptBegan = GetTickCount64();
        DWORD retryAfterMs = 0;
        if (mode == CaptureMode::Timer && preferred != CaptureMode::Timer)
            retryAfterMs = eventRetryMs;
        else if (mode == CaptureMode::Event && preferred == CaptureMode::Minimum &&
            shortPeriodStatus[microphone].load() == ShortPeriodStatus::Available)
            retryAfterMs = shortPeriodRetryMs;
        pArgs->hr = LoopbackCapture(
            pArgs->pMMDevice,
            handler,
            pArgs->hFile,
            pArgs->bInt16,
            microphone,
            mode,
            mode != preferred,
            retryAfterMs,
            speakerTrial,
            periodDetails,
            started,
            pArgs->hStartedEvent,
            pArgs->hStopEvent,
            &pArgs->nFrames,
            &retryDelayMs
        );
        activeCaptureMode[microphone].store(CaptureMode::Inactive);
        shortPeriodDeadline[microphone].store(0);
        hasStarted |= started;

        if (pArgs->hr == retryFasterCapture) {
            if (mode == CaptureMode::Timer) {
                LOG(L"%s", L"Retrying event-driven audio capture");
                mode = CaptureMode::Event;
                eventRetryMs = (std::min)(eventRetryMs * 2, maximumModeRetryMs);
            } else {
                LOG(L"Retrying short-period %ls capture", microphone ? L"microphone" : L"speaker");
                mode = CaptureMode::Minimum;
                eventRetryMs = initialModeRetryMs;
                ++shortPeriodRetries;
                shortPeriodAttempts[microphone].store(shortPeriodRetries);
                shortPeriodRetryMs = (std::min)(shortPeriodRetryMs * 2, maximumModeRetryMs);
            }
            continue;
        }

        if (mode != CaptureMode::Timer && FAILED(pArgs->hr) &&
            !IsRecoverableAudioClientError(pArgs->hr)) {
            if (mode == CaptureMode::Minimum) {
                if (!microphone) {
                    speakerTrial.requestedFrames = speakerTrial.nextFrames;
                    // Bound stream reopens during a glitch. Any further step
                    // waits for the normal stable Event-driven retry.
                    if (speakerTrial.nextFrames && !speakerTrial.stepped) {
                        speakerTrial.stepped = true;
                        LOG(L"Retrying speaker capture at the next period: %u frames", speakerTrial.nextFrames);
                        ResetAudioBuf();
                        continue;
                    }
                    speakerTrial.stepped = false;
                }
                if (!started && IsShortPeriodUnsupported(pArgs->hr)) {
                    MarkShortPeriodUnavailable(microphone, periodDetails, pArgs->hr);
                } else if (shortPeriodRetries >= maxShortPeriodRetries)
                    shortPeriodStatus[microphone].store(ShortPeriodStatus::RetryLimit);
            } else if (started && GetTickCount64() - attemptBegan >= initialModeRetryMs) {
                eventRetryMs = initialModeRetryMs;
            }
            LOG(L"Audio capture is switching to the safer mode: hr = 0x%08x", pArgs->hr);
            mode = mode == CaptureMode::Minimum ? CaptureMode::Event : CaptureMode::Timer;
            ResetAudioBuf();
            continue;
        }

        if (SUCCEEDED(pArgs->hr)) break;

        if (!IsRecoverableAudioClientError(pArgs->hr)) {
            // Once the app is running, a denied microphone or failed device
            // must leave the capture worker able to switch back to speakers.
            if (!hasStarted || pArgs->hFile) break;
            recoveryMinimumMs = reconnectDelayMs;
        }
        if (GetTickCount64() - attemptBegan < healthCheckMs)
            recoveryMinimumMs = reconnectDelayMs;

        LOG(L"Audio client needs recovery: hr = 0x%08x", pArgs->hr);
        reacquireDevice = true;
    }

    if (pArgs->pMMDevice) {
        pArgs->pMMDevice->Release();
        pArgs->pMMDevice = NULL;
    }
    return 0;
}

static HRESULT LoopbackCapture(
    IMMDevice *pMMDevice,
    AudioDeviceHandler& handler,
    HMMIO hFile,
    bool bInt16,
    bool microphone,
    CaptureMode mode,
    bool isFallback,
    DWORD retryAfterMs,
    SpeakerPeriodTrial& speakerTrial,
    ShortPeriodDetails& periodDetails,
    bool& started,
    HANDLE hStartedEvent,
    HANDLE hStopEvent,
    PUINT32 pnFrames,
    PDWORD pRetryDelayMs
) {
    HRESULT hr;
    if (WaitForSingleObject(hStopEvent, 0) == WAIT_OBJECT_0) return S_OK;

    const bool eventDriven = mode != CaptureMode::Timer;
    HANDLE hWakeUp = eventDriven ? CreateEventW(nullptr, FALSE, FALSE, nullptr) :
        CreateWaitableTimerW(nullptr, FALSE, nullptr);
    if (!hWakeUp) return HRESULT_FROM_WIN32(GetLastError());
    CloseHandleOnExit closeWakeUp(hWakeUp);
    SilentRenderStream silentRender;

    // activate an IAudioClient
    IAudioClient *pAudioClient;
    hr = pMMDevice->Activate(
        __uuidof(IAudioClient),
        CLSCTX_ALL, NULL,
        (void**)&pAudioClient
    );
    if (FAILED(hr)) {
        ERR(L"IMMDevice::Activate(IAudioClient) failed: hr = 0x%08x", hr);
        return hr;
    }
    ReleaseOnExit releaseAudioClient(pAudioClient);
    
    // get the default device periodicity
    REFERENCE_TIME hnsDefaultDevicePeriod;
    hr = pAudioClient->GetDevicePeriod(&hnsDefaultDevicePeriod, NULL);
    if (FAILED(hr)) {
        ERR(L"IAudioClient::GetDevicePeriod failed: hr = 0x%08x", hr);
        return hr;
    }
    if (pRetryDelayMs) {
        // REFERENCE_TIME is expressed in 100-nanosecond units.
        *pRetryDelayMs = (std::max)(1UL, static_cast<DWORD>(hnsDefaultDevicePeriod / 10000));
    }

    // get the default device format
    WAVEFORMATEX *pwfx;
    hr = pAudioClient->GetMixFormat(&pwfx);
    if (FAILED(hr)) {
        ERR(L"IAudioClient::GetMixFormat failed: hr = 0x%08x", hr);
        return hr;
    }
    CoTaskMemFreeOnExit freeMixFormat(pwfx);

    if (bInt16) {
        // coerce int-16 wave format
        // can do this in-place since we're not changing the size of the format
        // also, the engine will auto-convert from float to int for us
        switch (pwfx->wFormatTag) {
            case WAVE_FORMAT_IEEE_FLOAT:
                pwfx->wFormatTag = WAVE_FORMAT_PCM;
                pwfx->wBitsPerSample = 16;
                pwfx->nBlockAlign = pwfx->nChannels * pwfx->wBitsPerSample / 8;
                pwfx->nAvgBytesPerSec = pwfx->nBlockAlign * pwfx->nSamplesPerSec;
                break;

            case WAVE_FORMAT_EXTENSIBLE:
                {
                    // naked scope for case-local variable
                    PWAVEFORMATEXTENSIBLE pEx = reinterpret_cast<PWAVEFORMATEXTENSIBLE>(pwfx);
                    if (IsEqualGUID(KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, pEx->SubFormat)) {
                        pEx->SubFormat = KSDATAFORMAT_SUBTYPE_PCM;
                        pEx->Samples.wValidBitsPerSample = 16;
                        pwfx->wBitsPerSample = 16;
                        pwfx->nBlockAlign = pwfx->nChannels * pwfx->wBitsPerSample / 8;
                        pwfx->nAvgBytesPerSec = pwfx->nBlockAlign * pwfx->nSamplesPerSec;
                    } else {
                        ERR(L"%s", L"Don't know how to coerce mix format to int-16");
                        return E_UNEXPECTED;
                    }
                }
                break;

            default:
                ERR(L"Don't know how to coerce WAVEFORMATEX with wFormatTag = 0x%08x to int-16", pwfx->wFormatTag);
                return E_UNEXPECTED;
        }
    }

    MMCKINFO ckRIFF = { 0 };
    MMCKINFO ckData = { 0 };

    if (NULL != hFile) {
        hr = WriteWaveHeader(hFile, pwfx, &ckRIFF, &ckData);
        if (FAILED(hr)) {
            // WriteWaveHeader does its own logging
            return hr;
        }
    }

    *pnFrames = 0;
    
    DWORD streamFlags = microphone ? 0 : AUDCLNT_STREAMFLAGS_LOOPBACK;
    if (eventDriven) streamFlags |= AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
    unsigned periodUs = 0;
    if (mode == CaptureMode::Minimum) {
        IAudioClient3* lowLatency = nullptr;
        hr = pAudioClient->QueryInterface(__uuidof(IAudioClient3), reinterpret_cast<void**>(&lowLatency));
        if (FAILED(hr)) {
            periodDetails.reason = L"WASAPI could not open IAudioClient3";
            periodDetails.error = hr;
            return hr;
        }
        ReleaseOnExit releaseLowLatency(lowLatency);
        UINT32 periodFrames = 0;
        hr = GetShortCapturePeriod(lowLatency, pwfx, microphone, speakerTrial, periodFrames, periodDetails);
        if (FAILED(hr)) return hr;
        if (microphone) {
            hr = lowLatency->InitializeSharedAudioStream(streamFlags, periodFrames, pwfx, nullptr);
        } else {
            hr = silentRender.Start(pMMDevice, pwfx, periodFrames);
            if (FAILED(hr)) {
                LOG(L"Shared speaker period request failed: hr = 0x%08x", hr);
                return E_FAIL;
            }
            hr = pAudioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, streamFlags, 0, 0, pwfx, nullptr);
        }
        if (SUCCEEDED(hr))
            periodUs = static_cast<unsigned>(static_cast<UINT64>(periodFrames) * 1000000 / pwfx->nSamplesPerSec);
    }
    else {
        hr = pAudioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, streamFlags, 0, 0, pwfx, nullptr);
    }
    if (FAILED(hr)) {
        ERR(L"IAudioClient::Initialize failed: hr = 0x%08x", hr);
        return hr;
    }

    // activate an IAudioCaptureClient
    IAudioCaptureClient *pAudioCaptureClient;
    hr = pAudioClient->GetService(
        __uuidof(IAudioCaptureClient),
        (void**)&pAudioCaptureClient
    );
    if (FAILED(hr)) {
        ERR(L"IAudioClient::GetService(IAudioCaptureClient) failed: hr = 0x%08x", hr);
        return hr;
    }
    ReleaseOnExit releaseAudioCaptureClient(pAudioCaptureClient);
    DWORD nTaskIndex = 0;
    HANDLE hTask = eventDriven ? AvSetMmThreadCharacteristicsW(L"Audio", &nTaskIndex) : nullptr;
    AvRevertMmThreadCharacteristicsOnExit unregisterMmcss(hTask);
    if (eventDriven) {
        hr = pAudioClient->SetEventHandle(hWakeUp);
        if (FAILED(hr)) return hr;
    } else {
        LARGE_INTEGER firstFire{};
        firstFire.QuadPart = -(std::max)(1LL, hnsDefaultDevicePeriod / 2);
        const auto periodMs = (std::max)(1L, static_cast<LONG>(hnsDefaultDevicePeriod / 20000));
        if (!SetWaitableTimer(hWakeUp, &firstFire, periodMs, nullptr, nullptr, FALSE))
            return HRESULT_FROM_WIN32(GetLastError());
    }
    
    // call IAudioClient::Start
    hr = pAudioClient->Start();
    if (FAILED(hr)) {
        ERR(L"IAudioClient::Start failed: hr = 0x%08x", hr);
        return hr;
    }
    AudioClientStopOnExit stopAudioClient(pAudioClient);

    if (pwfx->nSamplesPerSec)
        captureSampleRate.store(pwfx->nSamplesPerSec, std::memory_order_relaxed);
    started = true;
    activeCaptureMode[microphone].store(mode);
    LOG(L"Audio capture started: microphone=%u, mode=%u, period us=%u, fallback=%u",
        static_cast<unsigned>(microphone), static_cast<unsigned>(mode), periodUs, static_cast<unsigned>(isFallback));
    SetEvent(hStartedEvent);
    CaptureLatencyMeter latency(microphone);
    
    HANDLE waitArray[4] = { hStopEvent, hWakeUp };
    DWORD waitCount = 2;
    if (const HANDLE event = SourceChangeEvent()) waitArray[waitCount++] = event;
    const DWORD silentRenderIndex = waitCount;
    if (const HANDLE event = silentRender.WakeEvent()) waitArray[waitCount++] = event;
    bool firstPacket = true;
    unsigned discontinuities = 0;
    ULONGLONG discontinuityWindow = 0;
    ULONGLONG nextDeviceCheck = 0;
    const ULONGLONG startedAt = GetTickCount64();
    ULONGLONG lastPacketAt = startedAt;
    unsigned pollsWithPackets = 0;
    bool packetsSinceCheck = false;
    ULONGLONG captureDeadline = startedAt + healthCheckMs;
    ULONGLONG nextSpeakerActivityCheck = startedAt + packetStallMs;
    bool speakerActiveWithoutPackets = false;
    ULONGLONG retryAt = retryAfterMs ? startedAt + retryAfterMs : 0;
    const bool requireStableEvents = mode == CaptureMode::Event && retryAfterMs;
    ULONGLONG lastGoodPacket = 0;
    const auto releaseMeter = [](IAudioMeterInformation* meter) { meter->Release(); };
    std::unique_ptr<IAudioMeterInformation, decltype(releaseMeter)> speakerMeter(nullptr, releaseMeter);
    std::vector<BYTE> silenceForFile;

    for (;;) {
        const ULONGLONG now = GetTickCount64();
        if (microphone != GetCaptureMicFlag()) {
            hr = AUDCLNT_E_DEVICE_INVALIDATED;
            break;
        }
        if (requireStableEvents)
            shortPeriodDeadline[microphone].store(retryAt, std::memory_order_relaxed);
        if (now >= nextDeviceCheck) {
            nextDeviceCheck = now + healthCheckMs;

            IMMDevice* newDevice = nullptr;
            if (handler.m_pEnumerator) {
                const HRESULT deviceCheck = microphone
                    ? handler.m_pEnumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &newDevice)
                    : handler.CheckForDeviceChanges(&newDevice);
                if (IsRecoverableAudioClientError(deviceCheck)) {
                    hr = deviceCheck;
                    break;
                }
            }
            if (newDevice) {
                ReleaseOnExit releaseDevice(newDevice);
                LPWSTR currentId = nullptr, newId = nullptr;
                const HRESULT currentIdResult = pMMDevice->GetId(&currentId);
                const HRESULT newIdResult = newDevice->GetId(&newId);
                const bool changed = SUCCEEDED(currentIdResult) && SUCCEEDED(newIdResult) &&
                    wcscmp(currentId, newId) != 0;
                CoTaskMemFree(currentId);
                CoTaskMemFree(newId);
                if (changed) {
                    LOG(L"%s", L"Default audio endpoint changed; reopening capture");
                    hr = AUDCLNT_E_DEVICE_INVALIDATED;
                    break;
                }
            }
        }

        bool readPacket = false;
        for (;;) {
            UINT32 packetFrames = 0;
            hr = pAudioCaptureClient->GetNextPacketSize(&packetFrames);
            if (FAILED(hr)) {
                ERR(L"IAudioCaptureClient::GetNextPacketSize failed: hr = 0x%08x", hr);
                return hr;
            }
            if (!packetFrames) break;

            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            UINT64 packetTime100ns = 0;
            hr = pAudioCaptureClient->GetBuffer(&data, &frames, &flags, nullptr, &packetTime100ns);
            if (FAILED(hr)) {
                ERR(L"IAudioCaptureClient::GetBuffer failed: hr = 0x%08x", hr);
                return hr;
            }
            if (!frames) break; // AUDCLNT_S_BUFFER_EMPTY
            latency.Observe(packetTime100ns, flags);

            readPacket = true;
            const bool discontinuity = !firstPacket && (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY);
            firstPacket = false;
            if (discontinuity) {
                if (hFile) ResetAudioBuf();
                if (requireStableEvents) retryAt = now + retryAfterMs;
                if (eventDriven) {
                    if (!discontinuities || now - discontinuityWindow >= 2000) {
                        discontinuityWindow = now;
                        discontinuities = 0;
                    }
                    ++discontinuities;
                }
            }

            HRESULT writeResult = S_OK;
            if (!discontinuity || !hFile) {
                if (retryAt && (!lastGoodPacket || now - lastGoodPacket >= healthCheckMs))
                    retryAt = now + retryAfterMs;
                if (!discontinuity) lastGoodPacket = now;
                const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
                SetAudioBuf(silent ? nullptr : data, frames, pwfx, bInt16);
                Recording::Audio(silent ? nullptr : data, frames, *pwfx, bInt16,
                    (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) ? 0 : packetTime100ns);
                if (hFile) {
                    const LONG bytes = frames * pwfx->nBlockAlign;
                    if (silent) silenceForFile.resize(bytes, 0);
                    if (mmioWrite(hFile, reinterpret_cast<char*>(silent ? silenceForFile.data() : data),
                        bytes) != bytes) {
                        writeResult = E_FAIL;
                    }
                }
                *pnFrames += frames;
            }

            hr = pAudioCaptureClient->ReleaseBuffer(frames);
            if (FAILED(hr)) {
                ERR(L"IAudioCaptureClient::ReleaseBuffer failed: hr = 0x%08x", hr);
                return hr;
            }
            if (FAILED(writeResult)) return writeResult;
            if (discontinuity && discontinuities >= 3) {
                LOG(L"%s", L"Repeated audio packet discontinuities");
                return E_FAIL;
            }
        }

        const auto afterDrain = GetTickCount64();
        if (readPacket) {
            lastPacketAt = afterDrain;
            packetsSinceCheck = true;
            speakerActiveWithoutPackets = false;
        }
        // A live microphone produces packets even in silence. Speaker loopback
        // can legitimately go idle, so confirm playback before reopening it.
        if (!hFile && afterDrain - lastPacketAt >= packetStallMs) {
            bool expectsPackets = microphone;
            if (!microphone && afterDrain >= nextSpeakerActivityCheck) {
                nextSpeakerActivityCheck = afterDrain + healthCheckMs;
                if (!speakerMeter) {
                    IAudioMeterInformation* meter = nullptr;
                    if (SUCCEEDED(pMMDevice->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr,
                        reinterpret_cast<void**>(&meter))))
                        speakerMeter.reset(meter);
                }
                float peak = 0;
                const bool active = speakerMeter && SUCCEEDED(speakerMeter->GetPeakValue(&peak)) && peak > 0;
                // Give playback that just resumed from silence a chance to deliver packets.
                expectsPackets = speakerActiveWithoutPackets && active;
                speakerActiveWithoutPackets = active;
            }
            if (expectsPackets) {
                LOG(L"Audio capture stopped delivering packets: microphone=%u", static_cast<unsigned>(microphone));
                return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
            }
        }
        if (afterDrain >= captureDeadline) {
            if (eventDriven && packetsSinceCheck && ++pollsWithPackets >= 2) {
                LOG(L"%s", L"Audio capture is delivering packets without wake events");
                return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
            }
            if (!packetsSinceCheck) pollsWithPackets = 0;
            packetsSinceCheck = false;
            captureDeadline = afterDrain + healthCheckMs;
        }
        if (retryAt && afterDrain >= retryAt &&
            lastGoodPacket && afterDrain - lastGoodPacket < healthCheckMs) {
            if (!requireStableEvents || microphone) return retryFasterCapture;
            UINT32 periodFrames = 0;
            ShortPeriodDetails details;
            const HRESULT probe = QueryShortCapturePeriod(pAudioClient, pwfx, false, periodFrames, details);
            if (!IsShortPeriodUnsupported(probe)) return retryFasterCapture;
            // Keep the running stream open when the endpoint has no shorter period.
            MarkShortPeriodUnavailable(false, details, probe);
            retryAt = 0;
        }

        const DWORD waitResult = WaitForMultipleObjects(waitCount, waitArray, FALSE,
            static_cast<DWORD>(captureDeadline - afterDrain));
        if (waitResult == WAIT_OBJECT_0) {
            hr = S_OK;
            break;
        }
        if (waitResult == WAIT_OBJECT_0 + 1) {
            pollsWithPackets = 0;
            packetsSinceCheck = false;
            captureDeadline = GetTickCount64() + healthCheckMs;
        } else if (waitResult != WAIT_TIMEOUT &&
            (waitResult < WAIT_OBJECT_0 + 2 || waitResult >= WAIT_OBJECT_0 + waitCount)) {
            return waitResult == WAIT_FAILED ? HRESULT_FROM_WIN32(GetLastError()) : E_UNEXPECTED;
        }
        if (microphone != GetCaptureMicFlag()) {
            hr = AUDCLNT_E_DEVICE_INVALIDATED;
            break;
        }
        if (waitCount > silentRenderIndex && (waitResult == WAIT_OBJECT_0 + silentRenderIndex ||
            WaitForSingleObject(waitArray[silentRenderIndex], 0) == WAIT_OBJECT_0)) {
            hr = silentRender.Fill();
            if (FAILED(hr)) {
                LOG(L"Shared speaker stream failed: hr = 0x%08x", hr);
                return E_FAIL;
            }
        }
    }

    if (NULL != hFile) {
        const HRESULT finishResult = FinishWaveFile(hFile, &ckData, &ckRIFF);
        if (FAILED(finishResult)) return finishResult;
    }

    return hr;
}

HRESULT WriteWaveHeader(HMMIO hFile, LPCWAVEFORMATEX pwfx, MMCKINFO *pckRIFF, MMCKINFO *pckData) {
    MMRESULT result;

    // make a RIFF/WAVE chunk
    pckRIFF->ckid = MAKEFOURCC('R', 'I', 'F', 'F');
    pckRIFF->fccType = MAKEFOURCC('W', 'A', 'V', 'E');

    result = mmioCreateChunk(hFile, pckRIFF, MMIO_CREATERIFF);
    if (MMSYSERR_NOERROR != result) {
        ERR(L"mmioCreateChunk(\"RIFF/WAVE\") failed: MMRESULT = 0x%08x", result);
        return E_FAIL;
    }
    
    // make a 'fmt ' chunk (within the RIFF/WAVE chunk)
    MMCKINFO chunk;
    chunk.ckid = MAKEFOURCC('f', 'm', 't', ' ');
    result = mmioCreateChunk(hFile, &chunk, 0);
    if (MMSYSERR_NOERROR != result) {
        ERR(L"mmioCreateChunk(\"fmt \") failed: MMRESULT = 0x%08x", result);
        return E_FAIL;
    }

    // write the WAVEFORMATEX data to it
    LONG lBytesInWfx = sizeof(WAVEFORMATEX) + pwfx->cbSize;
    LONG lBytesWritten =
        mmioWrite(
            hFile,
            reinterpret_cast<PCHAR>(const_cast<LPWAVEFORMATEX>(pwfx)),
            lBytesInWfx
        );
    if (lBytesWritten != lBytesInWfx) {
        ERR(L"mmioWrite(fmt data) wrote %u bytes; expected %u bytes", lBytesWritten, lBytesInWfx);
        return E_FAIL;
    }

    // ascend from the 'fmt ' chunk
    result = mmioAscend(hFile, &chunk, 0);
    if (MMSYSERR_NOERROR != result) {
        ERR(L"mmioAscend(\"fmt \" failed: MMRESULT = 0x%08x", result);
        return E_FAIL;
    }
    
    // make a 'fact' chunk whose data is (DWORD)0
    chunk.ckid = MAKEFOURCC('f', 'a', 'c', 't');
    result = mmioCreateChunk(hFile, &chunk, 0);
    if (MMSYSERR_NOERROR != result) {
        ERR(L"mmioCreateChunk(\"fmt \") failed: MMRESULT = 0x%08x", result);
        return E_FAIL;
    }

    // write (DWORD)0 to it
    // this is cleaned up later
    DWORD frames = 0;
    lBytesWritten = mmioWrite(hFile, reinterpret_cast<PCHAR>(&frames), sizeof(frames));
    if (lBytesWritten != sizeof(frames)) {
        ERR(L"mmioWrite(fact data) wrote %u bytes; expected %u bytes", lBytesWritten, (UINT32)sizeof(frames));
        return E_FAIL;
    }

    // ascend from the 'fact' chunk
    result = mmioAscend(hFile, &chunk, 0);
    if (MMSYSERR_NOERROR != result) {
        ERR(L"mmioAscend(\"fact\" failed: MMRESULT = 0x%08x", result);
        return E_FAIL;
    }

    // make a 'data' chunk and leave the data pointer there
    pckData->ckid = MAKEFOURCC('d', 'a', 't', 'a');
    result = mmioCreateChunk(hFile, pckData, 0);
    if (MMSYSERR_NOERROR != result) {
        ERR(L"mmioCreateChunk(\"data\") failed: MMRESULT = 0x%08x", result);
        return E_FAIL;
    }

    return S_OK;
}

HRESULT FinishWaveFile(HMMIO hFile, MMCKINFO *pckRIFF, MMCKINFO *pckData) {
    MMRESULT result;

    result = mmioAscend(hFile, pckData, 0);
    if (MMSYSERR_NOERROR != result) {
        ERR(L"mmioAscend(\"data\" failed: MMRESULT = 0x%08x", result);
        return E_FAIL;
    }

    result = mmioAscend(hFile, pckRIFF, 0);
    if (MMSYSERR_NOERROR != result) {
        ERR(L"mmioAscend(\"RIFF/WAVE\" failed: MMRESULT = 0x%08x", result);
        return E_FAIL;
    }

    return S_OK;    
}
