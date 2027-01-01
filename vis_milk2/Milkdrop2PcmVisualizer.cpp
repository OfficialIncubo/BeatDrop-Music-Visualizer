#ifdef BEATDROP_BUILD_CRASH_LINE_MAP
#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#pragma comment(lib, "dbghelp.lib")

struct Line { DWORD rva; DWORD line; std::wstring filename; };
struct Region { DWORD begin, end; };
struct PackedLine { DWORD rva; WORD line; BYTE filename, length; };
struct Footer { char magic[8]; DWORD lineCount, filenameBytes; };
static_assert(sizeof(PackedLine) == 8 && sizeof(Footer) == 16);

struct Image
{
    DWORD64 base{};
    std::wstring sourceRoot;
    std::vector<Line> lines;
    std::vector<Region> functions;
};

BOOL CALLBACK ReadLine(PSRCCODEINFOW record, void* context)
{
    auto& image = *static_cast<Image*>(context);
    if (record->Address < image.base || record->Address - image.base > MAXDWORD) return TRUE;
    std::wstring filename;
    if (_wcsnicmp(record->FileName, image.sourceRoot.c_str(), image.sourceRoot.size()) == 0 &&
        record->LineNumber && record->LineNumber <= MAXWORD)
        filename = std::filesystem::path(record->FileName).filename().wstring();
    image.lines.push_back({static_cast<DWORD>(record->Address - image.base), record->LineNumber, std::move(filename)});
    return TRUE;
}

BOOL CALLBACK ReadFunction(PSYMBOL_INFOW record, ULONG size, void* context)
{
    auto& image = *static_cast<Image*>(context);
    if (!(record->Flags & SYMFLAG_FUNCTION) && record->Tag != 5) return TRUE;
    size = std::max(size, record->Size);
    if (size && record->Address >= image.base && record->Address - image.base <= MAXDWORD - size)
    {
        const auto start = static_cast<DWORD>(record->Address - image.base);
        image.functions.push_back({start, start + size});
    }
    return TRUE;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc != 5)
    {
        fwprintf(stderr, L"Usage: embed-crash-lines <exe> <symbol directory> <source root> <output exe>\n");
        return 1;
    }
    Image image{};
    image.sourceRoot = std::filesystem::absolute(argv[3]).wstring() + L"\\";
    HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_EXACT_SYMBOLS | SYMOPT_DEFERRED_LOADS |
        SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
    if (!SymInitializeW(process, argv[2], FALSE)) return 2;
    image.base = SymLoadModuleExW(process, nullptr, argv[1], nullptr, 0x10000000, 0, nullptr, 0);
    const bool hasLines = image.base &&
        SymEnumLinesW(process, image.base, nullptr, nullptr, ReadLine, &image);
    const DWORD lineError = hasLines ? 0 : GetLastError();
    const bool hasFunctions = image.base &&
        SymEnumSymbolsW(process, image.base, nullptr, ReadFunction, &image);
    const DWORD functionError = hasFunctions ? 0 : GetLastError();
    SymCleanup(process);
    if (!hasLines || !hasFunctions || image.lines.empty() || image.functions.empty())
    {
        fprintf(stderr, "Symbol enumeration failed: base 0x%llX, lines %zu (%lu), functions %zu (%lu).\n",
            image.base, image.lines.size(), lineError, image.functions.size(), functionError);
        return 3;
    }

    std::sort(image.lines.begin(), image.lines.end(), [](const Line& a, const Line& b)
    {
        if (a.rva != b.rva) return a.rva < b.rva;
        if (a.filename.empty() != b.filename.empty()) return !a.filename.empty();
        return a.filename < b.filename || (a.filename == b.filename && a.line < b.line);
    });
    image.lines.erase(std::unique(image.lines.begin(), image.lines.end(),
        [](const Line& a, const Line& b) { return a.rva == b.rva; }), image.lines.end());
    std::sort(image.functions.begin(), image.functions.end(), [](const Region& a, const Region& b)
    {
        return a.begin < b.begin || (a.begin == b.begin && a.end > b.end);
    });

    std::vector<PackedLine> lines;
    std::map<std::wstring, BYTE> fileIndices;
    std::string filenames;
    size_t function = 0;
    DWORD functionEnd = 0;
    for (size_t i = 0; i < image.lines.size(); ++i)
    {
        const auto& line = image.lines[i];
        if (line.filename.empty()) continue;
        while (function < image.functions.size() && image.functions[function].begin <= line.rva)
        {
            functionEnd = std::max(functionEnd, image.functions[function].end);
            ++function;
        }
        // Only report a line within its instruction range. For unknown function
        // boundaries, keep the exact address and leave neighboring bytes unmapped.
        const DWORD end = functionEnd > line.rva ? functionEnd : line.rva + 1;
        const DWORD next = i + 1 < image.lines.size() ? image.lines[i + 1].rva : end;
        const auto length = static_cast<BYTE>(std::min<DWORD>(255, std::min(end, next) - line.rva));
        if (!length) continue;

        auto file = fileIndices.find(line.filename);
        if (file == fileIndices.end())
        {
            if (fileIndices.size() >= 256) return 4;
            char utf8[MAX_PATH * 4]{};
            const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, line.filename.c_str(),
                -1, utf8, sizeof(utf8), nullptr, nullptr);
            if (!count) return 5;
            filenames.append(utf8, count);
            file = fileIndices.emplace(line.filename, static_cast<BYTE>(fileIndices.size())).first;
        }
        lines.push_back({line.rva, static_cast<WORD>(line.line), file->second, length});
    }
    if (lines.empty()) return 6;

    // The overlay is appended after linking. Section RVAs and the PDB identity stay intact.
    std::filesystem::copy_file(argv[1], argv[4], std::filesystem::copy_options::overwrite_existing);
    std::ofstream output(std::filesystem::path(argv[4]), std::ios::binary | std::ios::app);
    const auto offset = std::filesystem::file_size(argv[4]);
    for (size_t i = offset % alignof(PackedLine); i && i < alignof(PackedLine); ++i) output.put('\0');
    const Footer footer{{'B','D','L','I','N','E','S','1'},
        static_cast<DWORD>(lines.size()), static_cast<DWORD>(filenames.size())};
    output.write(reinterpret_cast<const char*>(lines.data()), lines.size() * sizeof(PackedLine));
    output.write(filenames.data(), filenames.size());
    output.write(reinterpret_cast<const char*>(&footer), sizeof(footer));
    output.close();
    if (!output) return 7;
    printf("Embedded %zu instruction ranges from %zu source files (%zu bytes).\n",
        lines.size(), fileIndices.size(), lines.size() * sizeof(PackedLine) + filenames.size() + sizeof(Footer));
}
#else

//
// =================================================================
//
// BeatDrop Music Visualizer
//
// Author : Maxim Volskiy (https://github.com/mvsoft74/BeatDrop)
//
// From the readme :
// BeatDrop is a stand - alone implementation of the amazing Milkdrop2 Winamp plug-in.
// It lets you experience the stunning visual 2D effects with your music player of choice.
// No additional configuration steps needed!Just start BeatDrop and play your music.
// Use BeatDrop with your favourite Music player.
//
// The concept is realized by using audio loopback capture by Matthew van Eerde
// https://github.com/mvaneerde/blog
//
// =================================================================
//
//	                  Modified for Spout output
//
//                https://github.com/leadedge/BeatDrop
//
//					      Lynn Jarvis 2018-2023
//
//                       http://spout.zeal.co/
//
// Spout output can be imported into any host program with Spout support
// or by using the SpoutReceiver FreeframeGL plugin for Freeframe hosts.
// The visuals will then react to audio generated by the host itself.
// Search for "SPOUT" to find code changes.
//
//	Key functions changed slightly :
//
//  ESC  exit help / menus
//
//  F1   help
//  F4   preset name
//  F5   frames per second
//  F6   preset rating
//  F8   change preset folder
//	F9   toggle max fps 60/30
//  F12  show / hide render window
//
//  PRESET BROWSING :
//  SPACE     soft transition to next preset
//  H         instant hard cut to next preset
//  BACKSPACE go back to previous preset
//  ` or ~lock / unlock current preset
//  R         toggle random / sequential preset order
//  L         load specific preset
//  + / -rate current preset(better / worse)
//
//  PRESET EDITING AND SAVING
//  M    show / hide preset - editing Menu
//  S    save new preset
//  A    do random mini - mash - up
//  D    toggle warp & comp shader locks
//
// Revisons : see plugin.cpp
// NOTE : The device must be D3D9ex and not D3D9.
// See : void InitD3d(HWND hwnd, int width, int height)
// Changes throughout. Search for "DX9EX".
// Credit : Patrick Pomerleau - NEST Immersion.
//
// =================================================================
//
// Licencing :
//
// BeatDrop Copyright (c) 2018 Maxim Volskiy and individual contributors
// licenced with the 3-Clause BSD License (https://opensource.org/licenses/BSD-3-Clause) 
// with the exception of where otherwise noted.
//
// Original MilkDrop code by Ryan Geiss and Rovastar (John Baker)
// https://sourceforge.net/projects/milkdrop2/
//
// =================================================================
//
// Spout modifications : Copyright(C) 2018-2023, Lynn Jarvis. All rights reserved.
//
// licenced with 3-Clause BSD License.
//
// Redistribution and use in source and binary forms, with or without modification,
// are permitted provided that the following conditions are met :
// 
// 1. Redistributions of source code must retain the above copyright notice,
// this list of conditions and the following disclaimer.
// 
// 2. Redistributions in binary form must reproduce the above copyright notice,
// this list of conditions and the following disclaimer in the documentation
// and/or other materials provided with the distribution.
//
// 3. Neither the name of the copyright holder nor the names of its contributors
// may be used to endorse or promote products derived from this software without
// specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"	AND ANY
// EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
// OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE	ARE DISCLAIMED.
// IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,
// INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES(INCLUDING, BUT NOT LIMITED TO,
// PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
// LIABILITY, OR TORT(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
// 
// =================================================================

#ifdef DEBUG
#define _CRTDBG_MAP_ALLOC
#endif

#include <stdlib.h>
#include <malloc.h>
#include <crtdbg.h>

#include <windows.h>
#include <process.h>
#include "dx11/dx11gfx.h"
#include <math.h>
#include <dwmapi.h>
#include <filesystem>
#include <sstream>
#include <locale>
#include <codecvt>
#include <commdlg.h>
#include <delayimp.h>
#include <strsafe.h>
#include <winver.h>
#include <shellapi.h>
#include <shlobj.h>
#include <deque>
#include <string_view>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "version.lib")

#include "plugin.h"
#include "recording.h"
#include "resource.h"
#include "preset_taskbar.h"
#include "pluginshell.h"
#include "Milkdrop2PcmVisualizer.h"

namespace fs = std::filesystem;

#include <mutex>
#include <atomic>

//#include <core/sdk/constants.h>
//#include <core/sdk/IPcmVisualizer.h>
//#include <core/sdk/IPlaybackRemote.h>

#include "..\audio\common.h"

#ifndef COMPILE_AS_DLL
namespace
{
    enum CrashAction { SaveCrashLog = 1001, CopyCrashLog, RestartBeatDrop };
    enum CrashReporterState : LONG { ReporterIdle, ReportingCrash, ReporterStopping };
    constexpr DWORD kDelayModuleNotFound = VcppException(ERROR_SEVERITY_ERROR, ERROR_MOD_NOT_FOUND);
    constexpr DWORD kDelayProcedureNotFound = VcppException(ERROR_SEVERITY_ERROR, ERROR_PROC_NOT_FOUND);

    struct CrashSourceLine
    {
        DWORD rva;
        WORD line;
        BYTE filename;
        BYTE length;
    };

    struct CrashSourceFooter
    {
        char magic[8];
        DWORD lineCount;
        DWORD filenameBytes;
    };
    static_assert(sizeof(CrashSourceLine) == 8 && sizeof(CrashSourceFooter) == 16);

    struct CrashDetails
    {
        DWORD code{};
        DWORD thread{};
        ULONG_PTR instruction{};
        ULONG_PTR accessType{};
        ULONG_PTR accessedAddress{};
        ULONG_PTR delayLoadInfo{};
        bool hasAccessInfo{};
    };

    struct CrashReporter
    {
        HANDLE request{};
        HANDLE dialogReady{};
        HANDLE thread{};
        DWORD threadId{};
        LPTOP_LEVEL_EXCEPTION_FILTER previousFilter{};
        volatile LONG state{ReporterIdle};
        CrashDetails fault{};
        HMODULE executableModule{};
        wchar_t executable[MAX_PATH]{};
        wchar_t version[48] = L"Unavailable";
        wchar_t report[2048]{};
        const void* imageView{};
        const CrashSourceLine* lines{};
        size_t lineCount{};
        const char* filenames[256]{};
    } crashReporter;

