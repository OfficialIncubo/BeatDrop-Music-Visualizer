#pragma once
#include <windows.h>
#include <mmdeviceapi.h>
#include "loopback-capture.h"

// Owned exclusively by the capture thread.
class AudioDeviceHandler {
public:
    AudioDeviceHandler() = default;
    AudioDeviceHandler(const AudioDeviceHandler&) = delete;
    AudioDeviceHandler& operator=(const AudioDeviceHandler&) = delete;
    ~AudioDeviceHandler();
    AudioSource source;
    bool SelectionChanged() const;
    HRESULT Resolve(IMMDevice** device);
private:
    IMMDeviceEnumerator* enumerator = nullptr;
};
