#pragma once

#include <windows.h>
#include <string>

// Runtime libraries are shipped beside the resources instead of the executable.
// The implementation always chooses the folder matching this binary's architecture.
namespace BeatDropPortableDll
{
    HMODULE LoadLibrary(const wchar_t* name);
    // Core graphics runtimes are OS-only; the compiler may use the SDK redist.
    HMODULE LoadGraphicsLibrary(const wchar_t* name);
    HMODULE LoadD3DX9();
    // A separate copy of the legacy compiler for background work, or null.
    HMODULE LoadBackgroundShaderCompiler();
    bool PreloadD3DX9();
    bool IsD3DX9Available();
    bool PreloadFFmpeg(std::wstring& error);
}
