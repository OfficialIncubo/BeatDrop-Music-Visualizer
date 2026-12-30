#include "portable_dll_loader.h"

#include <delayimp.h>
#include <mutex>
#include <string>
#include <winver.h>
#include <libavcodec/version_major.h>
#include <libavformat/version_major.h>
#include <libavutil/version.h>
#include <libswresample/version_major.h>
#include <libswscale/version_major.h>

#pragma comment(lib, "version.lib")

namespace BeatDropPortableDll { HMODULE LoadGraphicsLibrary(const wchar_t* name); }

namespace
{
    #define BD_STRINGIFY_NAME(value) #value
    #define BD_STRINGIFY(value) BD_STRINGIFY_NAME(value)
    constexpr char kAvutil[] = "avutil-" BD_STRINGIFY(LIBAVUTIL_VERSION_MAJOR) ".dll";
    constexpr char kSwresample[] = "swresample-" BD_STRINGIFY(LIBSWRESAMPLE_VERSION_MAJOR) ".dll";
    constexpr char kAvcodec[] = "avcodec-" BD_STRINGIFY(LIBAVCODEC_VERSION_MAJOR) ".dll";
    constexpr char kAvformat[] = "avformat-" BD_STRINGIFY(LIBAVFORMAT_VERSION_MAJOR) ".dll";
    constexpr char kSwscale[] = "swscale-" BD_STRINGIFY(LIBSWSCALE_VERSION_MAJOR) ".dll";
    #undef BD_STRINGIFY
    #undef BD_STRINGIFY_NAME

#ifndef _DEBUG
    HRESULT ResolveFFmpegImports(const char* name)
    {
        __try
        {
            return __HrLoadAllImportsForDll(name);
        }
        __except (GetExceptionCode() == VcppException(ERROR_SEVERITY_ERROR, ERROR_MOD_NOT_FOUND) ||
            GetExceptionCode() == VcppException(ERROR_SEVERITY_ERROR, ERROR_PROC_NOT_FOUND) ?
            EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
        {
            return HRESULT_FROM_WIN32(LOWORD(GetExceptionCode()));
        }
    }
#endif

#ifdef _WIN64
    constexpr wchar_t kArchitectureFolder[] = L"x64";
#else
    constexpr wchar_t kArchitectureFolder[] = L"x86";
#endif

    bool IsManagedLibrary(const char* name)
    {
        if (!name)
            return false;

        return _strnicmp(name, "avcodec-", 8) == 0 ||
            _strnicmp(name, "avformat-", 9) == 0 ||
            _strnicmp(name, "avutil-", 7) == 0 ||
            _strnicmp(name, "swscale-", 8) == 0 ||
            _strnicmp(name, "swresample-", 11) == 0;
    }

    bool IsFfmpegLibrary(const char* name)
    {
        return name && (_strnicmp(name, "avcodec-", 8) == 0 ||
            _strnicmp(name, "avformat-", 9) == 0 ||
            _strnicmp(name, "avutil-", 7) == 0 ||
            _strnicmp(name, "swscale-", 8) == 0 ||
            _strnicmp(name, "swresample-", 11) == 0);
    }

    bool BuildPackagedLibraryDirectory(std::wstring& directory)
    {
        wchar_t executablePath[MAX_PATH] = {};
        const DWORD length = GetModuleFileNameW(nullptr, executablePath, _countof(executablePath));
        if (length == 0 || length >= _countof(executablePath))
            return false;

        std::wstring executable(executablePath, length);
        const std::wstring::size_type slash = executable.find_last_of(L"\\/");
        if (slash == std::wstring::npos)
            return false;

        directory = executable.substr(0, slash + 1);
        directory += L"BeatDrop Resources\\dlls\\";
        directory += kArchitectureFolder;
        directory += L"\\";
        return true;
    }

    bool BuildPackagedLibraryPath(const wchar_t* name, std::wstring& path)
    {
        if (!BuildPackagedLibraryDirectory(path))
            return false;

        path += name;
        return true;
    }

    HMODULE LoadFromPackage(const wchar_t* name)
    {
        std::wstring path;
        if (!BuildPackagedLibraryPath(name, path))
            return nullptr;

        // Supplying a full path keeps both architectures isolated and lets each
        // FFmpeg dependency resolve next to the DLL that imports it.
        return ::LoadLibraryW(path.c_str());
    }

    HMODULE FindOrLoadFromPackage(const wchar_t* name)
    {
        if (HMODULE library = GetModuleHandleW(name))
            return library;
        return LoadFromPackage(name);
    }

    bool IsRunningUnderWine()
    {
        // Wine exposes this private ntdll export specifically so applications
        // can select compatible workarounds without relying on an OS-version
        // check (which Wine may intentionally emulate).
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        return ntdll && GetProcAddress(ntdll, "wine_get_version") != nullptr;
    }

    bool LoadFfmpegRuntime()
    {
        // Discover the actual versioned filenames packaged by the build rather
        // than baking FFmpeg ABI suffixes into the loader.  The order accounts
        // for the normal dependency chain, and using full package paths keeps
        // the chosen architecture isolated.  A family that is not linked by a
        // future FFmpeg build is simply absent; the delay-load request below
        // remains the authoritative check for the DLL that BeatDrop needs.
        static const wchar_t* const componentPatterns[] = {
            L"avutil-*.dll",
            L"swresample-*.dll",
            L"avcodec-*.dll",
            L"avformat-*.dll",
            L"swscale-*.dll"
        };

        std::wstring directory;
        if (!BuildPackagedLibraryDirectory(directory))
            return false;

        for (const wchar_t* pattern : componentPatterns)
        {
            WIN32_FIND_DATAW file = {};
            const std::wstring searchPattern = directory + pattern;
            HANDLE search = FindFirstFileW(searchPattern.c_str(), &file);
            if (search == INVALID_HANDLE_VALUE)
                continue;

            do
            {
                if (!(file.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                {
                    // Keep going if an optional/stale DLL cannot load.  The
                    // exact delay-load target is checked immediately after
                    // this preloading pass and will fail cleanly if missing.
                    FindOrLoadFromPackage(file.cFileName);
                }
            } while (FindNextFileW(search, &file));

            FindClose(search);
        }

        return true;
    }

    FARPROC WINAPI DelayLoadHook(unsigned notification, PDelayLoadInfo delayInfo)
    {
        if (notification != dliNotePreLoadLibrary || !delayInfo)
            return nullptr;

        // Direct3D 11, DXGI and the shader compiler are delay-loaded so that the
        // program still starts where one of them is missing (Windows Vista and 7
        // without the updates). They come from Windows; only the compiler may
        // come from the package.
        if (delayInfo->szDll && (_stricmp(delayInfo->szDll, "d3d11.dll") == 0 || _stricmp(delayInfo->szDll, "dxgi.dll") == 0 ||
            _stricmp(delayInfo->szDll, "d3dcompiler_47.dll") == 0))
        {
            wchar_t graphicsName[32] = {};
            if (MultiByteToWideChar(CP_ACP, 0, delayInfo->szDll, -1, graphicsName, _countof(graphicsName)) == 0)
                return nullptr;
            return reinterpret_cast<FARPROC>(BeatDropPortableDll::LoadGraphicsLibrary(graphicsName));
        }

        if (!IsManagedLibrary(delayInfo->szDll))
            return nullptr;

        if (IsFfmpegLibrary(delayInfo->szDll) && !LoadFfmpegRuntime())
            return nullptr;

        wchar_t libraryName[MAX_PATH] = {};
        if (MultiByteToWideChar(CP_ACP, 0, delayInfo->szDll, -1, libraryName, _countof(libraryName)) == 0)
            return nullptr;

        return reinterpret_cast<FARPROC>(FindOrLoadFromPackage(libraryName));
    }
}

extern "C" const PfnDliHook __pfnDliNotifyHook2 = DelayLoadHook;

namespace BeatDropPortableDll
{
    bool PreloadFFmpeg(std::wstring& error)
    {
        static std::mutex mutex;
        static bool ready = false;
        const std::lock_guard<std::mutex> lock(mutex);
        if (ready) return true;

        const auto reportFailure = [&error](const char* name, bool incompatible)
        {
            wchar_t filename[MAX_PATH]{};
            MultiByteToWideChar(CP_ACP, 0, name, -1, filename, ARRAYSIZE(filename));
            error = incompatible ? L"Incompatible FFmpeg DLL: " : L"Could not load FFmpeg DLL: ";
            error += filename;
            error += L". Restore the bundled BeatDrop DLLs.";
            return false;
        };
        // Load dependencies before their importers. Retry on later attempts if the
        // user restores a missing DLL while BeatDrop is still running.
        for (const char* name : {kAvutil, kSwresample, kAvcodec, kAvformat, kSwscale})
        {
            wchar_t filename[MAX_PATH]{};
            MultiByteToWideChar(CP_ACP, 0, name, -1, filename, ARRAYSIZE(filename));
            if (!GetModuleHandleW(filename) && !BeatDropPortableDll::LoadLibrary(filename))
                return reportFailure(name, GetLastError() == ERROR_BAD_EXE_FORMAT);
        }
#ifndef _DEBUG
        for (const char* name : {kAvutil, kSwresample, kAvcodec, kAvformat, kSwscale})
        {
            const HRESULT loaded = ResolveFFmpegImports(name);
            if (FAILED(loaded))
                return reportFailure(name, HRESULT_CODE(loaded) == ERROR_PROC_NOT_FOUND);
        }
#endif
        ready = true;
        return true;
    }

    HMODULE LoadGraphicsLibrary(const wchar_t* name)
    {
        if (!name) return nullptr;
        const bool compiler = _wcsicmp(name, L"d3dcompiler_47.dll") == 0;
        if (!compiler && _wcsicmp(name, L"d3d11.dll") != 0 &&
            _wcsicmp(name, L"dxgi.dll") != 0) return nullptr;

        wchar_t directory[MAX_PATH] = {};
        const UINT length = GetSystemDirectoryW(directory, _countof(directory));
        if (length && length < _countof(directory)) {
            const std::wstring path = std::wstring(directory) + L"\\" + name;
            if (HMODULE library = ::LoadLibraryW(path.c_str())) return library;
        }
        // Never override the OS graphics stack with packaged runtime DLLs.
        return compiler ? LoadFromPackage(name) : nullptr;
    }

    HMODULE LoadLibrary(const wchar_t* name)
    {
        if (!name || !*name)
            return nullptr;

        if (HMODULE library = LoadFromPackage(name))
            return library;

        // Keep compatibility with existing development layouts and installs that
        // still place the dependency beside the executable.
        return ::LoadLibraryW(name);
    }

}
