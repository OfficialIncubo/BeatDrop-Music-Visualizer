// loopback-capture.h

#pragma once

struct IMMDevice;

// call CreateThread on this function
// feed it the address of a LoopbackCaptureThreadFunctionArguments
// it will capture via loopback from the IMMDevice
// and dump output to the HMMIO
// until the stop event is set
// any failures will be propagated back via hr

struct LoopbackCaptureThreadFunctionArguments {
    IMMDevice *pMMDevice;
    bool bInt16;
    HMMIO hFile;
    HANDLE hStartedEvent;
    HANDLE hStopEvent;
    UINT32 nFrames;
    HRESULT hr;
};

DWORD WINAPI LoopbackCaptureThreadFunction(LPVOID pContext);

UINT32 ReadAudioCaptureSampleRate();
void NotifyAudioCaptureSourceChanged();
bool ReadAudioCaptureLatency(bool microphone, double& milliseconds);

const wchar_t* ReadAudioCaptureMode(bool microphone);
struct ShortPeriodRetryInfo {
    unsigned attempts;
    unsigned limit;
    ULONGLONG nextRetryTick;
    const wchar_t* status;
};

ShortPeriodRetryInfo ReadShortPeriodRetryInfo(bool microphone);

struct ShortPeriodDetails {
    const wchar_t* reason = nullptr;
    HRESULT error = S_OK;
    UINT32 minimumFrames = 0;
    UINT32 defaultFrames = 0;
    DWORD sampleRate = 0;
};

bool ReadUnavailableShortPeriod(bool microphone, ShortPeriodDetails& details);

#include <string>
#include <vector>

struct AudioSource {
    bool microphone = false;
    std::wstring id; // Empty follows the Windows console default for this flow.
    unsigned revision = 0;
};
struct AudioSourceItem {
    AudioSource source;
    std::wstring label;
};
AudioSource CurrentAudioSource();
std::vector<AudioSourceItem> ListAudioSources();
void LoadAudioSource(const wchar_t* ini);
bool SelectAudioSource(const AudioSource& source, const wchar_t* ini);