    void ReadCrashBuildInfo()
    {
        crashReporter.executableModule = GetModuleHandleW(nullptr);
        if (!crashReporter.executable[0]) return;

        alignas(DWORD) BYTE versionData[4096]{};
        const DWORD versionSize = GetFileVersionInfoSizeW(crashReporter.executable, nullptr);
        if (versionSize && versionSize <= sizeof(versionData) &&
            GetFileVersionInfoW(crashReporter.executable, 0, versionSize, versionData))
        {
            void* value{};
            UINT length{};
            if (VerQueryValueW(versionData, L"\\", &value, &length) && length >= sizeof(VS_FIXEDFILEINFO))
            {
                const auto& version = *static_cast<const VS_FIXEDFILEINFO*>(value);
                StringCchPrintfW(crashReporter.version, ARRAYSIZE(crashReporter.version), L"%u.%u.%u.%u",
                    static_cast<unsigned>(HIWORD(version.dwProductVersionMS)),
                    static_cast<unsigned>(LOWORD(version.dwProductVersionMS)),
                    static_cast<unsigned>(HIWORD(version.dwProductVersionLS)),
                    static_cast<unsigned>(LOWORD(version.dwProductVersionLS)));
            }
        }

        HANDLE image = CreateFileW(crashReporter.executable, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (image == INVALID_HANDLE_VALUE) return;
        LARGE_INTEGER size{};
        HANDLE mapping{};
        if (GetFileSizeEx(image, &size) && size.QuadPart >= sizeof(CrashSourceFooter) &&
            static_cast<ULONGLONG>(size.QuadPart) <= SIZE_MAX)
            mapping = CreateFileMappingW(image, nullptr, PAGE_READONLY, 0, 0, nullptr);
        CloseHandle(image);
        if (!mapping) return;
        const auto* bytes = static_cast<const BYTE*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
        CloseHandle(mapping);
        if (!bytes) return;

        const size_t payloadEnd = static_cast<size_t>(size.QuadPart) - sizeof(CrashSourceFooter);
        CrashSourceFooter footer{};
        CopyMemory(&footer, bytes + payloadEnd, sizeof(footer));
        if (memcmp(footer.magic, "BDLINES1", sizeof(footer.magic)) == 0 &&
            footer.filenameBytes && footer.filenameBytes <= payloadEnd && footer.lineCount &&
            footer.lineCount <= (payloadEnd - footer.filenameBytes) / sizeof(CrashSourceLine))
        {
            const auto* names = reinterpret_cast<const char*>(bytes + payloadEnd - footer.filenameBytes);
            const char* end = names + footer.filenameBytes;
            size_t fileCount = 0;
            while (names < end && fileCount < ARRAYSIZE(crashReporter.filenames))
            {
                const auto* terminator = static_cast<const char*>(memchr(names, '\0', end - names));
                if (!terminator || terminator == names) break;
                crashReporter.filenames[fileCount++] = names;
                names = terminator + 1;
            }
            const size_t start = payloadEnd - footer.filenameBytes -
                static_cast<size_t>(footer.lineCount) * sizeof(CrashSourceLine);
            if (names == end && fileCount && start % alignof(CrashSourceLine) == 0)
            {
                const auto* lines = reinterpret_cast<const CrashSourceLine*>(bytes + start);
                size_t valid = 0;
                for (; valid < footer.lineCount; ++valid)
                    if (!lines[valid].line || !lines[valid].length || lines[valid].filename >= fileCount ||
                        (valid && lines[valid].rva <= lines[valid - 1].rva)) break;
                if (valid == footer.lineCount)
                {
                    crashReporter.imageView = bytes;
                    crashReporter.lines = lines;
                    crashReporter.lineCount = valid;
                    return;
                }
            }
        }
        UnmapViewOfFile(bytes);
    }

    bool FindCrashSourceLine(HMODULE module, ULONG_PTR rva, wchar_t* text, size_t capacity)
    {
        if (module != crashReporter.executableModule || !crashReporter.lines || rva > MAXDWORD) return false;
        size_t first = 0, last = crashReporter.lineCount;
        while (first < last)
        {
            const size_t middle = first + (last - first) / 2;
            if (crashReporter.lines[middle].rva <= rva) first = middle + 1;
            else last = middle;
        }
        if (!first) return false;
        const auto& entry = crashReporter.lines[first - 1];
        if (rva - entry.rva >= entry.length) return false;
        wchar_t name[MAX_PATH]{};
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, crashReporter.filenames[entry.filename],
            -1, name, ARRAYSIZE(name))) return false;
        return SUCCEEDED(StringCchPrintfW(text, capacity, L"%s:%u", name, static_cast<unsigned>(entry.line)));
    }

    const wchar_t* CrashExceptionName(DWORD code)
    {
        switch (code)
        {
        case EXCEPTION_ACCESS_VIOLATION: return L"Access violation";
        case EXCEPTION_STACK_OVERFLOW: return L"Stack overflow";
        case EXCEPTION_ILLEGAL_INSTRUCTION: return L"Illegal instruction";
        case EXCEPTION_IN_PAGE_ERROR: return L"In-page error";
        case EXCEPTION_INT_DIVIDE_BY_ZERO: return L"Integer division by zero";
        case EXCEPTION_FLT_DIVIDE_BY_ZERO: return L"Floating-point division by zero";
        case kDelayModuleNotFound: return L"Required DLL or dependency could not load";
        case kDelayProcedureNotFound: return L"Required DLL export could not be found";
        case 0xE06D7363: return L"Unhandled Microsoft C++ exception";
        default: return L"Unhandled exception";
        }
    }

    void FormatDelayLoadDetail(ULONG_PTR address, wchar_t* text, size_t capacity)
    {
        DelayLoadInfo details{};
        const HANDLE process = GetCurrentProcess();
        if (!address || !ReadProcessMemory(process, reinterpret_cast<const void*>(address),
            &details, sizeof(details), nullptr) || details.cb != sizeof(details) || !details.szDll)
            return;

        wchar_t name[128]{};
        for (size_t i = 0; i < ARRAYSIZE(name) - 1; ++i)
        {
            char character{};
            if (!ReadProcessMemory(process, details.szDll + i, &character, sizeof(character), nullptr))
                return;
            if (!character)
            {
                if (i) StringCchPrintfW(text, capacity, L"Requested DLL: %s\r\nLoader error: %lu\r\n",
                    name, details.dwLastError);
                return;
            }
            if (character < 32 || character > 126) return;
            name[i] = static_cast<unsigned char>(character);
        }
    }

    void FormatCrashReport()
    {
        const auto& fault = crashReporter.fault;
        wchar_t location[MAX_PATH + 48] = L"Module offset unavailable";
        wchar_t source[MAX_PATH + 32] = L"Unavailable for this address";
        HMODULE module{};
        wchar_t modulePath[MAX_PATH]{};
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(fault.instruction), &module))
        {
            const auto length = GetModuleFileNameW(module, modulePath, ARRAYSIZE(modulePath));
            const wchar_t* name = length && length < ARRAYSIZE(modulePath) ? modulePath : L"Unknown module";
            if (const auto* separator = wcsrchr(name, L'\\')) name = separator + 1;
            const auto rva = fault.instruction - reinterpret_cast<ULONG_PTR>(module);
            StringCchPrintfW(location, ARRAYSIZE(location), L"%s + 0x%llX", name,
                static_cast<unsigned long long>(rva));
            FindCrashSourceLine(module, rva, source, ARRAYSIZE(source));
        }

        wchar_t access[160]{};
        if (fault.hasAccessInfo)
        {
            const auto* operation = fault.accessType == 0 ? L"Read" : fault.accessType == 1 ?
                L"Write" : fault.accessType == 8 ? L"Execute" : L"Unknown access";
            StringCchPrintfW(access, ARRAYSIZE(access), L"Memory access: %s at 0x%p\r\n",
                operation, reinterpret_cast<void*>(fault.accessedAddress));
        }
        wchar_t dependency[200]{};
        FormatDelayLoadDetail(fault.delayLoadInfo, dependency, ARRAYSIZE(dependency));
        SYSTEMTIME utc{};
        GetSystemTime(&utc);
        StringCchPrintfW(crashReporter.report, ARRAYSIZE(crashReporter.report),
            L"Exception: %s (0x%08lX)\r\n"
            L"Location: %s\r\n"
            L"Instruction address: 0x%p\r\n"
            L"%s%s"
            L"Process ID: %lu\r\n"
            L"Thread ID: %lu\r\n"
            L"Timestamp (UTC): %04u-%02u-%02u %02u:%02u:%02u\r\n"
            L"BeatDrop build: %s (%hs %hs)\r\n"
            L"Source line: %s",
            CrashExceptionName(fault.code), fault.code, location, reinterpret_cast<void*>(fault.instruction),
            access, dependency, GetCurrentProcessId(), fault.thread, static_cast<unsigned>(utc.wYear),
            static_cast<unsigned>(utc.wMonth), static_cast<unsigned>(utc.wDay),
            static_cast<unsigned>(utc.wHour), static_cast<unsigned>(utc.wMinute),
            static_cast<unsigned>(utc.wSecond), crashReporter.version, __DATE__, __TIME__, source);
    }

    void WriteCrashLog(HWND dialog)
    {
        wchar_t path[MAX_PATH] = L"BeatDrop-crash.txt";
        OPENFILENAMEW picker{};
        picker.lStructSize = sizeof(picker);
        picker.hwndOwner = dialog;
        picker.lpstrFilter = L"Text logs (*.txt)\0*.txt\0All files (*.*)\0*.*\0";
        picker.lpstrFile = path;
        picker.nMaxFile = ARRAYSIZE(path);
        picker.lpstrDefExt = L"txt";
        picker.Flags = OFN_EXPLORER | OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetSaveFileNameW(&picker))
        {
            if (CommDlgExtendedError())
                MessageBoxW(dialog, L"The file picker could not open.", L"Save log", MB_OK | MB_ICONERROR);
            return;
        }

        char utf8[3 * ARRAYSIZE(crashReporter.report)]{};
        const int length = WideCharToMultiByte(CP_UTF8, 0, crashReporter.report, -1,
            utf8, ARRAYSIZE(utf8), nullptr, nullptr);
        if (length)
        {
            const HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, nullptr,
                CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file != INVALID_HANDLE_VALUE)
            {
                DWORD written{};
                const DWORD bytes = static_cast<DWORD>(length - 1);
                const bool saved = WriteFile(file, utf8, bytes, &written, nullptr) && written == bytes;
                CloseHandle(file);
                if (saved) return;
            }
        }
        MessageBoxW(dialog, L"The crash log could not be saved.", L"Save log", MB_OK | MB_ICONERROR);
    }

    bool CopyCrashReport(HWND dialog)
    {
        const size_t bytes = (wcslen(crashReporter.report) + 1) * sizeof(wchar_t);
        const HGLOBAL text = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (!text) return false;
        bool copied = false;
        if (void* data = GlobalLock(text))
        {
            CopyMemory(data, crashReporter.report, bytes);
            GlobalUnlock(text);
            if (OpenClipboard(dialog))
            {
                copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, text) != nullptr;
                CloseClipboard();
            }
        }
        if (!copied) GlobalFree(text);
        return copied;
    }

    HWND CrashControl(HWND dialog, HWND after, LPCWSTR type, LPCWSTR text, int id,
        DWORD style, DWORD extendedStyle, RECT bounds)
    {
        const HWND control = CreateWindowExW(extendedStyle, type, text, WS_CHILD | WS_VISIBLE | style,
            bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
            dialog, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
        if (control)
        {
            SendMessageW(control, WM_SETFONT, SendMessageW(dialog, WM_GETFONT, 0, 0), FALSE);
            SetWindowPos(control, after, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        return control;
    }

    RECT FitCrashDialog(HWND dialog)
    {
        RECT client{};
        GetClientRect(dialog, &client);
        MONITORINFO monitor{sizeof(monitor)};
        if (!GetMonitorInfoW(MonitorFromWindow(dialog, MONITOR_DEFAULTTONEAREST), &monitor))
            return client;
        RECT current{};
        if (!GetWindowRect(dialog, &current)) return client;

        const auto& work = monitor.rcWork;
        const LONG width = (std::min)(current.right - current.left, work.right - work.left);
        const LONG height = (std::min)(current.bottom - current.top, work.bottom - work.top);
        SetWindowPos(dialog, nullptr, work.left + (work.right - work.left - width) / 2,
            work.top + (work.bottom - work.top - height) / 2, width, height,
            SWP_NOZORDER | SWP_NOACTIVATE);
        GetClientRect(dialog, &client);
        return client;
    }

    INT_PTR CALLBACK CrashDialogProc(HWND dialog, UINT message, WPARAM wParam, LPARAM)
    {
        switch (message)
        {
        case WM_INITDIALOG:
        {
            const HICON icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_PLUGIN_ICON));
            if (icon)
            {
                SendMessageW(dialog, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
                SendMessageW(dialog, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
            }
            const RECT client = FitCrashDialog(dialog);
            RECT units{10, 8, 8, 19};
            MapDialogRect(dialog, &units);
            RECT summary{0, 0, 0, 24};
            MapDialogRect(dialog, &summary);
            const LONG marginX = units.left, marginY = units.top;
            const LONG gap = units.right;
            const LONG right = client.right - marginX;
            const LONG buttonsBottom = client.bottom - marginY;
            const LONG buttonsTop = buttonsBottom - units.bottom;
            const LONG buttonWidth = (right - marginX - 3 * gap) / 4;
            const LONG logTop = marginY + summary.bottom;
            HWND last = CrashControl(dialog, HWND_TOP, L"STATIC",
                L"BeatDrop Music Visualizer has caused an unexpected crash. Check the log below for details",
                -1, 0, 0, {marginX, marginY, right, logTop});
            last = CrashControl(dialog, last, L"EDIT", crashReporter.report, 1000,
                WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                WS_EX_CLIENTEDGE, {marginX, logTop, right, buttonsTop - marginY});
            const struct { int id; LPCWSTR label; DWORD style; } actions[] = {
                {SaveCrashLog, L"&Save log", BS_PUSHBUTTON},
                {CopyCrashLog, L"&Copy log", BS_PUSHBUTTON},
                {RestartBeatDrop, L"&Restart", BS_PUSHBUTTON},
                {IDCANCEL, L"E&xit", BS_DEFPUSHBUTTON},
            };
            LONG x = marginX;
            for (const auto& action : actions)
            {
                last = CrashControl(dialog, last, L"BUTTON", action.label, action.id,
                    WS_TABSTOP | action.style, 0, {x, buttonsTop, x + buttonWidth, buttonsBottom});
                x += buttonWidth + gap;
            }
            SetFocus(GetDlgItem(dialog, IDCANCEL));
            SetEvent(crashReporter.dialogReady);
            return FALSE;
        }
        case WM_COMMAND:
            switch (LOWORD(wParam))
            {
            case SaveCrashLog: WriteCrashLog(dialog); return TRUE;
            case CopyCrashLog:
                if (!CopyCrashReport(dialog))
                    MessageBoxW(dialog, L"The clipboard is unavailable.", L"Copy log", MB_OK | MB_ICONERROR);
                return TRUE;
            case RestartBeatDrop:
            {
                STARTUPINFOW startup{};
                startup.cb = sizeof(startup);
                PROCESS_INFORMATION process{};
                if (crashReporter.executable[0] && CreateProcessW(crashReporter.executable, nullptr,
                    nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
                {
                    CloseHandle(process.hThread);
                    CloseHandle(process.hProcess);
                    EndDialog(dialog, RestartBeatDrop);
                }
                else MessageBoxW(dialog, L"BeatDrop could not restart.", L"Restart", MB_OK | MB_ICONERROR);
                return TRUE;
            }
            case IDCANCEL: EndDialog(dialog, IDCANCEL); return TRUE;
            }
            break;
        case WM_CLOSE: EndDialog(dialog, IDCANCEL); return TRUE;
        }
        return FALSE;
    }

    DWORD WINAPI CrashReporterThread(void*)
    {
        if (WaitForSingleObject(crashReporter.request, INFINITE) != WAIT_OBJECT_0 ||
            InterlockedCompareExchange(&crashReporter.state, ReporterIdle, ReporterIdle) != ReportingCrash)
            return 0;
        Recording::RequestCrashSave();
        FormatCrashReport();

        // Build the native dialog in memory so the executable needs no extra resources.
        struct alignas(DWORD) CrashTemplate
        {
            DLGTEMPLATE header;
            WORD menu;
            WORD windowClass;
            wchar_t title[ARRAYSIZE(L"BeatDrop Crash Report")];
            WORD fontSize;
            wchar_t font[ARRAYSIZE(L"Segoe UI")];
        };
        const CrashTemplate layout{
            {WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER | DS_SETFONT,
                WS_EX_TOPMOST, 0, 0, 0, 342, 154},
            0, 0, L"BeatDrop Crash Report", 9, L"Segoe UI"
        };
        if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &layout.header, nullptr,
            CrashDialogProc, 0) == -1)
        {
            SetEvent(crashReporter.dialogReady);
            MessageBoxW(nullptr, crashReporter.report, L"BeatDrop Crash Report",
                MB_OK | MB_ICONERROR | MB_TOPMOST);
        }
        TerminateProcess(GetCurrentProcess(), crashReporter.fault.code);
        return 0;
    }

    LONG WINAPI ReportUnhandledCrash(EXCEPTION_POINTERS* exception)
    {
        if (!exception || !exception->ExceptionRecord || GetCurrentThreadId() == crashReporter.threadId ||
            InterlockedCompareExchange(&crashReporter.state, ReportingCrash, ReporterIdle) != ReporterIdle)
            return EXCEPTION_CONTINUE_SEARCH;

        const auto& record = *exception->ExceptionRecord;
        auto& fault = crashReporter.fault;
        fault.code = record.ExceptionCode;
        fault.thread = GetCurrentThreadId();
        fault.instruction = reinterpret_cast<ULONG_PTR>(record.ExceptionAddress);
        if ((fault.code == kDelayModuleNotFound || fault.code == kDelayProcedureNotFound) &&
            record.NumberParameters >= 1)
            fault.delayLoadInfo = record.ExceptionInformation[0];
        fault.hasAccessInfo = (fault.code == EXCEPTION_ACCESS_VIOLATION ||
            fault.code == EXCEPTION_IN_PAGE_ERROR) && record.NumberParameters >= 2;
        if (fault.hasAccessInfo)
        {
            fault.accessType = record.ExceptionInformation[0];
            fault.accessedAddress = record.ExceptionInformation[1];
        }
        if (SetEvent(crashReporter.request) &&
            WaitForSingleObject(crashReporter.dialogReady, 8000) == WAIT_OBJECT_0)
            WaitForSingleObject(crashReporter.thread, INFINITE);
        return EXCEPTION_CONTINUE_SEARCH;
    }

    void StartCrashReporter()
    {
        const auto pathLength = GetModuleFileNameW(nullptr, crashReporter.executable,
            ARRAYSIZE(crashReporter.executable));
        if (pathLength >= ARRAYSIZE(crashReporter.executable)) crashReporter.executable[0] = 0;
        ReadCrashBuildInfo();
        crashReporter.request = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        crashReporter.dialogReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (crashReporter.request && crashReporter.dialogReady)
            crashReporter.thread = CreateThread(nullptr, 0, CrashReporterThread, nullptr, 0, &crashReporter.threadId);
        if (crashReporter.thread) crashReporter.previousFilter = SetUnhandledExceptionFilter(ReportUnhandledCrash);
    }

    void StopCrashReporter()
    {
        if (crashReporter.thread)
        {
            SetUnhandledExceptionFilter(crashReporter.previousFilter);
            if (InterlockedCompareExchange(&crashReporter.state, ReporterStopping, ReporterIdle) != ReporterIdle)
                return;
            SetEvent(crashReporter.request);
            WaitForSingleObject(crashReporter.thread, INFINITE);
            CloseHandle(crashReporter.thread);
        }
        if (crashReporter.dialogReady) CloseHandle(crashReporter.dialogReady);
        if (crashReporter.request) CloseHandle(crashReporter.request);
        if (crashReporter.imageView) UnmapViewOfFile(crashReporter.imageView);
    }

}
#endif

#define DLL_EXPORT __declspec(dllexport)
//#define COMPILE_AS_DLL
#define SAMPLE_SIZE 2304
//#define DEFAULT_WIDTH 720;
//#define DEFAULT_HEIGHT 720;

namespace
{
    // SetProcessDpiAwareness is available only on Windows 8.1 and later.
    // Resolve it dynamically so the executable still starts on Vista, 7, and
    // 8, where the older system-DPI-aware API is the best available fallback.
    void EnableBestAvailableDpiAwareness()
    {
        HMODULE shcore = LoadLibraryW(L"shcore.dll");
        if (shcore)
        {
            typedef HRESULT(WINAPI* SetProcessDpiAwarenessFn)(int);
            SetProcessDpiAwarenessFn setProcessDpiAwareness =
                reinterpret_cast<SetProcessDpiAwarenessFn>(GetProcAddress(shcore, "SetProcessDpiAwareness"));
            if (setProcessDpiAwareness)
            {
                // PROCESS_PER_MONITOR_DPI_AWARE is 2.  Avoid including or
                // linking ShellScalingApi.h/shcore.lib, which creates an
                // unsupported loader dependency on older Windows versions.
                setProcessDpiAwareness(2);
                FreeLibrary(shcore);
                return;
            }
            FreeLibrary(shcore);
        }

        // SetProcessDPIAware is available from Windows Vista onward.
        SetProcessDPIAware();
    }
}

CPlugin g_plugin;
HINSTANCE api_orig_hinstance = nullptr;
_locale_t g_use_C_locale;
char keyMappings[8];

bool fullscreen = false;
bool stretch = false;
bool borderless = false;
static bool suppressRightClickMenu = false;
static bool twoFingerTouchDown = false;
static bool twoFingerTapPending = false;
static DWORD twoFingerTouchDownTick = 0;
static int activeTouchCount = 0;

struct TouchInputApis {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    decltype(&RegisterTouchWindow) registerTouch = Load<decltype(registerTouch)>("RegisterTouchWindow");
    decltype(&GetTouchInputInfo) getTouch = Load<decltype(getTouch)>("GetTouchInputInfo");
    decltype(&CloseTouchInputHandle) closeTouch = Load<decltype(closeTouch)>("CloseTouchInputHandle");
    decltype(&GetGestureInfo) getGesture = Load<decltype(getGesture)>("GetGestureInfo");
    decltype(&CloseGestureInfoHandle) closeGesture = Load<decltype(closeGesture)>("CloseGestureInfoHandle");

    void Register(HWND hwnd) const {
        if (registerTouch && getTouch && closeTouch)
            registerTouch(hwnd, 0);
    }

private:
    template<class Function>
    Function Load(const char* name) const {
        return user32 ? reinterpret_cast<Function>(GetProcAddress(user32, name)) : nullptr;
    }
};

static const TouchInputApis& GetTouchInputApis()
{
    static const TouchInputApis apis;
    return apis;
}

static void HandleTwoFingerTap(HWND hwnd)
{
    if (twoFingerTapPending)
    {
        KillTimer(hwnd, BEATDROP_TIMER_TOUCH_MENU);
        twoFingerTapPending = false;
        ToggleStretch(hwnd);
    }
    else
    {
        twoFingerTapPending = true;
        SetTimer(hwnd, BEATDROP_TIMER_TOUCH_MENU, GetDoubleClickTime(), NULL);
    }
}

static bool IsPromotedTouchInput()
{
    // Mouse messages promoted from touch carry this signature. They must stay
    // in the client area so two-finger gestures are not turned into a drag.
    return (GetMessageExtraInfo() & 0xFFFFFF00) == 0xFF515700;
}

namespace
{
    const DWORD kCursorHideDelayMs = 3000;
    bool g_cursorHiddenByAutoHide = false;
    bool g_cursorHaveLastPosition = false;
    POINT g_cursorLastPosition = { 0, 0 };
    DWORD g_cursorLastActivityTick = 0;

    void SetProcessCursorVisible(bool visible)
    {
        // ShowCursor uses a process-wide display counter. Drive it to a
        // known state so fullscreen/stretch transitions cannot inherit a
        // hidden cursor from an earlier unmatched call.
        if (visible)
        {
            while (ShowCursor(TRUE) < 0)
                ;
        }
        else
        {
            while (ShowCursor(FALSE) >= 0)
                ;
        }
    }

    void ResetCursorAutoHide(bool forceVisible)
    {
        POINT cursorPosition;
        if (GetCursorPos(&cursorPosition))
        {
            g_cursorLastPosition = cursorPosition;
            g_cursorHaveLastPosition = true;
        }

        g_cursorLastActivityTick = GetTickCount();
        if (forceVisible || g_cursorHiddenByAutoHide)
            SetProcessCursorVisible(true);
        g_cursorHiddenByAutoHide = false;
    }

    void UpdateCursorAutoHide()
    {
        if ((!fullscreen && !stretch) || g_plugin.m_bShowCursorOnFullscreenOrStretch)
        {
            if (g_cursorHiddenByAutoHide)
                SetProcessCursorVisible(true);
            g_cursorHiddenByAutoHide = false;
            return;
        }

        POINT cursorPosition;
        if (GetCursorPos(&cursorPosition))
        {
            if (!g_cursorHaveLastPosition ||
                cursorPosition.x != g_cursorLastPosition.x ||
                cursorPosition.y != g_cursorLastPosition.y)
            {
                g_cursorLastPosition = cursorPosition;
                g_cursorHaveLastPosition = true;
                g_cursorLastActivityTick = GetTickCount();
                if (g_cursorHiddenByAutoHide)
                {
                    SetProcessCursorVisible(true);
                    g_cursorHiddenByAutoHide = false;
                }
            }
        }

        if (!g_cursorHiddenByAutoHide &&
            (DWORD)(GetTickCount() - g_cursorLastActivityTick) >= kCursorHideDelayMs)
        {
            SetProcessCursorVisible(false);
            g_cursorHiddenByAutoHide = true;
        }
    }

    void UpdateDisplayExecutionState()
    {
        DWORD executionState = ES_CONTINUOUS;
        if (fullscreen || stretch)
            executionState |= ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED;

        if (!SetThreadExecutionState(executionState))
            OutputDebugStringW(L"BeatDrop: SetThreadExecutionState failed.\n");
    }
}

// SPOUT
// ===============================================
static int nBeatDrops = 0; // Number of beatdrop instances already running
BOOL CALLBACK GetWindowNames(HWND h, LPARAM l); // Window enumerator callback
// ===============================================

// SPOUT - DX9EX
static DX11Device* pD3DDevice = nullptr;

static D3DPRESENT_PARAMETERS d3dPp;

static LONG lastWindowStyle = 0;
static LONG lastWindowStyleEx = 0;

// Full-screen, stretch and borderless variables are moved to Milkdrop2PcmVisualizer.h.
static RECT lastRect = { 0 };

static HMODULE module = nullptr;
static std::atomic<HANDLE> thread = nullptr;
static std::atomic<HANDLE> threadPrecache = nullptr;
static unsigned threadId = 0;
static unsigned threadPrecacheId = 0;
static std::atomic<bool> shaderPrecacheCancel = false;
static bool desktopWindowDestroyed = false;
static bool intentionalWindowClose = false;

namespace
{
constexpr wchar_t presetReceiverClass[] = L"BeatDrop.PresetOpen.1";
constexpr ULONG_PTR openPresetMessage = 0x42444D4B; // BDMK
constexpr size_t maxPresetPath = 32767;
std::deque<std::wstring> pendingPresetFiles; // Render thread only.

bool IsMilkFile(std::wstring_view path)
{
    return path.size() > 5 && CompareStringOrdinal(path.data() + path.size() - 5, 5, L".milk", 5, TRUE) == CSTR_EQUAL;
}

bool IsAbsolutePresetPath(std::wstring_view path)
{
    if (path.compare(0, 4, L"\\\\.\\") == 0)
        return false;
    if (path.compare(0, 4, L"\\\\?\\") == 0) {
        path.remove_prefix(4);
        if (path.size() > 4 && _wcsnicmp(path.data(), L"UNC\\", 4) == 0)
            return path.find(L':') == std::wstring_view::npos;
    } else if (path.compare(0, 2, L"\\\\") == 0) {
        return path.find(L':') == std::wstring_view::npos;
    }
    return path.size() > 3 &&
        ((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) &&
        path[1] == L':' && path[2] == L'\\' && path.find(L':', 2) == std::wstring_view::npos;
}

std::wstring PresetArgumentPath(const wchar_t* argument)
{
    if (!IsMilkFile(argument))
        return {};
    if (wcsncmp(argument, L"\\\\?\\", 4) == 0)
        return IsAbsolutePresetPath(argument) && wcslen(argument) < maxPresetPath ? argument : L"";

    std::wstring path(maxPresetPath, L'\0');
    const DWORD length = GetFullPathNameW(argument, static_cast<DWORD>(path.size()), path.data(), nullptr);
    if (!length || length >= path.size())
        return {};
    path.resize(length);
    return IsAbsolutePresetPath(path) ? path : std::wstring{};
}

// The renderer menu: BeatDrop closes and starts again, so that the Direct3D device
// is made anew on the renderer chosen. The preset on screen is opened again.
std::wstring BeatDropExecutablePath();
bool g_restartAfterExit = false;
std::wstring g_restartPreset;
void RequestRestartAfterExit()
{
    g_restartPreset = g_plugin.m_szCurrentPresetFile;
    g_restartAfterExit = true;
}
void RestartBeatDropNow()
{
    const std::wstring executable = BeatDropExecutablePath();
    if (executable.empty())
        return;
    // No -dx9 or -dx11 here: the choice just saved in beatdrop.ini decides.
    std::wstring command = L"\"" + executable + L"\"";
    // A preset argument is handed to a BeatDrop that is already running, so it is
    // only passed when this was the only one.
    if (!g_restartPreset.empty() && g_restartPreset.find(L'"') == std::wstring::npos &&
        GetFileAttributesW(g_restartPreset.c_str()) != INVALID_FILE_ATTRIBUTES &&
        !FindWindowExW(nullptr, nullptr, L"Direct3DWindowClass", nullptr))
        command += L" \"" + g_restartPreset + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (CreateProcessW(executable.c_str(), &command[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
    {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
}

std::wstring BeatDropExecutablePath()
{
    std::wstring path(maxPresetPath, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size())
        return {};
    path.resize(length);
    return path;
}

LRESULT CALLBACK ReceivePresetFile(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message != WM_COPYDATA)
        return DefWindowProcW(window, message, wParam, lParam);
    const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
    if (!data || data->dwData != openPresetMessage || !data->lpData ||
        data->cbData % sizeof(wchar_t) != 0 || data->cbData > maxPresetPath * sizeof(wchar_t))
        return FALSE;
    const auto* text = static_cast<const wchar_t*>(data->lpData);
    const size_t count = data->cbData / sizeof(wchar_t);
    if (count < 2 || text[count - 1] != L'\0' || wmemchr(text, L'\0', count - 1))
        return FALSE;
    const std::wstring_view path(text, count - 1);
    if (!IsAbsolutePresetPath(path) || !IsMilkFile(path) || pendingPresetFiles.size() >= 32)
        return FALSE;
    pendingPresetFiles.emplace_back(path);
    return TRUE;
}

class PresetFileReceiver
{
public:
    explicit PresetFileReceiver(HINSTANCE instance) {
        WNDCLASSW type{};
        type.hInstance = instance;
        type.lpszClassName = presetReceiverClass;
        type.lpfnWndProc = ReceivePresetFile;
        if (RegisterClassW(&type) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS)
            window = CreateWindowExW(0, presetReceiverClass, nullptr, 0,
                                    0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, nullptr);
    }
    ~PresetFileReceiver() {
        if (window) DestroyWindow(window);
        pendingPresetFiles.clear();
    }
    PresetFileReceiver(const PresetFileReceiver&) = delete;
    PresetFileReceiver& operator=(const PresetFileReceiver&) = delete;
private:
    HWND window = nullptr;
};

enum class PresetForwarding { NoMatchingWindow, Accepted, Unavailable };

PresetForwarding ForwardPresetFile(std::wstring& path)
{
    const auto executable = BeatDropExecutablePath();
    if (executable.empty())
        return PresetForwarding::NoMatchingWindow;

    std::wstring candidate(maxPresetPath, L'\0');
    auto result = PresetForwarding::NoMatchingWindow;
    HWND receiver = nullptr;
    while ((receiver = FindWindowExW(HWND_MESSAGE, receiver, presetReceiverClass, nullptr)) != nullptr) {
        DWORD pid = 0;
        GetWindowThreadProcessId(receiver, &pid);
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process)
            continue;
        DWORD length = static_cast<DWORD>(candidate.size());
        const BOOL found = QueryFullProcessImageNameW(process, 0, candidate.data(), &length);
        CloseHandle(process);
        if (!found || CompareStringOrdinal(executable.c_str(), static_cast<int>(executable.size()),
                                           candidate.data(), length, TRUE) != CSTR_EQUAL)
            continue;

        result = PresetForwarding::Unavailable;
        COPYDATASTRUCT data{openPresetMessage, static_cast<DWORD>((path.size() + 1) * sizeof(wchar_t)), path.data()};
        DWORD_PTR accepted = 0;
        if (SendMessageTimeoutW(receiver, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data),
                                SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT, 2000, &accepted) && accepted)
            return PresetForwarding::Accepted;
    }
    return result;
}

constexpr wchar_t milkProgId[] = L"BeatDrop.MilkPreset";
constexpr wchar_t milkClassKey[] = L"Software\\Classes\\BeatDrop.MilkPreset";
constexpr wchar_t milkOpenWithKey[] = L"Software\\Classes\\.milk\\OpenWithProgids";
constexpr wchar_t milkMenuKey[] = L"Software\\Classes\\SystemFileAssociations\\.milk\\shell\\BeatDrop.Open";

LSTATUS WriteAssociationValue(const wchar_t* subkey, const wchar_t* name, const wchar_t* value)
{
    HKEY key = nullptr;
    const LSTATUS opened = RegCreateKeyExW(HKEY_CURRENT_USER, subkey, 0, nullptr, 0,
                                         KEY_SET_VALUE, nullptr, &key, nullptr);
    if (opened != ERROR_SUCCESS)
        return opened;
    const LSTATUS written = RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value),
                                          static_cast<DWORD>((wcslen(value) + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return written;
}
}

// Called from the renderer menu (pluginshell.cpp).
void BeatDropRestartAfterExit() { RequestRestartAfterExit(); }

LSTATUS SetMilkFileRegistration(bool enable, MilkRegistrationChange& change)
{
    change = MilkRegistrationChange::Unchanged;
    bool changed = false;
    LSTATUS result = ERROR_SUCCESS;
    if (enable) {
        const auto executable = BeatDropExecutablePath();
        if (executable.empty())
            return ERROR_BAD_PATHNAME;

        const auto classKey = std::wstring(milkClassKey);
        const auto command = L"\"" + executable + L"\" \"%1\"";
        // Compare each value so an older or partial registration gets repaired.
        bool alreadyRegistered = false;
        const auto ensureValue = [&](const wchar_t* subkey, const wchar_t* name, const wchar_t* expected) {
            if (result != ERROR_SUCCESS)
                return;
            std::wstring current(wcslen(expected) + 1, L'\0');
            const DWORD expectedBytes = static_cast<DWORD>(current.size() * sizeof(wchar_t));
            DWORD bytes = expectedBytes;
            DWORD type = REG_NONE;
            const LSTATUS read = RegGetValueW(HKEY_CURRENT_USER, subkey, name,
                RRF_RT_ANY | RRF_NOEXPAND, &type, current.data(), &bytes);
            alreadyRegistered |= read == ERROR_SUCCESS || read == ERROR_MORE_DATA;
            if (read == ERROR_SUCCESS && type == REG_SZ && bytes == expectedBytes &&
                current.compare(0, current.size() - 1, expected) == 0)
                return;

            result = WriteAssociationValue(subkey, name, expected);
            changed |= result == ERROR_SUCCESS;
        };

        ensureValue(milkClassKey, nullptr, L"MilkDrop Preset");
        ensureValue((classKey + L"\\shell\\open\\command").c_str(), nullptr, command.c_str());
        ensureValue(milkOpenWithKey, milkProgId, L"");
        ensureValue((std::wstring(milkMenuKey) + L"\\command").c_str(),
                    nullptr, command.c_str());
        ensureValue(milkMenuKey, L"Icon", (L"\"" + executable + L"\",0").c_str());
        ensureValue(milkMenuKey, L"MultiSelectModel", L"Single");
        ensureValue(milkMenuKey, nullptr, L"Open with BeatDrop");
        if (changed)
            change = alreadyRegistered ? MilkRegistrationChange::Updated : MilkRegistrationChange::Added;
    } else {
        const auto recordRemoval = [&](LSTATUS status) {
            if (status == ERROR_SUCCESS)
                changed = true;
            else if (status != ERROR_FILE_NOT_FOUND && status != ERROR_PATH_NOT_FOUND &&
                     result == ERROR_SUCCESS)
                result = status;
        };

        HKEY key = nullptr;
        LSTATUS openWithResult = RegOpenKeyExW(HKEY_CURRENT_USER, milkOpenWithKey, 0, KEY_SET_VALUE, &key);
        if (openWithResult == ERROR_SUCCESS) {
            openWithResult = RegDeleteValueW(key, milkProgId);
            RegCloseKey(key);
        }
        recordRemoval(openWithResult);
        recordRemoval(RegDeleteTreeW(HKEY_CURRENT_USER, milkClassKey));
        recordRemoval(RegDeleteTreeW(HKEY_CURRENT_USER, milkMenuKey));
        if (changed)
            change = MilkRegistrationChange::Removed;
    }
    if (changed)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return result;
}

static std::mutex pcmMutex;
static unsigned char pcmLeftIn[SAMPLE_SIZE];
static unsigned char pcmRightIn[SAMPLE_SIZE];
static unsigned char pcmLeftOut[SAMPLE_SIZE];
static unsigned char pcmRightOut[SAMPLE_SIZE];

//static musik::core::sdk::IPlaybackService* playback = nullptr;

void StopShaderPrecacheThread();

static HICON icon = nullptr;

void RestoreRenderWindowIcon(HWND hwnd)
{
    if (!hwnd)
        return;

    // Recreate the normal top-level taskbar entry after fullscreen, borderless,
    // or Desktop Mode changed the window's parent/style.
    LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    exStyle &= ~static_cast<LONG_PTR>(WS_EX_TOOLWINDOW);
    exStyle |= WS_EX_APPWINDOW;
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle);
    SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
        SWP_FRAMECHANGED);

    if (!icon && module)
        icon = LoadIconW(module, MAKEINTRESOURCEW(IDI_PLUGIN_ICON));

    if (icon)
    {
        SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
        SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
    }

    // Explorer only adds the taskbar button after a top-level app window is
    // shown. This also refreshes the entry after an Explorer/display refresh.
    ShowWindow(hwnd, SW_HIDE);
    ShowWindow(hwnd, SW_SHOW);
}


// SPOUT
// ===============================================
BOOL CALLBACK GetWindowNames(HWND h, LPARAM l)
{
	if (h == NULL)
		return FALSE;

	char search_window_name[MAX_PATH];

	if (IsWindow(h) && IsWindowVisible(h)) {
		GetWindowTextA(h, search_window_name, MAX_PATH);
		if(search_window_name[0]) {
			// Does the search window name contain "BeatDrop Music Visualizer" ?
			if (strstr(search_window_name, "BeatDrop Music Visualizer") != NULL) {
				nBeatDrops++;
			}
		}
	}
	return TRUE;
}
// ===============================================

// SPOUT - DX9EX
static HRESULT InitD3d(HWND hwnd, UINT width, UINT height) {

	UINT adapterId = g_plugin.m_adapterId;
	if (adapterId >= DX11GetAdapterCount()) {
		adapterId = D3DADAPTER_DEFAULT;
	}

	// The renderer comes from beatdrop.ini (nRenderer=11 or 9); -dx9 or -dx11
	// on the command line overrides it for this run.
	int renderer = g_plugin.m_nRenderer == 9 ? DX11_RENDERER_D3D9 : DX11_RENDERER_D3D11;
	// Whole arguments only: a folder or program name that happens to contain
	// "-dx9" must not choose the renderer.
	int argumentCount = 0;
	if (LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount)) {
		for (int i = 1; i < argumentCount; i++) {
			if (!_wcsicmp(arguments[i], L"-dx9")) { renderer = DX11_RENDERER_D3D9; break; }
			if (!_wcsicmp(arguments[i], L"-dx11")) { renderer = DX11_RENDERER_D3D11; break; }
		}
		LocalFree(arguments);
	}
	DX11SetRenderer(renderer);

	const int other = renderer == DX11_RENDERER_D3D9 ? DX11_RENDERER_D3D11 : DX11_RENDERER_D3D9;
	HRESULT Hr = DX11Device::Create(hwnd, width, height, adapterId, &pD3DDevice);
	if (FAILED(Hr) || !pD3DDevice) {
		// Fall back to the other renderer rather than not starting at all.
		printf("Milkdrop2PcmVisualizer::InitD3d - Direct3D %d device creation failed (0x%08X), trying Direct3D %d\n", renderer, (unsigned)Hr, other);
		DX11SetRenderer(other);
		pD3DDevice = nullptr;
		Hr = DX11Device::Create(hwnd, width, height, adapterId, &pD3DDevice);
	}
	if ((FAILED(Hr) || !pD3DDevice) && adapterId != D3DADAPTER_DEFAULT) {
		// The chosen monitor's adapter did not work: try the default one, on the renderer asked for first.
		adapterId = D3DADAPTER_DEFAULT;
		DX11SetRenderer(renderer);
		pD3DDevice = nullptr;
		Hr = DX11Device::Create(hwnd, width, height, adapterId, &pD3DDevice);
		if (FAILED(Hr) || !pD3DDevice) {
			DX11SetRenderer(other);
			pD3DDevice = nullptr;
			Hr = DX11Device::Create(hwnd, width, height, adapterId, &pD3DDevice);
		}
	}
	if (FAILED(Hr) || !pD3DDevice) {
		printf("Milkdrop2PcmVisualizer::InitD3d - Direct3D device creation failed (0x%08X)\n", (unsigned)Hr);
		pD3DDevice = nullptr;
		return FAILED(Hr) ? Hr : E_FAIL;
	}
	if (renderer == DX11_RENDERER_D3D9 && DX11UsingDirect3D9() && !DX9LegacyActive()) {
		// Direct3D 9 was asked for, which means the legacy path; say so when it is not what runs.
		static bool told = false;
		if (!told) {
			told = true;
			MessageBoxW(hwnd,
				L"The legacy Direct3D 9 path needs d3dx9_43.dll and d3dx9_31.dll, and they could not be loaded.\n\n"
				L"Restore them in BeatDrop Resources\\dlls, or install the DirectX End-User Runtime.\n\n"
				L"BeatDrop continues on Direct3D 9 with the newer shader compiler, so some presets may look different.",
				L"BeatDrop Music Visualizer", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
		}
	}

	// The render target is as large as the window's client area; the device
	// copies it to the window on Present.
	memset(&d3dPp, 0, sizeof(d3dPp));
	pD3DDevice->GetPresentParameters(&d3dPp);
	return S_OK;
}

void DeinitD3d() {
    if (pD3DDevice) {
        pD3DDevice->Release();
        pD3DDevice = nullptr;
    }
}

//Multiple monitor stretch - Credit to @milkdropper for the code!
void ToggleStretch(HWND hwnd) {
    if (g_plugin.m_bDesktopMode)
        g_plugin.ToggleDesktopMode(hwnd);

    if (!stretch) {
        ResetCursorAutoHide(true);

        int width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        int height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        int left = GetSystemMetrics(SM_XVIRTUALSCREEN);
        int top = GetSystemMetrics(SM_YVIRTUALSCREEN);

        if (!fullscreen) {
            lastWindowStyle = GetWindowLong(hwnd, GWL_STYLE);
            lastWindowStyleEx = GetWindowLongW(hwnd, GWL_EXSTYLE);
            lastWindowStyleEx &= ~WS_EX_TOPMOST;
            GetWindowRect(hwnd, &lastRect);
        }

        d3dPp.BackBufferWidth = width;
        d3dPp.BackBufferHeight = height;

        g_plugin.PrepareForExternalDeviceReset();
        pD3DDevice->Reset(&d3dPp);
        g_plugin.RestoreAfterExternalDeviceReset();

        SetWindowLongW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowLongW(hwnd, GWL_EXSTYLE, WS_EX_APPWINDOW);
        SetWindowPos(hwnd, HWND_NOTOPMOST, left, top, width, height, SWP_DRAWFRAME | SWP_FRAMECHANGED);
		DragAcceptFiles(hwnd, TRUE);

        stretch = true;
    }
    else {
        ResetCursorAutoHide(true);

        int x = lastRect.left;
        int y = lastRect.top;
        int width = lastRect.right - lastRect.left;
        int height = lastRect.bottom - lastRect.top;

        d3dPp.BackBufferWidth = width;
        d3dPp.BackBufferHeight = height;

        g_plugin.PrepareForExternalDeviceReset();
        pD3DDevice->Reset(&d3dPp);
        g_plugin.RestoreAfterExternalDeviceReset();
        stretch = false;

        SetWindowLongW(hwnd, GWL_STYLE, lastWindowStyle);
        SetWindowLongW(hwnd, GWL_EXSTYLE, lastWindowStyleEx);
        if (g_plugin.m_bAlwaysOnTop)
            SetWindowPos(hwnd, HWND_TOPMOST, lastRect.left, lastRect.top, width, height, SWP_DRAWFRAME | SWP_FRAMECHANGED);
        else
            SetWindowPos(hwnd, HWND_NOTOPMOST, lastRect.left, lastRect.top, width, height, SWP_DRAWFRAME | SWP_FRAMECHANGED);
        SetWindowPos(hwnd, 0, 0, 0, 0, 0, SWP_DRAWFRAME | SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
        if (borderless)
        {
            SetWindowLongW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
            SetWindowPos(hwnd, HWND_TOPMOST, x, y, width, height, SWP_DRAWFRAME | SWP_FRAMECHANGED);
        }
    }
    fullscreen = false;
    UpdateDisplayExecutionState();
    RestoreRenderWindowIcon(hwnd);
}

void ToggleFullScreen(HWND hwnd) {
    if (g_plugin.m_bDesktopMode)
        g_plugin.ToggleDesktopMode(hwnd);

    if (!fullscreen) {
        ResetCursorAutoHide(true);

        if (!stretch) {
            lastWindowStyle = GetWindowLong(hwnd, GWL_STYLE);
            lastWindowStyleEx = GetWindowLongW(hwnd, GWL_EXSTYLE);
            lastWindowStyleEx &= ~WS_EX_TOPMOST;
            GetWindowRect(hwnd, &lastRect);
        }

        HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);

        MONITORINFO info;
        info.cbSize = sizeof(MONITORINFO);

        GetMonitorInfoW(monitor, &info);

        int width = info.rcMonitor.right - info.rcMonitor.left;
        int height = info.rcMonitor.bottom - info.rcMonitor.top;

        SetWindowLongW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowLongW(hwnd, GWL_EXSTYLE, WS_EX_APPWINDOW);
        SetWindowPos(hwnd, HWND_TOPMOST, info.rcMonitor.left, info.rcMonitor.top, width, height, SWP_DRAWFRAME | SWP_FRAMECHANGED);

        d3dPp.BackBufferWidth = width;
        d3dPp.BackBufferHeight = height;

        g_plugin.PrepareForExternalDeviceReset();
        pD3DDevice->Reset(&d3dPp);
        g_plugin.RestoreAfterExternalDeviceReset();
		DragAcceptFiles(hwnd, TRUE);
        fullscreen = true;
    }
    else {
        ResetCursorAutoHide(true);

        int x = lastRect.left;
        int y = lastRect.top;
        int width = lastRect.right - lastRect.left;
        int height = lastRect.bottom - lastRect.top;

        d3dPp.BackBufferWidth = width;
        d3dPp.BackBufferHeight = height;

        g_plugin.PrepareForExternalDeviceReset();
        pD3DDevice->Reset(&d3dPp);
        g_plugin.RestoreAfterExternalDeviceReset();
        fullscreen = false;

        SetWindowLongW(hwnd, GWL_STYLE, lastWindowStyle);
        SetWindowLongW(hwnd, GWL_EXSTYLE, lastWindowStyleEx);
        if (g_plugin.m_bAlwaysOnTop)
            SetWindowPos(hwnd, HWND_TOPMOST, lastRect.left, lastRect.top, width, height, SWP_DRAWFRAME | SWP_FRAMECHANGED);
        else
            SetWindowPos(hwnd, HWND_NOTOPMOST, lastRect.left, lastRect.top, width, height, SWP_DRAWFRAME | SWP_FRAMECHANGED);
        SetWindowPos(hwnd, 0, 0, 0, 0, 0, SWP_DRAWFRAME | SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
        if (borderless)
        {
            SetWindowLongW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
            SetWindowPos(hwnd, HWND_TOPMOST, x, y, width, height, SWP_DRAWFRAME | SWP_FRAMECHANGED);
        }
    }
    stretch = false;
    UpdateDisplayExecutionState();
    RestoreRenderWindowIcon(hwnd);
}

void ToggleBorderlessWindow(HWND hwnd)
{
    // Desktop Mode reparents the renderer into Explorer's WorkerW and owns
    // its child-window style.  Do not let borderless toggles overwrite that
    // state while the renderer is attached to the desktop.
    if (!hwnd || g_plugin.m_bDesktopMode)
        return;

    if (!borderless)
    {
        RECT rect;
        GetWindowRect(hwnd, &rect);
        int x = rect.left;
        int y = rect.top;
        int width = rect.right - rect.left;
        int height = rect.bottom - rect.top;

        SetWindowLongW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(hwnd, HWND_TOPMOST, x, y, width, height, SWP_DRAWFRAME | SWP_FRAMECHANGED);
        GetTouchInputApis().Register(hwnd);
        borderless = true;
    }
    else {
        RECT rect;
        GetWindowRect(hwnd, &rect);
        int x = rect.left;
        int y = rect.top;
        int width = rect.right - rect.left;
        int height = rect.bottom - rect.top;

        SetWindowLongW(hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        if (g_plugin.m_bAlwaysOnTop)
            SetWindowPos(hwnd, HWND_TOPMOST, x, y, width, height, SWP_DRAWFRAME | SWP_FRAMECHANGED);
        else
            SetWindowPos(hwnd, HWND_NOTOPMOST, x, y, width, height, SWP_DRAWFRAME | SWP_FRAMECHANGED);
        borderless = false;
        RestoreRenderWindowIcon(hwnd);
    }
}

void RenderFrame();

static thread_local PresetTaskbar presetTaskbar;

LRESULT CALLBACK StaticWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    static const UINT buttonCreated = RegisterWindowMessageW(L"TaskbarButtonCreated");
    if (buttonCreated && uMsg == buttonCreated)
    {
        presetTaskbar.Attach(hWnd, g_plugin.m_bPresetLockedByUser);
        return 0;
    }
    if (uMsg == WM_COMMAND && HIWORD(wParam) == THBN_CLICKED &&
        presetTaskbar.Attached(hWnd))
    {
        switch (LOWORD(wParam))
        {
        case PresetTaskbar::Previous: g_plugin.PrevPreset(0.0f); return 0;
        case PresetTaskbar::ToggleLock:
            g_plugin.m_bPresetLockedByUser = !g_plugin.m_bPresetLockedByUser;
            presetTaskbar.SyncLock(g_plugin.m_bPresetLockedByUser);
            return 0;
        case PresetTaskbar::Reload:
            if (g_plugin.m_szCurrentPresetFile[0])
                g_plugin.LoadPreset(g_plugin.m_szCurrentPresetFile, 0.0f);
            return 0;
        case PresetTaskbar::Next: g_plugin.NextPreset(0.0f); return 0;
        }
    }


	 switch(uMsg) {

        case WM_CREATE:
            // Borderless windows do not consistently receive synthesized
            // gestures, so request raw touch input as a fallback.
            GetTouchInputApis().Register(hWnd);
            // Register Ctrl+Shift+W system-wide so Desktop Mode can be toggled
            // while another application has focus.
            desktopModeHotkeyRegistered = RegisterHotKey(
                hWnd, BEATDROP_HOTKEY_DESKTOP_MODE, MOD_CONTROL | MOD_SHIFT, 'W') != FALSE;
            // WM_CREATE also initializes the notification-area icon in the
            // plugin shell. Preserve that initialization path.
            g_plugin.PluginShellWindowProc(hWnd, uMsg, wParam, lParam);
            return 0;

        case WM_CLOSE: {
            if (!fullscreen && !stretch && !g_plugin.m_bDesktopMode)
                g_plugin.SaveWindowSizeAndPosition(hWnd);
            if (g_plugin.m_bClearShaderCacheAtExit)
            {
                DeleteShaderCacheDirectory();
                if (g_plugin.m_bOneTimeClearShaderCache)
                    g_plugin.m_bClearShaderCacheAtExit = false;
            }
            intentionalWindowClose = true;
            DestroyWindow( hWnd );
            UnregisterClassW(L"Direct3DWindowClass", NULL);
            return 0;
        }

        case WM_DESTROY: {
            if (presetTaskbar.Attached(hWnd))
                presetTaskbar.Reset();
            if (desktopModeHotkeyRegistered)
                UnregisterHotKey(hWnd, BEATDROP_HOTKEY_DESKTOP_MODE);
            desktopModeHotkeyRegistered = false;
            if (g_plugin.m_bDesktopMode && !intentionalWindowClose) {
                desktopWindowDestroyed = true;
                return 0;
            }
            PostQuitMessage(0);
            break;
        }

        case WM_KEYDOWN: {
			/*
			if (wParam == VK_RETURN) {
				printf("Return\n");
				ToggleFullScreen(hWnd);
			}
			*/

			// SPOUT - there is no playback for BeatDrop
            /*if (playback && wParam >= VK_F1 && wParam <= VK_F8) {
                switch (wParam) {
                case VK_F1:
                    playback->PauseOrResume();
                    break;
                case VK_F2:
                    playback->Stop();
                    break;
                case VK_F3:
                    playback->Previous();
                    break;
                case VK_F4:
                    playback->Next();
                    break;
                case VK_F5:
                    playback->SetVolume(playback->GetVolume() - 0.05);
                    break;
                case VK_F6:
                    playback->SetVolume(playback->GetVolume() + 0.05);
                    break;
                case VK_F7:
                    playback->ToggleShuffle();
                    break;
                case VK_F8:
                    playback->ToggleMute();
                    break;
                }
            }*/
            g_plugin.PluginShellWindowProc(hWnd, uMsg, wParam, lParam);
        }
        if (wParam == VK_F2)
        {
            if (!fullscreen && !stretch)
            ToggleBorderlessWindow(hWnd);
        }
        break;

        case WM_NCHITTEST: //used for borderless window
        {
            if (borderless)
                if (!fullscreen && !stretch)
            {
                //resizable borderless
                //from https://stackoverflow.com/questions/19106047/winapi-c-reprogramming-window-resize
                    #define BORDERWIDTH  10
                    #define TITLEBARWIDTH  30
                    RECT rect;
                    int x, y;
                    GetWindowRect(hWnd, &rect);

                    x = GET_X_LPARAM(lParam) - rect.left;
                    y = GET_Y_LPARAM(lParam) - rect.top;

                    if (x >= BORDERWIDTH && x <= rect.right - rect.left - BORDERWIDTH && y >= BORDERWIDTH && y <= TITLEBARWIDTH)
                        return HTCAPTION;

                    else if (x < BORDERWIDTH && y < BORDERWIDTH)
                        return HTTOPLEFT;
                    else if (x > rect.right - rect.left - BORDERWIDTH && y < BORDERWIDTH)
                        return HTTOPRIGHT;
                    else if (x > rect.right - rect.left - BORDERWIDTH && y > rect.bottom - rect.top - BORDERWIDTH)
                        return HTBOTTOMRIGHT;
                    else if (x < BORDERWIDTH && y > rect.bottom - rect.top - BORDERWIDTH)
                        return HTBOTTOMLEFT;

                    else if (x < BORDERWIDTH)
                        return HTLEFT;
                    else if (y < BORDERWIDTH)
                        return HTTOP;
                    else if (x > rect.right - rect.left - BORDERWIDTH)
                        return HTRIGHT;
                    else if (y > rect.bottom - rect.top - BORDERWIDTH)
                        return HTBOTTOM;
                // Only the top strip is a drag area. Reporting the visual
                // interior as a caption prevents client touch delivery.
                return HTCLIENT;
            }
            break;
        }

        case WM_SYSKEYDOWN: {

            if (wParam == VK_F4) { // SPOUT ??
                PostQuitMessage(0);
                return 0;
            }
            else if (wParam == 'S' || wParam == 's')
        	{
            	ToggleStretch(hWnd);
                return 0;
        	}
             else if (wParam == VK_RETURN) {
                 ToggleFullScreen(hWnd);
                 return 0;
             }
            else {
                return g_plugin.PluginShellWindowProc(hWnd, uMsg, wParam, lParam);
            }
        }

        // The keydown handler above owns these Alt shortcuts. Consume the
        // corresponding system key/character messages as well, otherwise
        // DefWindowProc can treat them as unhandled menu commands and play
        // the Windows default notification sound.
        case WM_SYSKEYUP:
        case WM_SYSCHAR:
        {
            if (wParam == VK_RETURN || wParam == 'S' || wParam == 's')
                return 0;
            break;
        }

        case WM_LBUTTONDBLCLK:
        case WM_NCLBUTTONDBLCLK:
        {
            bool ctrlHeld = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (ctrlHeld)
                if (!fullscreen && !stretch)
                {
                    ToggleBorderlessWindow(hWnd);
                    return 0;
                }

            ToggleFullScreen(hWnd);
            return 0;
        }

        case WM_LBUTTONDOWN:
        {
            // Borderless mode uses a client-area hit test for touch support.
            // Recreate the old caption drag for a real mouse without claiming
            // touch input as a drag gesture.
            if (borderless && !fullscreen && !stretch && !IsPromotedTouchInput())
            {
                ReleaseCapture();
                SendMessageW(hWnd, WM_NCLBUTTONDOWN, HTCAPTION, lParam);
                return 0;
            }
            // This window procedure handles the renderer directly instead of
            // going through CPluginShell::WindowProc. Forward client clicks so
            // MilkDrop presets receive mouse/mousedown/mouseclick updates.
            g_plugin.PluginShellWindowProc(hWnd, uMsg, wParam, lParam);
            break;
        }

        case WM_RBUTTONDBLCLK:
        case WM_NCRBUTTONDBLCLK:
        {
            KillTimer(hWnd, BEATDROP_TIMER_RIGHT_CLICK_MENU);
            suppressRightClickMenu = true;
            ToggleStretch(hWnd);
            return 0;
        }

        case WM_GESTURE:
        {
            const auto& apis = GetTouchInputApis();
            if (!apis.getGesture || !apis.closeGesture)
                return DefWindowProcW(hWnd, uMsg, wParam, lParam);
            GESTUREINFO gestureInfo = {};
            gestureInfo.cbSize = sizeof(gestureInfo);
            if (apis.getGesture(reinterpret_cast<HGESTUREINFO>(lParam), &gestureInfo))
            {
                if (gestureInfo.dwID == GID_TWOFINGERTAP)
                    HandleTwoFingerTap(hWnd);
                apis.closeGesture(reinterpret_cast<HGESTUREINFO>(lParam));
            }
            return 0;
        }

        case WM_TOUCH:
        {
            const auto& apis = GetTouchInputApis();
            if (!apis.getTouch || !apis.closeTouch)
                return DefWindowProcW(hWnd, uMsg, wParam, lParam);
            const UINT touchCount = LOWORD(wParam);
            if (touchCount > 0)
            {
                std::vector<TOUCHINPUT> touchInputs(touchCount);
                if (apis.getTouch(reinterpret_cast<HTOUCHINPUT>(lParam), touchCount,
                    touchInputs.data(), sizeof(TOUCHINPUT)))
                {
                    for (const TOUCHINPUT& touchInput : touchInputs)
                    {
                        if (touchInput.dwFlags & TOUCHEVENTF_DOWN)
                            ++activeTouchCount;
                        if (touchInput.dwFlags & TOUCHEVENTF_UP)
                            activeTouchCount = max(0, activeTouchCount - 1);
                    }
                    if (activeTouchCount >= 2 && !twoFingerTouchDown)
                    {
                        twoFingerTouchDown = true;
                        twoFingerTouchDownTick = GetTickCount();
                    }
                    if (activeTouchCount == 0 && twoFingerTouchDown)
                    {
                        twoFingerTouchDown = false;
                        if (GetTickCount() - twoFingerTouchDownTick <= GetDoubleClickTime())
                            HandleTwoFingerTap(hWnd);
                    }
                }
            }
            apis.closeTouch(reinterpret_cast<HTOUCHINPUT>(lParam));
            return 0;
        }

        case WM_RBUTTONUP:
        case WM_NCRBUTTONUP:
        {
            // Keep the preset input state in sync even though this window
            // procedure also uses right-click release to open its context menu.
            g_plugin.PluginShellWindowProc(hWnd, uMsg, wParam, lParam);
            if (suppressRightClickMenu)
            {
                suppressRightClickMenu = false;
                ReleaseCapture();
                return 0;
            }
            // Delay the context menu so the existing double-right-click
            // gesture remains available for Monitor stretch mode.
            SetTimer(hWnd, BEATDROP_TIMER_RIGHT_CLICK_MENU, GetDoubleClickTime(), NULL);
            // Consume WM_RBUTTONUP to avoid DefWindowProc generating a second
            // context menu; release the capture that began on button-down.
            ReleaseCapture();
            return 0;
        }

        // While the user drags or sizes the window, Windows runs its own
        // message loop on this thread and the render loop below does not get
        // a turn. A timer keeps the picture moving until the drag ends.
        case WM_ENTERSIZEMOVE:
            SetTimer(hWnd, BEATDROP_TIMER_MOVE_RENDER, USER_TIMER_MINIMUM, NULL);
            return g_plugin.PluginShellWindowProc(hWnd, uMsg, wParam, lParam);

        case WM_EXITSIZEMOVE:
            KillTimer(hWnd, BEATDROP_TIMER_MOVE_RENDER);
            return g_plugin.PluginShellWindowProc(hWnd, uMsg, wParam, lParam);

        case WM_TIMER:
        {
            if (wParam == BEATDROP_TIMER_MOVE_RENDER)
            {
                // A message box opened inside a frame runs its own message loop,
                // which would bring this timer back in while the frame is still open.
                static bool inMoveRender = false;
                if (pD3DDevice && !inMoveRender)
                {
                    inMoveRender = true;
                    GetAudioBuf(pcmLeftIn, pcmRightIn, SAMPLE_SIZE);
                    RenderFrame();
                    inMoveRender = false;
                }
                return 0;
            }
            if (wParam == BEATDROP_TIMER_RIGHT_CLICK_MENU)
            {
                KillTimer(hWnd, BEATDROP_TIMER_RIGHT_CLICK_MENU);
                BeginVisualContextMenu(hWnd);
                return 0;
            }
            if (wParam == BEATDROP_TIMER_TOUCH_MENU)
            {
                KillTimer(hWnd, BEATDROP_TIMER_TOUCH_MENU);
                if (twoFingerTapPending)
                {
                    twoFingerTapPending = false;
                    BeginVisualContextMenu(hWnd);
                }
                return 0;
            }
            return g_plugin.PluginShellWindowProc(hWnd, uMsg, wParam, lParam);
        }

        case WM_MOUSEMOVE:
        {
            if (fullscreen || stretch)
                ResetCursorAutoHide(false);
            break;
        }

        default:
            return g_plugin.PluginShellWindowProc(hWnd, uMsg, wParam, lParam);
    }

    return DefWindowProc(hWnd, uMsg, wParam, lParam);
}

void RenderFrame() {

    UpdateCursorAutoHide();

    {
        std::unique_lock<std::mutex> lock(pcmMutex);
        memcpy(pcmLeftOut, pcmLeftIn, SAMPLE_SIZE);
        memcpy(pcmRightOut, pcmRightIn, SAMPLE_SIZE);
        memset(pcmLeftIn, 0, SAMPLE_SIZE);
        memset(pcmRightIn, 0, SAMPLE_SIZE);
    }

    g_plugin.PluginRender(
        (unsigned char*) pcmLeftOut,
        (unsigned char*) pcmRightOut);
}

// SPOUT
void ResizeBeatDrop(int newWidth, int newHeight)
{
	// Client window size
	int width  = 640;
	int height = 360;
	// If the window is square - 512x512, otherwise 640x360
	if (newWidth == newHeight) {
		width  = 512;
		height = 512;
	}
	HWND hw = FindWindowA("Direct3DWindowClass", "BeatDrop Music Visualizer");
	// Client to window
	RECT rc;
	SetRect(&rc, 0, 0, width, height);
	AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, false);
	width = rc.right - rc.left;
	height = rc.bottom - rc.top;
	// Resize but do not move
	SetWindowPos(hw, NULL, 0, 0, width, height, SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER);
}

unsigned __stdcall CreateWindowAndRun(void* data) {


	HINSTANCE instance = (HINSTANCE)data;

#ifdef DEBUG
	_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
	_CrtSetBreakAlloc(60);
#endif

	// Use per-monitor DPI awareness where the OS provides it, while retaining
	// a Vista-compatible fallback without an app-local shcore/API-set DLL.
	EnableBestAvailableDpiAwareness();

	// Register the windows class
	WNDCLASSW wndClass;
	wndClass.style = CS_DBLCLKS;
	wndClass.lpfnWndProc = StaticWndProc;
	wndClass.cbClsExtra = 0;
	wndClass.cbWndExtra = 0;
	wndClass.hInstance = instance;
	wndClass.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_PLUGIN_ICON));
	wndClass.hCursor = LoadCursor(NULL, IDC_ARROW);
	wndClass.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
	wndClass.lpszMenuName = NULL;
	wndClass.lpszClassName = L"Direct3DWindowClass";

	if (!RegisterClassW(&wndClass)) {
		DWORD dwError = GetLastError();
		if (dwError != ERROR_CLASS_ALREADY_EXISTS) {
			return 0;
		}
	}

	// SPOUT
	// Make the window a fixed size
    // The sender resolution is independent - see SpoutWidth/SpoutHeight below
	int windowWidth = g_plugin.m_nWindowWidth; // standalone version 1280x720
	int windowHeight = g_plugin.m_nWindowHeight;

	RECT rc;
	SetRect(&rc, 0, 0, windowWidth, windowHeight);
	AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, false);

	// SPOUT
	// Centre on the desktop work area
	//int WindowPosLeft = 0;
	//int WindowPosTop = 0;
	//RECT WorkArea;
	//SystemParametersInfo(SPI_GETWORKAREA, 0, (LPVOID)&WorkArea, 0);
	//WindowPosLeft += ((WorkArea.right - WorkArea.left) - windowWidth) / 2;
	//WindowPosTop += ((WorkArea.bottom - WorkArea.top) - windowHeight) / 2;

	// SPOUT
	// Remove minimize and maximize
	//DWORD dwStyle = (WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME);

	// ===============================================
	// Enumerate other instances of BeatDrop to increment the title
	WCHAR beatdroptitle[256]; 
	lstrcpyW(beatdroptitle, L"BeatDrop Music Visualizer"); // default render window title
	// printf("Number of existing beatdrops (%d)\n", nBeatDrops);
    bool freeTitleFound = false;
    nBeatDrops = 0;

    while (!freeTitleFound && nBeatDrops < 100) {
        if (nBeatDrops == 0) {
            lstrcpyW(beatdroptitle, L"BeatDrop Music Visualizer");
        }
        else {
            swprintf_s(beatdroptitle, L"BeatDrop Music Visualizer (%d)", nBeatDrops + 1);
        }

        // Check if a window with this title already exists
        HWND existing = FindWindowW(L"Direct3DWindowClass", beatdroptitle);
        if (existing != NULL) {
            nBeatDrops++;
            // Try next title
        }
        else {
            // No window with this title, so we can use it
            printf("New title [%S]\n", beatdroptitle);
            freeTitleFound = true;
        }
	}
	// ===============================================

    auto createRenderWindow = [&]() -> HWND {
        return CreateWindowW(
	        L"Direct3DWindowClass",
			// ===========================
	        // L"BeatDrop Music Visualizer",
			beatdroptitle,
			// ===========================
	        WS_OVERLAPPEDWINDOW, // SPOUT
			//dwStyle,
			//WindowPosLeft, // SPOUT
			//WindowPosTop,
			// CW_USEDEFAULT,
			// CW_USEDEFAULT,
			//(rc.right - rc.left),
	        //(rc.bottom - rc.top),
	        g_plugin.m_nWindowPosX,
	        g_plugin.m_nWindowPosY,
	        g_plugin.m_nWindowWidth,
	        g_plugin.m_nWindowHeight,
	        0,
	        NULL,
	        instance,
	        0);
    };

    PresetFileReceiver presetReceiver(instance);

    // Create the render window
    HWND hwnd = createRenderWindow();
	// ====================================================

    if (!hwnd) {
        DWORD dwError = GetLastError();
        return 0;
    }

    if (!icon) {
        icon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_PLUGIN_ICON));
    }

    SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM) icon);
    SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM) icon);

    // A minimized launch can collapse the client area on the first ShowWindow.
    RECT initialClient{};
    GetClientRect(hwnd, &initialClient);
    ShowWindow(hwnd, SW_SHOW);

    if (g_plugin.m_bAlwaysOnTop)
        g_plugin.ToggleAlwaysOnTop(hwnd);

	unsigned int frame = 0;

	RECT client{};
    if (!GetClientRect(hwnd, &client) || IsRectEmpty(&client) || IsIconic(hwnd))
        client = initialClient;
    const UINT width = client.right > 0 ? client.right : 854;
    const UINT height = client.bottom > 0 ? client.bottom : 480;
    const HRESULT deviceResult = InitD3d(hwnd, width, height);
    if (FAILED(deviceResult))
    {
        wchar_t message[256];
        swprintf_s(message, L"Unable to create the Direct3D device (%u x %u).\nHRESULT 0x%08X",
                   width, height, static_cast<unsigned>(deviceResult));
        MessageBoxW(hwnd, message, L"BeatDrop graphics error", MB_OK | MB_ICONERROR);
    }
    if (FAILED(deviceResult) || !g_plugin.PluginInitialize(pD3DDevice, &d3dPp, hwnd, width, height))
    {
        intentionalWindowClose = true;
        DestroyWindow(hwnd);
        StopShaderPrecacheThread();
        DeinitD3d();
        thread = nullptr;
        threadId = 0;
        return 0;
    }

    if (g_plugin.m_bFullscreenOnStartup && !g_plugin.m_bFullscreenStretchOnStartup && !g_plugin.m_bBorderlessOnStartup && pD3DDevice != nullptr)
        ToggleFullScreen(hwnd);
    if (!g_plugin.m_bFullscreenOnStartup && g_plugin.m_bFullscreenStretchOnStartup && !g_plugin.m_bBorderlessOnStartup && pD3DDevice != nullptr)
        ToggleStretch(hwnd);
    if (!g_plugin.m_bFullscreenOnStartup && !g_plugin.m_bFullscreenStretchOnStartup && g_plugin.m_bBorderlessOnStartup && pD3DDevice != nullptr)
        ToggleBorderlessWindow(hwnd);

    MSG msg;
    msg.message = WM_NULL;

    PeekMessage(&msg, NULL, 0U, 0U, PM_NOREMOVE);
    while (WM_QUIT != msg.message) {
        presetTaskbar.SyncLock(g_plugin.m_bPresetLockedByUser);
        if (desktopWindowDestroyed || (g_plugin.m_bDesktopMode && !intentionalWindowClose && !IsWindow(hwnd))) {
            desktopWindowDestroyed = false;
            HWND replacement = createRenderWindow();
            if (!replacement || !pD3DDevice) {
                if (replacement) {
                    intentionalWindowClose = true;
                    DestroyWindow(replacement);
                }
                break;
            }

            SendMessageW(replacement, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
            SendMessageW(replacement, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
            g_plugin.PrepareForExternalDeviceReset();
            d3dPp.hDeviceWindow = replacement;
            g_plugin.ReplaceRenderWindow(replacement);
            if (FAILED(pD3DDevice->Reset(&d3dPp))) {
                intentionalWindowClose = true;
                DestroyWindow(replacement);
                break;
            }
            g_plugin.RestoreAfterExternalDeviceReset();
            hwnd = replacement;
            g_plugin.StartDesktopModeRecoveryTimers(hwnd);
        }

        if (PeekMessage(&msg, NULL, 0U, 0U, PM_REMOVE) != 0) {
            if (!HandleWebcamOpacityDialogMessage(&msg)) {
                TranslateMessage(&msg);
                DispatchMessage(&msg);
            }
        }
        else {
            if (!pendingPresetFiles.empty()) {
                auto path = std::move(pendingPresetFiles.front());
                pendingPresetFiles.pop_front();
                g_plugin.LoadPreset(path.c_str(), 0.0f);
            }
            GetAudioBuf(pcmLeftIn, pcmRightIn, SAMPLE_SIZE);
            RenderFrame();
			
		}
		frame++;
		////////////////////////////////////////////////////////////////////////////////////////////////
    }

    Recording::Shutdown();
    // The precache worker calls into the plugin and must finish before plugin
    // state and Direct3D resources are torn down.
    CloseWebcamOpacityDialog();
    StopShaderPrecacheThread();
    g_plugin.MyWriteConfig();
    g_plugin.PluginQuit();

    DeinitD3d();

    thread = nullptr;
    threadId = 0;

    return 1;
}

void StartRenderThread(HINSTANCE instance) {
    thread = (HANDLE) _beginthreadex(
        nullptr,
        0,
        &CreateWindowAndRun,
        (void *) instance,
        0,
        &threadId);
}

void StopShaderPrecacheThread()
{
    shaderPrecacheCancel.store(true);
    HANDLE precacheHandle = threadPrecache.exchange(nullptr);
    if (precacheHandle)
    {
        WaitForSingleObject(precacheHandle, INFINITE);
        CloseHandle(precacheHandle);
    }
}

unsigned __stdcall DoShaderPrecache(void* param) {

    // Give the render thread time to finish plugin and Direct3D initialization.
    for (int waited = 0; waited < 3000 && !shaderPrecacheCancel.load(); waited += 50)
        Sleep(50);
    if (shaderPrecacheCancel.load())
        return 0;

    HINSTANCE instance = (HINSTANCE)param;

    if (g_plugin.m_bShaderCaching && g_plugin.m_bShaderPrecachingAtStartup) {

        std::wstring cacheDir = SUBDIR L"shadercache";
        std::wstring compiledListPath = cacheDir + L"\\cached.txt";

        //Incubo_ - Check if the shader cache folder is already in. If not, create it.
        if (!std::filesystem::exists(cacheDir))
            std::filesystem::create_directory(cacheDir);
        //else
            //g_plugin.AddErrorNotif(L"Cannot create shadercache directory. Folder already exists or doesn't have permission to create.");

        // Abort if compiled.txt already exists, do this again if didn't precache shaders from precache.txt file accordingly.
        if (!g_plugin.m_bNeedsShaderReprecacheAtStartup)
            if (std::filesystem::exists(compiledListPath)) {
                std::cerr << "Shader cache already exists, skipping precompilation\n";
                return -1;
            }

        // Open precompile.txt
        std::ifstream file("precache.txt");
        if (!file.is_open()) {
            g_plugin.AddErrorNotif(L"Failed to open precache.txt");
            return -1;
        }

        // Prepare output file for compiled shader list
        std::wofstream compiledList(compiledListPath);
        if (!compiledList.is_open()) {
            std::wstring msg = L"Failed to create " + compiledListPath;
            wchar_t* writableMsg = &msg[0];  // Get non-const pointer to internal buffer
            g_plugin.AddErrorNotif(writableMsg);
            return -1;
        }

        g_plugin.AddError(L"Precaching shaders...", INFINITE, ERR_SHADER_PRECACHE, false);

        int compiledShaders = 0;
        std::string line;
        auto start = std::chrono::high_resolution_clock::now();

        // Set UTF-8 locale for the output stream
        compiledList.imbue(std::locale(std::locale::classic(), new std::codecvt_utf8<wchar_t>));

        while (std::getline(file, line)) {
            if (shaderPrecacheCancel.load())
                break;

            // Skip BOM if present (UTF-8)
            if (!line.empty() && line[0] == '\xEF' && line[1] == '\xBB' && line[2] == '\xBF') {
                line.erase(0, 3);
            }

            // Convert UTF-8 to wide string properly
            std::wstring wLine;
            if (!line.empty()) {
                int size_needed = MultiByteToWideChar(CP_UTF8, 0, &line[0], (int)line.size(), NULL, 0);
                wLine.resize(size_needed);
                MultiByteToWideChar(CP_UTF8, 0, &line[0], (int)line.size(), &wLine[0], size_needed);
            }

            // Trim whitespace
            wLine.erase(0, wLine.find_first_not_of(L" \t"));
            wLine.erase(wLine.find_last_not_of(L" \t") + 1);

            // Skip empty lines or comments
            if (wLine.empty() || wLine[0] == L'#') continue;

            // Check for wildcard
            if (!wLine.empty() && wLine.back() == L'*') {
                std::wstring dirPath = wLine.substr(0, line.length() - 1); // Remove '*'
                if (std::filesystem::exists(dirPath)) {
                    for (const auto& entry : std::filesystem::directory_iterator(dirPath)) {
                        if (shaderPrecacheCancel.load())
                            break;
                        if (entry.is_regular_file()) {
                            PrecachePresetShaders(entry.path().wstring(), compiledList, compiledShaders);
                        }
                    }
                }
            }
            else {
                PrecachePresetShaders(wLine, compiledList, compiledShaders);
            }
        }

        file.close();
        compiledList.close();
        if (shaderPrecacheCancel.load())
            return 0;

        auto end = std::chrono::high_resolution_clock::now();
        auto duration = std::chrono::duration<double>(end - start); // fractional seconds
        std::wstringstream ss;
        ss << std::fixed << std::setprecision(2) << duration.count();

        std::wstring message = L"Precached " + std::to_wstring(compiledShaders)
            + L" shaders. Finished in " + ss.str() + L" seconds.";

        wchar_t szMessage[256];
        wcsncpy_s(szMessage, message.c_str(), _TRUNCATE);
        g_plugin.ClearErrors(ERR_SHADER_PRECACHE);
        g_plugin.AddError(szMessage, 5, ERR_SHADER_PRECACHE, false);
        g_plugin.m_bNeedsShaderReprecacheAtStartup = false; // Finished precaching shaders, no need to reprecache again at startup.
    }
    return 0;
}

void PrecachePresetShaders(std::wstring& wLine, std::wofstream& compiledList, int& compiledShaders) {
    wchar_t szFile[512];
    // Treat anything without a drive letter as relative
    if (wLine.find(L":\\") == std::wstring::npos) {
        lstrcpyW(szFile, g_plugin.m_szBaseDir);
        lstrcatW(szFile, wLine.c_str());
    }
    else {
        lstrcpyW(szFile, wLine.c_str());
    }

    // Compile the shader
    if (std::filesystem::exists(std::filesystem::path(szFile))) {

        //Checks for MILKDROP_PRESET_VERSION and PSVERSION if it's a preset that contains shaders.
        std::ifstream presetFile(szFile);
        if (presetFile.is_open()) {
            std::string line;
            bool checkedShader = false;
            while (std::getline(presetFile, line)) {
                if (line.find("MILKDROP_PRESET_VERSION") != std::string::npos ||
                    line.find("PSVERSION") != std::string::npos)
                {
                    checkedShader = true;
                    break;
                }
            }
            presetFile.close();

            if (!checkedShader)
                return; // Skip non-shader presets
        }

        auto start = std::chrono::high_resolution_clock::now();
        g_plugin.CompilePresetShadersToFile(szFile);
        auto end = std::chrono::high_resolution_clock::now();
        auto durationMs = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
        std::wstring warn = L" ";
        if (durationMs > 1000) {
            warn = L"!";
        }
        compiledList << warn << std::setw(8) << std::setfill(L' ') << durationMs << " " << szFile << std::endl;
        compiledShaders++;
    }
}

void DeleteShaderCacheDirectory()
{
    std::wstring cacheDir = SUBDIR L"shadercache";

    if (std::filesystem::exists(cacheDir)) {
        try {
            std::filesystem::remove_all(cacheDir);
            printf("Shader cache directory deleted: %S\n", cacheDir.c_str());
        }
        catch (const std::filesystem::filesystem_error& ex) {
            printf("Error deleting shader cache directory: %s\n", ex.what());
        }
    }
}

void StartShaderPrecacheThread(HINSTANCE instance) {
    shaderPrecacheCancel.store(false);
    threadPrecache = (HANDLE)_beginthreadex(
        nullptr,
        0,
        &DoShaderPrecache,
        (void*)instance,
        0,
        &threadPrecacheId);
}

int StartThreads(HINSTANCE instance) {

    // Early init so we can read from settings
    g_plugin.PluginPreInitialize(0, 0);

    HRESULT hr = S_OK;

    hr = CoInitialize(NULL);
    if (FAILED(hr)) {
        ERR(L"CoInitialize failed: hr = 0x%08x", hr);
        return -__LINE__;
    }
    CoUninitializeOnExit cuoe;

    if (g_plugin.m_bCheckForDirectXAtStartup) {
        if (!g_plugin.CheckForDirectX9c()) {
            ERR(L"DirectX 9 DLL not in registry, closing...");
            return 0;
        }
        if (!g_plugin.CheckDX9DLL()) {
            ERR(L"DirectX 9 DLL not found, closing...");
            return 0;
        }

        // if we made it here, skip this check in the future
        g_plugin.m_bCheckForDirectXAtStartup = false;
    }

    // argc==1 No additional params. Output disabled.
    // argc==3 Two additional params. Output file enabled (32bit IEEE 754 FLOAT).
    // argc==4 Three additional params. Output file enabled (LITTLE ENDIAN PCM).
    int argc = 1;
    LPCWSTR argv[4] = { L"", L"--file", L"loopback-capture.wav", L"--int-16" };
    hr = S_OK;

    // parse command line
    CPrefs prefs(argc, argv, hr);
    if (FAILED(hr)) {
        ERR(L"CPrefs::CPrefs constructor failed: hr = 0x%08x", hr);
        return -__LINE__;
    }
    if (S_FALSE == hr) {
        // nothing to do
        return 0;
    }

    // create a "loopback capture has started" event
    HANDLE hStartedEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (NULL == hStartedEvent) {
        ERR(L"CreateEvent failed: last error is %u", GetLastError());
        return -__LINE__;
    }
    CloseHandleOnExit closeStartedEvent(hStartedEvent);

    // create a "stop capturing now" event
    HANDLE hStopEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (NULL == hStopEvent) {
        ERR(L"CreateEvent failed: last error is %u", GetLastError());
        return -__LINE__;
    }
    CloseHandleOnExit closeStopEvent(hStopEvent);

    // create arguments for loopback capture thread
    LoopbackCaptureThreadFunctionArguments threadArgs;
    threadArgs.hr = E_UNEXPECTED; // thread will overwrite this
    threadArgs.pMMDevice = prefs.m_pMMDevice;
    if (threadArgs.pMMDevice) threadArgs.pMMDevice->AddRef(); // The capture thread owns its device reference.
    threadArgs.bInt16 = prefs.m_bInt16;
    threadArgs.hFile = prefs.m_hFile;
    threadArgs.hStartedEvent = hStartedEvent;
    threadArgs.hStopEvent = hStopEvent;
    threadArgs.nFrames = 0;

    HANDLE hThread = CreateThread(
        NULL, 0,
        LoopbackCaptureThreadFunction, &threadArgs,
        0, NULL
    );
    if (NULL == hThread) {
        ERR(L"CreateThread failed: last error is %u", GetLastError());
        if (threadArgs.pMMDevice) threadArgs.pMMDevice->Release();
        threadArgs.pMMDevice = NULL;
        return -__LINE__;
    }
    CloseHandleOnExit closeThread(hThread);

    // wait for either capture to start or the thread to end
    HANDLE waitArray[2] = { hStartedEvent, hThread };
    DWORD dwWaitResult;
    dwWaitResult = WaitForMultipleObjects(
        ARRAYSIZE(waitArray), waitArray,
        FALSE, INFINITE
    );

    if (WAIT_OBJECT_0 + 1 == dwWaitResult) {
        ERR(L"Thread aborted before starting to loopback capture: hr = 0x%08x", threadArgs.hr);
        return -__LINE__;
    }

    if (WAIT_OBJECT_0 != dwWaitResult) {
        ERR(L"Unexpected WaitForMultipleObjects return value %u", dwWaitResult);
        return -__LINE__;
    }

    // at this point capture is running
    // wait for the user to press a key or for capture to error out

    StartShaderPrecacheThread(instance);
    /*HANDLE thread =*/ StartRenderThread(instance);
    WaitForSingleObject(thread, INFINITE);
    // Also cover render-window startup failures that return before the render
    // loop gets a chance to stop the worker.
    StopShaderPrecacheThread();

    //NEED TO STOP CAPTURE
    // at this point capture is running
    // wait for the user to press a key or for capture to error out
    {
        WaitForSingleObjectOnExit waitForThread(hThread);
        SetEventOnExit setStopEvent(hStopEvent);
        HANDLE hStdIn = GetStdHandle(STD_INPUT_HANDLE);

        if (INVALID_HANDLE_VALUE == hStdIn) {
            ERR(L"GetStdHandle returned INVALID_HANDLE_VALUE: last error is %u", GetLastError());
            return -__LINE__;
        }

        LOG(L"%s", L"Press Enter to quit...");

        HANDLE rhHandles[2] = { hThread, hStdIn };

        bool bKeepWaiting = true;
        while (bKeepWaiting) {

            dwWaitResult = WaitForMultipleObjects(2, rhHandles, FALSE, INFINITE);

            switch (dwWaitResult) {

            case WAIT_OBJECT_0: // hThread
                ERR(L"%s", L"The thread terminated early - something bad happened");
                bKeepWaiting = false;
                break;

            case WAIT_OBJECT_0 + 1: // hStdIn
                                    // see if any of them was an Enter key-up event
                /*INPUT_RECORD rInput[128];
                DWORD nEvents;
                if (!ReadConsoleInput(hStdIn, rInput, ARRAYSIZE(rInput), &nEvents)) {
                    ERR(L"ReadConsoleInput failed: last error is %u", GetLastError());
                    bKeepWaiting = false;
                }
                else {
                    for (DWORD i = 0; i < nEvents; i++) {
                        if (
                            KEY_EVENT == rInput[i].EventType &&
                            VK_RETURN == rInput[i].Event.KeyEvent.wVirtualKeyCode &&
                            !rInput[i].Event.KeyEvent.bKeyDown
                            ) {*/
                            LOG(L"%s", L"Stopping capture...");
                            bKeepWaiting = false;
                            break;
                /*        }
                    }
                    // if none of them were Enter key-up events,
                    // continue waiting
                }*/
                break;

            default:
                ERR(L"WaitForMultipleObjects returned unexpected value 0x%08x", dwWaitResult);
                bKeepWaiting = false;
                break;
            } // switch
        } // while
    } // naked scope

    // at this point the thread is definitely finished

	// MessageBoxA(NULL, "capture loop finished", "loopback", MB_OK);

    DWORD exitCode;
    if (!GetExitCodeThread(hThread, &exitCode)) {
        ERR(L"GetExitCodeThread failed: last error is %u", GetLastError());
        return -__LINE__;
    }

    if (0 != exitCode) {
        ERR(L"Loopback capture thread exit code is %u; expected 0", exitCode);
        return -__LINE__;
    }

    if (S_OK != threadArgs.hr) {
        ERR(L"Thread HRESULT is 0x%08x", threadArgs.hr);
        return -__LINE__;
    }

    if (NULL != prefs.m_szFilename) {
        // everything went well... fixup the fact chunk in the file
        MMRESULT result = mmioClose(prefs.m_hFile, 0);
        prefs.m_hFile = NULL;
        if (MMSYSERR_NOERROR != result) {
            ERR(L"mmioClose failed: MMSYSERR = %u", result);
            return -__LINE__;
        }

        // reopen the file in read/write mode
        MMIOINFO mi = { 0 };
        prefs.m_hFile = mmioOpenW(const_cast<LPWSTR>(prefs.m_szFilename), &mi, MMIO_READWRITE);
        if (NULL == prefs.m_hFile) {
            ERR(L"mmioOpen(\"%ls\", ...) failed. wErrorRet == %u", prefs.m_szFilename, mi.wErrorRet);
            return -__LINE__;
        }

        // descend into the RIFF/WAVE chunk
        MMCKINFO ckRIFF = { 0 };
        ckRIFF.ckid = MAKEFOURCC('W', 'A', 'V', 'E'); // this is right for mmioDescend
        result = mmioDescend(prefs.m_hFile, &ckRIFF, NULL, MMIO_FINDRIFF);
        if (MMSYSERR_NOERROR != result) {
            ERR(L"mmioDescend(\"WAVE\") failed: MMSYSERR = %u", result);
            return -__LINE__;
        }

        // descend into the fact chunk
        MMCKINFO ckFact = { 0 };
        ckFact.ckid = MAKEFOURCC('f', 'a', 'c', 't');
        result = mmioDescend(prefs.m_hFile, &ckFact, &ckRIFF, MMIO_FINDCHUNK);
        if (MMSYSERR_NOERROR != result) {
            ERR(L"mmioDescend(\"fact\") failed: MMSYSERR = %u", result);
            return -__LINE__;
        }

        // write the correct data to the fact chunk
        LONG lBytesWritten = mmioWrite(
            prefs.m_hFile,
            reinterpret_cast<PCHAR>(&threadArgs.nFrames),
            sizeof(threadArgs.nFrames)
        );
        if (lBytesWritten != sizeof(threadArgs.nFrames)) {
            ERR(L"Updating the fact chunk wrote %u bytes; expected %u", lBytesWritten, (UINT32)sizeof(threadArgs.nFrames));
            return -__LINE__;
        }

        // ascend out of the fact chunk
        result = mmioAscend(prefs.m_hFile, &ckFact, 0);
        if (MMSYSERR_NOERROR != result) {
            ERR(L"mmioAscend(\"fact\") failed: MMSYSERR = %u", result);
            return -__LINE__;
        }
    }

    // let prefs' destructor call mmioClose

    return 0;
}


#ifdef COMPILE_AS_DLL
    BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved) {
        module = hModule;
        api_orig_hinstance = hModule;
        return true;
    }
