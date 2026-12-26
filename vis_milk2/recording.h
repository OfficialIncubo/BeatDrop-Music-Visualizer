#pragma once
#include <windows.h>
#include <mmreg.h>
#include <string>

struct IDirect3DDevice9;
struct IDirect3DSurface9;

namespace Recording
{
    // Render thread only. Reset drops the readback surface, never the session.
    bool Active();
    bool ExportSdr(const std::wstring& source, std::wstring& message);
    bool Start(std::wstring& error);
    void Stop();
    void ResetSurface();
    bool FrameDue();
    bool WantsHdr();
    void FallbackToSdr();
    void Capture(IDirect3DDevice9* device, IDirect3DSurface9* source, int width, int height, float measuredFps);
    bool Poll(std::wstring& message, bool& failed);
    void Shutdown();

    // WASAPI thread. Copy only, with no encoder calls or blocking waits.
    void Audio(const BYTE* data, UINT32 frames, const WAVEFORMATEX& format,
               bool int16, UINT64 packetTime100ns) noexcept;

    // Crash reporter thread. Never join or enter application locks here.
    void RequestCrashSave() noexcept;
}