#else
    int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PSTR szCmdLine, int iCmdShow) {
        const int uploadResult = RunBeatDropLyricsUploadHelper(szCmdLine);
        if (uploadResult >= 0)
            return uploadResult;
        int argumentCount = 0;
        if (auto* arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount)) {
            LPCWSTR presetArg = nullptr;
            for (int i = 1; i < argumentCount; ++i) {
                if (IsMilkFile(arguments[i])) {
                    presetArg = arguments[i];
                    break;
                }
            }
            const bool presetRequested = presetArg != nullptr;
            auto path = presetRequested ? PresetArgumentPath(presetArg) : std::wstring{};
            LocalFree(arguments);
            if (presetRequested) {
                if (path.empty()) {
                    MessageBoxW(nullptr, L"BeatDrop could not open this preset path.",
                                L"BeatDrop Music Visualizer", MB_OK | MB_ICONERROR);
                    return 1;
                }
                const auto forwarding = ForwardPresetFile(path);
                if (forwarding == PresetForwarding::Accepted)
                    return 0;
                if (forwarding == PresetForwarding::Unavailable) {
                    MessageBoxW(nullptr, L"The running BeatDrop window could not accept the preset. Try opening the file again.",
                                L"BeatDrop Music Visualizer", MB_OK | MB_ICONERROR);
                    return 1;
                }
                // Explorer can start us in the preset's directory. Resolve the
                // argument first, then use BeatDrop's directory for its resources.
                const auto executable = BeatDropExecutablePath();
                const auto separator = executable.find_last_of(L"\\");
                if (separator != std::wstring::npos)
                    SetCurrentDirectoryW(executable.substr(0, separator + 1).c_str());
                g_plugin.m_startupPresetFile = std::move(path);
            }
        }

        api_orig_hinstance = hInstance;
        StartCrashReporter();
        const int result = g_plugin.CheckForDirectX9c() ? StartThreads(hInstance) : 0;
        StopCrashReporter();
        if (g_restartAfterExit)
            RestartBeatDropNow();
        return result;
    }
#endif

static std::string title;
/*
class VisaulizerPlugin : public musik::core::sdk::IPlugin {
    public:
        virtual void Release() override { }
        virtual const char* Name() override { return "Milkdrop2 IPcmVisualizer, IPlaybackRemote"; }
        virtual const char* Version() override { return "0.5.3"; }
        virtual const char* Author() override { return "clangen"; }
        virtual const char* Guid() override { return "5533c371-ed2b-40cf-aabb-f897661aeec1"; }
        virtual bool Configurable() override { return false; }
        virtual void Configure() override { }
        virtual void Reload() override { }
        virtual int SdkVersion() override { return musik::core::sdk::SdkVersion; }
};

class Visualizer :
    public musik::core::sdk::IPcmVisualizer ,
    public musik::core::sdk::IPlaybackRemote {
        public:
            virtual const char* Name() override {
                return "Milkdrop2";
            }

            virtual void Release() override {
                this->Hide();
            }

            virtual void SetPlaybackService(musik::core::sdk::IPlaybackService* playback) override {
                g_plugin.playbackService = playback;
                ::playback = playback;
            }

            virtual void OnTrackChanged(musik::core::sdk::ITrack* track) override {
                if (track) {
                    char buffer[1024];
                    track->GetString("title", buffer, 1024);
                    g_plugin.emulatedWinampSongTitle = std::string(buffer);
                }
                else {
                    g_plugin.emulatedWinampSongTitle = "";
                }
            }

            virtual void OnPlaybackStateChanged(musik::core::sdk::PlaybackState state) override {

            }

            virtual void OnVolumeChanged(double volume) override {

            }

            virtual void OnModeChanged(musik::core::sdk::RepeatMode repeatMode, bool shuffled) override {

            }

            virtual void OnPlayQueueChanged() override {

            }

            virtual void OnPlaybackTimeChanged(double time) override {

            }

            virtual void Write(musik::core::sdk::IBuffer* buffer) override {
                if (Visible()) {
                    float* b = buffer->BufferPointer();

                    std::unique_lock<std::mutex> lock(pcmMutex);

                    int n = 0;
                    for (int i = 0; i < buffer->Samples(); i++, n++) {
                        int x = i * 2;
                        pcmLeftIn[n % SAMPLE_SIZE] = (unsigned char)(b[i + 0] * 255.0f);
                        pcmRightIn[n % SAMPLE_SIZE] = (unsigned char)(b[i + 1] * 255.0f);
                    }
                }
            }

            virtual void Show() override {
                if (!Visible()) {
                    StartRenderThread(module);
                }
            }

            virtual void Hide() override {
                if (Visible()) {
                    PostThreadMessage(threadId, WM_QUIT, 0, 0);
                    WaitForSingleObject(thread, INFINITE);
                }
            }

            virtual bool Visible() override {
                return thread.load() != nullptr;
            }
};

static VisaulizerPlugin visualizerPlugin;
static Visualizer visualizer;

extern "C" DLL_EXPORT musik::core::sdk::IPlugin* GetPlugin() {
    return &visualizerPlugin;
}

extern "C" DLL_EXPORT musik::core::sdk::IPcmVisualizer* GetPcmVisualizer() {
    return &visualizer;
}

extern "C" DLL_EXPORT musik::core::sdk::IPlaybackRemote* GetPlaybackRemote() {
    return &visualizer;
}
*/
#ifdef DEBUG
struct _DEBUG_STATE {
    _DEBUG_STATE() {
    }

    ~_DEBUG_STATE() {
        _CrtDumpMemoryLeaks();
    }
};

_DEBUG_STATE ds;
#endif

#endif // BEATDROP_BUILD_CRASH_LINE_MAP
