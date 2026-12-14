#include "lyrics_editor.h"
#include "resource.h"

#include "lyrics_lrc.h"
#include "lyrics_manager.h"
#include "songtitlegetter.h"

#include <algorithm>
#include <array>
#include <bcrypt.h>
#include <cctype>
#include <cmath>
#include <commctrl.h>
#include <commdlg.h>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cwctype>
#include <fstream>
#include <richedit.h>
#include <sstream>
#include <winhttp.h>

extern SongTitleGetter songtitlegetter;

namespace
{
    constexpr int ID_INPUT = 1000;
    constexpr int ID_PARSED = 1001;
    constexpr int ID_PARSE = 1002;
    constexpr int ID_IMPORT = 1003;
    constexpr int ID_DELETE = 1004;
    constexpr int ID_INSERT = 1005;
    constexpr int ID_UNDO = 1006;
    constexpr int ID_REDO = 1007;
    constexpr int ID_SEEK = 1008;
    constexpr int ID_RESET = 1009;
    constexpr int ID_CAPTURE = 1010;
    constexpr int ID_MINUS5 = 1011;
    constexpr int ID_PLUS5 = 1012;
    constexpr int ID_UP = 1013;
    constexpr int ID_DOWN = 1014;
    constexpr int ID_SAVE = 1015;
    constexpr int ID_CLOSE = 1016;
    constexpr int ID_STATUS = 1017;
    constexpr int ID_INPUT_LABEL = 1018;
    constexpr int ID_PARSED_LABEL = 1019;
    constexpr int ID_MINUS30 = 1020;
    constexpr int ID_MINUS10 = 1021;
    constexpr int ID_PLUS10 = 1022;
    constexpr int ID_PLUS30 = 1023;
    constexpr int ID_UPLOAD = 1024;
    constexpr int ID_AUTO_APPLY = 1025;
    constexpr int ID_CLEAR_CACHE = 1026;
    constexpr UINT_PTR STATUS_TIMER = 1;
    // Only the Preparing -> CancelRequested or Preparing -> Publishing transition
    // can win. Never promise cancellation after a publish request can be sent.
    enum UploadPhase : LONG { Preparing, CancelRequested, Publishing, Uploaded, UploadFailed, UploadCancelled };
    bool IsUploadActive(LONG phase)
    {
        return phase >= Preparing && phase <= Publishing;
    }

    struct SharedUpload
    {
        volatile LONG phase;
        char payload[2 * 1024 * 1024];
        wchar_t successMessage[2048];
        wchar_t statusMessage[512];
    };
    struct UploadJob
    {
        HANDLE mapping = nullptr;
        HANDLE process = nullptr;
        SharedUpload* data = nullptr;
        void Close()
        {
            if (data) UnmapViewOfFile(data);
            if (mapping) CloseHandle(mapping);
            if (process) CloseHandle(process);
            data = nullptr;
            mapping = process = nullptr;
        }
        ~UploadJob() { Close(); }
    };
    UploadJob uploadJob;
    SharedUpload* workerUpload = nullptr;

    LONG CurrentUploadPhase(SharedUpload* data)
    {
        return InterlockedCompareExchange(&data->phase, Preparing, Preparing);
    }
    const wchar_t* kClassName = L"BeatDropLyricsEditorWindow";

    const wchar_t* RichEditClass()
    {
        // Rich Edit registers window procedures backed by this DLL.  Keep one
        // module reference for the application's lifetime rather than loading
        // once per editor window or unloading during Rich Edit's teardown.
        static HMODULE module = nullptr;
        static bool initialized = false;
        static bool usesMsftEdit = false;
        if (!initialized)
        {
            initialized = true;
            module = LoadLibraryW(L"Msftedit.dll");
            usesMsftEdit = module != nullptr;
            if (!module)
                module = LoadLibraryW(L"Riched20.dll");
        }
        return usesMsftEdit ? MSFTEDIT_CLASS : L"RichEdit20W";
    }

    HBRUSH WindowBrush()
    {
        static HBRUSH brush = CreateSolidBrush(RGB(30, 30, 34));
        return brush;
    }

    HBRUSH PaneBrush()
    {
        static HBRUSH brush = CreateSolidBrush(RGB(43, 43, 49));
        return brush;
    }

    HFONT EditorFont()
    {
        static HFONT font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE,
            FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        return font;
    }

    HFONT StrongEditorFont()
    {
        static HFONT font = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE,
            FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        return font;
    }

    void MakePill(HWND button, int width)
    {
        if (button)
            SetWindowRgn(button, CreateRoundRectRgn(0, 0, width, 32, 14, 14), TRUE);
    }

    void DrawHistoryIcon(HDC dc, const RECT& bounds, bool redo, bool enabled)
    {
        const int centreX = bounds.left + 16;
        const int centreY = (bounds.top + bounds.bottom) / 2;
        const COLORREF color = enabled ? RGB(244, 244, 248) : RGB(120, 120, 126);
        HPEN pen = CreatePen(PS_SOLID, 2, color);
        HBRUSH brush = CreateSolidBrush(color);
        HGDIOBJ oldPen = SelectObject(dc, pen);
        HGDIOBJ oldBrush = SelectObject(dc, brush);

        // Each head starts at the end of its arc and points along that arc's
        // tangent. Undo is the reverse of Redo.
        if (redo)
            Arc(dc, centreX - 8, centreY - 8, centreX + 8, centreY + 8,
                centreX + 5, centreY - 5, centreX - 6, centreY + 4);
        else
            Arc(dc, centreX - 8, centreY - 8, centreX + 8, centreY + 8,
                centreX - 5, centreY + 5, centreX + 6, centreY - 4);

        POINT arrow[3] = {};
        if (redo)
        {
            // Attach the same down-right head to the arc's other cap (+5, -5)
            // without rotating it.  The cap lies across this triangle's base.
            arrow[0] = {centreX + 10, centreY};
            arrow[1] = {centreX + 2, centreY - 2};
            arrow[2] = {centreX + 8, centreY - 8};
        }
        else
        {
            // The reverse arc ends at (+6, -4), then continues up-left.
            arrow[0] = {centreX + 1, centreY - 9};
            arrow[1] = {centreX + 9, centreY - 7};
            arrow[2] = {centreX + 3, centreY - 1};
        }
        Polygon(dc, arrow, 3);

        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(brush);
        DeleteObject(pen);
    }

    void DrawReorderArrow(HDC dc, const RECT& bounds, bool up, bool enabled)
    {
        const int centreX = (bounds.left + bounds.right) / 2;
        const int centreY = (bounds.top + bounds.bottom) / 2;
        const COLORREF color = enabled ? RGB(244, 244, 248) : RGB(120, 120, 126);
        HBRUSH brush = CreateSolidBrush(color);
        HGDIOBJ oldBrush = SelectObject(dc, brush);
        HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));

        POINT arrow[7] = {};
        if (up)
        {
            arrow[0] = {centreX, centreY - 9};
            arrow[1] = {centreX - 8, centreY - 1};
            arrow[2] = {centreX - 4, centreY - 1};
            arrow[3] = {centreX - 4, centreY + 8};
            arrow[4] = {centreX + 4, centreY + 8};
            arrow[5] = {centreX + 4, centreY - 1};
            arrow[6] = {centreX + 8, centreY - 1};
        }
        else
        {
            arrow[0] = {centreX, centreY + 9};
            arrow[1] = {centreX - 8, centreY + 1};
            arrow[2] = {centreX - 4, centreY + 1};
            arrow[3] = {centreX - 4, centreY - 8};
            arrow[4] = {centreX + 4, centreY - 8};
            arrow[5] = {centreX + 4, centreY + 1};
            arrow[6] = {centreX + 8, centreY + 1};
        }
        Polygon(dc, arrow, static_cast<int>(_countof(arrow)));

        SelectObject(dc, oldPen);
        SelectObject(dc, oldBrush);
        DeleteObject(brush);
    }

    std::string JsonEscape(const std::string& value)
    {
        std::string escaped;
        escaped.reserve(value.size() + 16);
        for (const unsigned char ch : value)
        {
            switch (ch)
            {
            case '\\': escaped += "\\\\"; break;
            case '"': escaped += "\\\""; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            default:
                if (ch < 0x20)
                {
                    char encoded[7] = {};
                    sprintf_s(encoded, "\\u%04x", ch);
                    escaped += encoded;
                }
                else
                    escaped += static_cast<char>(ch);
                break;
            }
        }
        return escaped;
    }

    std::string JsonStringValue(const std::string& body, const char* key)
    {
        const std::string marker = std::string("\"") + key + "\"";
        size_t at = body.find(marker);
        if (at == std::string::npos)
            return std::string();
        at = body.find(':', at + marker.size());
        if (at == std::string::npos)
            return std::string();
        at = body.find('"', at + 1);
        if (at == std::string::npos)
            return std::string();

        std::string result;
        for (++at; at < body.size(); ++at)
        {
            if (body[at] == '"')
                break;
            if (body[at] == '\\' && at + 1 < body.size())
            {
                const char escaped = body[++at];
                result += escaped == 'n' ? '\n' : escaped == 'r' ? '\r' :
                    escaped == 't' ? '\t' : escaped;
            }
            else
                result += body[at];
        }
        return result;
    }

    bool Sha256(const std::string& value, std::array<BYTE, 32>& digest)
    {
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        DWORD objectLength = 0;
        DWORD resultLength = 0;
        bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM,
            nullptr, 0) == 0;
        if (ok)
            ok = BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
                reinterpret_cast<PUCHAR>(&objectLength), sizeof(objectLength),
                &resultLength, 0) == 0;
        std::vector<BYTE> object(objectLength);
        if (ok)
            ok = BCryptCreateHash(algorithm, &hash, object.data(), objectLength,
                nullptr, 0, 0) == 0;
        if (ok)
            ok = BCryptHashData(hash, reinterpret_cast<PUCHAR>(
                const_cast<char*>(value.data())), static_cast<ULONG>(value.size()), 0) == 0;
        if (ok)
            ok = BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) == 0;
        if (hash)
            BCryptDestroyHash(hash);
        if (algorithm)
            BCryptCloseAlgorithmProvider(algorithm, 0);
        return ok;
    }

    bool HashMeetsTarget(const std::array<BYTE, 32>& hash, const std::string& target)
    {
        if (target.size() != 64)
            return false;
        constexpr char hex[] = "0123456789abcdef";
        for (size_t index = 0; index < hash.size(); ++index)
        {
            const char expectedHigh = static_cast<char>(std::tolower(
                static_cast<unsigned char>(target[index * 2])));
            const char expectedLow = static_cast<char>(std::tolower(
                static_cast<unsigned char>(target[index * 2 + 1])));
            const char actualHigh = hex[hash[index] >> 4];
            const char actualLow = hex[hash[index] & 15];
            if (actualHigh != expectedHigh)
                return actualHigh < expectedHigh;
            if (actualLow != expectedLow)
                return actualLow < expectedLow;
        }
        return true;
    }

    std::string SolveChallenge(const std::string& prefix, const std::string& target)
    {
        // LRCLIB supplies the target.  This runs on the worker thread so even
        // a slow proof-of-work does not freeze text editing or playback sync.
        for (uint64_t nonce = 0; nonce < 1000000000ULL; ++nonce)
        {
            if (workerUpload && CurrentUploadPhase(workerUpload) == CancelRequested)
                return std::string();
            std::array<BYTE, 32> hash = {};
            const std::string candidate = prefix + std::to_string(nonce);
            if (Sha256(candidate, hash) && HashMeetsTarget(hash, target))
                return std::to_string(nonce);
        }
        return std::string();
    }

    bool PostLrclib(const wchar_t* path, const std::string& body,
        const std::wstring& extraHeaders, DWORD& status, std::string& response)
    {
        // DEFAULT_PROXY works on the supported Vista-and-newer line.  HTTPS
        // protocol support remains governed by the user\'s installed Windows
        // updates and TLS configuration.
        HINTERNET session = WinHttpOpen(L"BeatDrop Music Visualizer/1.5 "
            L"(https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer)",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session)
            return false;
        WinHttpSetTimeouts(session, 10000, 10000, 20000, 20000);
        HINTERNET connection = WinHttpConnect(session, L"lrclib.net",
            INTERNET_DEFAULT_HTTPS_PORT, 0);
        HINTERNET request = connection ? WinHttpOpenRequest(connection, L"POST", path,
            nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
            WINHTTP_FLAG_SECURE) : nullptr;
        const std::wstring headers = L"Content-Type: application/json\r\nAccept: application/json\r\n" + extraHeaders;
        const bool ok = request && WinHttpSendRequest(request, headers.c_str(),
            static_cast<DWORD>(headers.size()), const_cast<char*>(body.data()),
            static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0) &&
            WinHttpReceiveResponse(request, nullptr);
        if (ok)
        {
            DWORD size = sizeof(status);
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE |
                WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status,
                &size, WINHTTP_NO_HEADER_INDEX);
            DWORD available = 0;
            while (WinHttpQueryDataAvailable(request, &available) && available)
            {
                std::string chunk(available, '\0');
                DWORD read = 0;
                if (!WinHttpReadData(request, &chunk[0], available, &read) || !read)
                    break;
                response.append(chunk.data(), read);
            }
        }
        if (request)
            WinHttpCloseHandle(request);
        if (connection)
            WinHttpCloseHandle(connection);
        WinHttpCloseHandle(session);
        return ok;
    }

    bool FirstTimestamp(const std::wstring& line, size_t& start, size_t& end,
        double& seconds);

    std::wstring PlainLyrics(const std::wstring& lyrics)
    {
        std::wistringstream input(lyrics);
        std::wostringstream output;
        std::wstring row;
        bool firstLine = true;
        while (std::getline(input, row))
        {
            if (!row.empty() && row.back() == L'\r')
                row.pop_back();
            size_t start = 0;
            size_t end = 0;
            double seconds = 0.0;
            while (FirstTimestamp(row, start, end, seconds) && start == 0)
            {
                row.erase(0, end + 1);
                if (!row.empty() && row.front() == L' ')
                    row.erase(0, 1);
            }
            if (!firstLine)
                output << L"\n";
            output << row;
            firstLine = false;
        }
        return output.str();
    }

    std::wstring SynchronizedLyrics(const std::wstring& lyrics)
    {
        std::wistringstream input(lyrics);
        std::wostringstream output;
        std::wstring row;
        bool firstLine = true;
        while (std::getline(input, row))
        {
            if (!row.empty() && row.back() == L'\r')
                row.pop_back();

            size_t start = 0;
            size_t end = 0;
            double seconds = 0.0;
            if (!FirstTimestamp(row, start, end, seconds) || start != 0)
                continue;

            if (!firstLine)
                output << L"\n";
            output << row;
            firstLine = false;
        }
        return output.str();
    }

    std::wstring LrcMetadataValue(const std::wstring& source,
        const std::wstring& requestedKey)
    {
        std::wistringstream input(source);
        std::wstring row;
        while (std::getline(input, row))
        {
            row = BeatDropLrc::Trim(row);
            if (row.empty())
                continue;
            if (row.front() != L'[')
                break;

            const size_t close = row.find(L']');
            if (close == std::wstring::npos)
                break;

            const std::wstring tag = row.substr(1, close - 1);
            double timestamp = 0.0;
            if (BeatDropLrc::ParseTimestamp(tag, timestamp))
                break;

            const size_t colon = tag.find(L':');
            if (colon == std::wstring::npos)
                continue;

            std::wstring key = BeatDropLrc::Trim(tag.substr(0, colon));
            if (key.size() != requestedKey.size())
                continue;
            bool matches = true;
            for (size_t index = 0; index < key.size(); ++index)
            {
                if (std::towlower(key[index]) != std::towlower(requestedKey[index]))
                {
                    matches = false;
                    break;
                }
            }
            if (matches)
                return BeatDropLrc::Trim(tag.substr(colon + 1));
        }
        return std::wstring();
    }

    bool ParseDurationValue(const std::wstring& rawValue, double& seconds)
    {
        const std::wstring value = BeatDropLrc::Trim(rawValue);
        if (value.empty())
            return false;

        const size_t colon = value.find(L':');
        unsigned long long minutes = 0;
        size_t decimalStart = 0;
        if (colon != std::wstring::npos)
        {
            if (value.find(L':', colon + 1) != std::wstring::npos || colon == 0)
                return false;
            if (!BeatDropLrc::ParseUnsigned(value.substr(0, colon), minutes))
                return false;
            decimalStart = colon + 1;
        }

        double parsed = 0.0;
        double fractionScale = 0.1;
        bool sawDigit = false;
        bool sawDecimal = false;
        unsigned long long wholeSeconds = 0;
        for (size_t index = decimalStart; index < value.size(); ++index)
        {
            const wchar_t ch = value[index];
            if (ch == L'.' && !sawDecimal)
            {
                sawDecimal = true;
                continue;
            }
            if (ch < L'0' || ch > L'9')
                return false;
            sawDigit = true;
            const unsigned digit = static_cast<unsigned>(ch - L'0');
            if (!sawDecimal)
            {
                if (wholeSeconds > (3600ULL - digit) / 10ULL)
                    return false;
                wholeSeconds = wholeSeconds * 10ULL + digit;
            }
            else
            {
                parsed += digit * fractionScale;
                fractionScale *= 0.1;
            }
        }
        if (!sawDigit)
            return false;
        if (colon != std::wstring::npos && wholeSeconds >= 60)
            return false;

        parsed += static_cast<double>(wholeSeconds);
        if (colon != std::wstring::npos)
            parsed += static_cast<double>(minutes) * 60.0;
        if (parsed <= 0.0 || parsed > 3600.0)
            return false;
        seconds = parsed;
        return true;
    }

    void PostUploadResult(bool succeeded,
        const std::wstring& popupMessage,
        const std::wstring& statusMessage = std::wstring())
    {
        const bool cancelled = CurrentUploadPhase(workerUpload) == CancelRequested;
        const std::wstring message = cancelled ?
            L"Lyrics upload cancelled. No lyrics were submitted to LRCLIB." : popupMessage;
        const std::wstring editorStatus = cancelled ? L"Lyrics upload cancelled" :
            (statusMessage.empty() ? popupMessage : statusMessage);
        wcsncpy_s(workerUpload->statusMessage, editorStatus.c_str(), _TRUNCATE);
        InterlockedExchange(&workerUpload->phase,
            cancelled ? UploadCancelled : succeeded ? Uploaded : UploadFailed);
        // The helper owns this dialog, so closing the editor or visualizer does
        // not destroy it. Publish the final state before waiting for dismissal.
        MessageBoxW(nullptr, message.c_str(), L"LRCLIB upload",
            MB_OK | MB_SETFOREGROUND |
            ((succeeded || cancelled) ? MB_ICONINFORMATION : MB_ICONERROR));
    }

    bool BeginUpload(const std::string& payload, const std::wstring& successMessage)
    {
        if (payload.size() >= sizeof(SharedUpload::payload) ||
            successMessage.size() >= sizeof(SharedUpload::successMessage) / sizeof(wchar_t))
            return false;
        uploadJob.Close();
        SECURITY_ATTRIBUTES security = {sizeof(security), nullptr, TRUE};
        uploadJob.mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, &security,
            PAGE_READWRITE, 0, sizeof(SharedUpload), nullptr);
        if (!uploadJob.mapping)
        {
            uploadJob.Close();
            return false;
        }
        uploadJob.data = static_cast<SharedUpload*>(MapViewOfFile(uploadJob.mapping,
            FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedUpload)));
        if (!uploadJob.data)
        {
            uploadJob.Close();
            return false;
        }
        strcpy_s(uploadJob.data->payload, payload.c_str());
        wcscpy_s(uploadJob.data->successMessage, successMessage.c_str());
        wcscpy_s(uploadJob.data->statusMessage, L"Preparing lyrics upload. You can cancel before publishing.");
        wchar_t executable[32768] = {};
        const DWORD length = GetModuleFileNameW(nullptr, executable, _countof(executable));
        if (!length || length >= _countof(executable))
        {
            uploadJob.Close();
            return false;
        }
        std::wstring command = std::wstring(L"\"") + executable +
            L"\" --beatdrop-lyrics-upload " + std::to_wstring(
                reinterpret_cast<uintptr_t>(uploadJob.mapping));
        // Inherit only the job mapping, whose handle is duplicated into the child
        // before CreateProcess returns. Closing BeatDrop immediately is safe.
        SIZE_T attributeBytes = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeBytes);
        std::vector<BYTE> attributes(attributeBytes);
        STARTUPINFOEXW startup = {};
        startup.StartupInfo.cb = sizeof(startup);
        startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
        if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &attributeBytes))
        {
            uploadJob.Close();
            return false;
        }
        if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0,
            PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &uploadJob.mapping, sizeof(HANDLE), nullptr, nullptr))
        {
            DeleteProcThreadAttributeList(startup.lpAttributeList);
            uploadJob.Close();
            return false;
        }
        PROCESS_INFORMATION process = {};
        const BOOL started = CreateProcessW(executable, &command[0], nullptr, nullptr, TRUE,
            EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &startup.StartupInfo, &process);
        DeleteProcThreadAttributeList(startup.lpAttributeList);
        SetHandleInformation(uploadJob.mapping, HANDLE_FLAG_INHERIT, 0);
        if (!started)
        {
            uploadJob.Close();
            return false;
        }
        CloseHandle(process.hThread);
        uploadJob.process = process.hProcess;
        return true;
    }

    bool LineRange(const std::wstring& document, int line, size_t& start, size_t& end)
    {
        if (line < 0)
            return false;
        start = 0;
        for (int index = 0; index < line; ++index)
        {
            const size_t newline = document.find(L'\n', start);
            if (newline == std::wstring::npos)
                return false;
            start = newline + 1;
        }
        end = document.find_first_of(L"\r\n", start);
        if (end == std::wstring::npos)
            end = document.size();
        return start <= document.size();
    }

    // Rich Edit stores a paragraph break as one character, whereas
    // GetWindowTextW exposes it as CRLF.  Keep conversions at the editor
    // boundary so document operations can consistently use CRLF text.
    LONG DocumentIndexToRichEditPosition(const std::wstring& document, size_t index)
    {
        index = min(index, document.size());
        LONG position = 0;
        for (size_t cursor = 0; cursor < index; ++cursor)
            if (document[cursor] != L'\r')
                ++position;
        return position;
    }

    size_t RichEditPositionToDocumentIndex(const std::wstring& document, LONG position)
    {
        if (position <= 0)
            return 0;
        LONG richEditPosition = 0;
        size_t cursor = 0;
        while (cursor < document.size())
        {
            if (document[cursor] == L'\r')
            {
                ++cursor;
                continue;
            }
            if (richEditPosition >= position)
                break;
            ++richEditPosition;
            ++cursor;
        }
        return cursor;
    }

    bool FirstTimestamp(const std::wstring& line, size_t& start, size_t& end, double& seconds)
    {
        start = line.find(L'[');
        if (start == std::wstring::npos)
            return false;
        end = line.find(L']', start + 1);
        if (end == std::wstring::npos)
            return false;
        return BeatDropLrc::ParseTimestamp(line.substr(start + 1, end - start - 1), seconds);
    }

    std::wstring FormatTimestamp(double seconds)
    {
        const long long centiseconds = (std::max)(0LL,
            static_cast<long long>(seconds * 100.0 + 0.5));
        wchar_t value[32] = {};
        swprintf_s(value, L"[%02lld:%02lld.%02lld]", centiseconds / 6000,
            (centiseconds / 100) % 60, centiseconds % 100);
        return value;
    }

    std::wstring ReadUtf8OrAnsi(const wchar_t* path)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file)
            return std::wstring();
        std::string bytes((std::istreambuf_iterator<char>(file)),
            std::istreambuf_iterator<char>());
        if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xef &&
            static_cast<unsigned char>(bytes[1]) == 0xbb &&
            static_cast<unsigned char>(bytes[2]) == 0xbf)
            bytes.erase(0, 3);
        if (bytes.empty())
            return std::wstring();
        int count = MultiByteToWideChar(CP_UTF8, 0, bytes.data(),
            static_cast<int>(bytes.size()), nullptr, 0);
        UINT encoding = CP_UTF8;
        if (count <= 0)
        {
            encoding = CP_ACP;
            count = MultiByteToWideChar(encoding, 0, bytes.data(),
                static_cast<int>(bytes.size()), nullptr, 0);
        }
        if (count <= 0)
            return std::wstring();
        std::wstring result(static_cast<size_t>(count), L'\0');
        MultiByteToWideChar(encoding, 0, bytes.data(), static_cast<int>(bytes.size()),
            &result[0], count);
        return result;
    }

    // LRCLIB responses in the wild occasionally contain successive timestamped
    // lines without line breaks.  The input pane should always remain readable,
    // while consecutive timestamps with one shared lyric stay on one source row.
    std::wstring NormalizeInputText(const std::wstring& source)
    {
        std::wstring result;
        result.reserve(source.size() + 32);
        bool lineHasTimedTag = false;
        bool textAfterTimedTag = false;
        bool otherTextOnLine = false;

        for (size_t index = 0; index < source.size(); )
        {
            const wchar_t ch = source[index];
            if (ch == L'\r' || ch == L'\n')
            {
                if (result.empty() || result.back() != L'\n')
                    result += L"\r\n";
                if (ch == L'\r' && index + 1 < source.size() && source[index + 1] == L'\n')
                    ++index;
                ++index;
                lineHasTimedTag = false;
                textAfterTimedTag = false;
                otherTextOnLine = false;
                continue;
            }

            if (ch == L'[')
            {
                const size_t close = source.find(L']', index + 1);
                double ignoredSeconds = 0.0;
                if (close != std::wstring::npos && BeatDropLrc::ParseTimestamp(
                    source.substr(index + 1, close - index - 1), ignoredSeconds))
                {
                    // Break when a prior timestamp already owns lyric text, or
                    // after metadata/non-timed content.  Do not split [t][t]
                    // because those two tags legitimately share one lyric.
                    if (!result.empty() && result.back() != L'\n' &&
                        ((lineHasTimedTag && textAfterTimedTag) || otherTextOnLine))
                    {
                        result += L"\r\n";
                        lineHasTimedTag = false;
                        textAfterTimedTag = false;
                        otherTextOnLine = false;
                    }
                    result.append(source, index, close - index + 1);
                    lineHasTimedTag = true;
                    index = close + 1;
                    continue;
                }
            }

            result.push_back(ch);
            if (!iswspace(static_cast<wint_t>(ch)))
            {
                if (lineHasTimedTag)
                    textAfterTimedTag = true;
                else
                    otherTextOnLine = true;
            }
            ++index;
        }

        // The loop intentionally coalesces physical line endings. Restore the
        // semantic blank separator used between a leading LRC metadata block
        // and its first synchronized lyric.
        bool sawMetadata = false;
        for (size_t lineStart = 0; lineStart < result.size(); )
        {
            const size_t lineEnd = result.find(L'\n', lineStart);
            const size_t contentEnd = lineEnd == std::wstring::npos ? result.size() :
                (lineEnd > lineStart && result[lineEnd - 1] == L'\r' ? lineEnd - 1 : lineEnd);
            const std::wstring line = result.substr(lineStart, contentEnd - lineStart);
            const size_t close = line.find(L']');
            double seconds = 0.0;
            const bool timed = !line.empty() && line.front() == L'[' &&
                close != std::wstring::npos &&
                BeatDropLrc::ParseTimestamp(line.substr(1, close - 1), seconds);
            if (timed && sawMetadata)
            {
                result.insert(lineStart, L"\r\n");
                break;
            }
            if (!line.empty() && line.front() == L'[' && close != std::wstring::npos && !timed)
                sawMetadata = true;
            else if (!line.empty())
                break;
            if (lineEnd == std::wstring::npos)
                break;
            lineStart = lineEnd + 1;
        }
        return result;
    }

    std::wstring BuildParsedText(const std::wstring& normalizedInput)
    {
        // Keep every lyric row.  A partially synchronized LRC is a normal
        // editing state: parsed timestamps stay in place while plain rows are
        // retained for Capture timestamp instead of being dropped or sorted.
        std::wistringstream input(normalizedInput);
        std::wostringstream output;
        std::wstring row;
        bool inHeader = true;
        bool wroteLyric = false;
        while (std::getline(input, row))
        {
            if (!row.empty() && row.back() == L'\r')
                row.pop_back();

            const size_t close = row.find(L']');
            double seconds = 0.0;
            const bool timed = !row.empty() && row.front() == L'[' &&
                close != std::wstring::npos &&
                BeatDropLrc::ParseTimestamp(row.substr(1, close - 1), seconds);
            const bool metadata = !row.empty() && row.front() == L'[' &&
                close != std::wstring::npos && !timed;
            if (inHeader && (metadata || row.empty()))
                continue;
            inHeader = false;

            if (wroteLyric)
                output << L"\r\n";
            output << row;
            wroteLyric = true;
        }
        return output.str();
    }

    // Metadata is intentionally edited in the Input pane.  Parsed Text only
    // contains timed lyrics, so extract the leading non-timestamp LRC tags
    // before saving and leave every user edit to that header intact.
    std::wstring EditableHeader(const std::wstring& input)
    {
        std::wistringstream lines(input);
        std::wstring row;
        std::wostringstream header;
        bool foundHeader = false;

        while (std::getline(lines, row))
        {
            if (!row.empty() && row.back() == L'\r')
                row.pop_back();
            if (row.empty())
            {
                if (foundHeader)
                    continue;
                continue;
            }

            const size_t close = row.find(L']');
            double seconds = 0.0;
            const bool isTimedLine = row.front() == L'[' && close != std::wstring::npos &&
                BeatDropLrc::ParseTimestamp(row.substr(1, close - 1), seconds);
            if (row.front() != L'[' || close == std::wstring::npos || isTimedLine)
                break;

            if (foundHeader)
                header << L"\r\n";
            header << row;
            foundHeader = true;
        }
        return header.str();
    }

    std::wstring DocumentForSave(const std::wstring& input,
        const std::wstring& synchronizedLyrics, bool& hasEditableHeader)
    {
        const std::wstring header = EditableHeader(input);
        hasEditableHeader = !header.empty();
        if (!hasEditableHeader)
            return synchronizedLyrics;

        size_t firstLyric = 0;
        while (firstLyric < synchronizedLyrics.size() &&
            (synchronizedLyrics[firstLyric] == L'\r' || synchronizedLyrics[firstLyric] == L'\n'))
            ++firstLyric;
        // Exactly one empty line separates LRC metadata from its timed script.
        return header + L"\r\n\r\n" + synchronizedLyrics.substr(firstLyric);
    }

    std::wstring LyricsReadyStatus(const std::wstring& lyrics)
    {
        if (BeatDropLrc::Trim(lyrics).empty())
            return L"Write, paste or import lyrics, then select each line and capture timestamps.";
        return BeatDropLrc::Parse(lyrics).empty() ?
            L"Plain lyrics ready. Select each line and capture timestamps to synchronize them." :
            L"Synchronized lyrics ready.";
    }

    std::wstring TrackLookupStatus(const BeatDropLyricsManager* manager)
    {
        if (manager && manager->Status() == L"No lyrics found")
            return L"No lyrics found for this track. Write, paste or import lyrics to synchronize them.";
        return L"Looking up lyrics for this track...";
    }
}

void BeatDropLyricsEditor::Open(HWND owner, BeatDropLyricsManager* manager,
    const std::wstring& artist, const std::wstring& title)
{
    m_manager = manager;
    m_artist = artist;
    m_title = title;
    const auto activateEditor = [&]()
    {
        if (!m_hwnd) return;
        // The helper outlives the editor window. Refresh its controls before
        // showing them, including when an existing editor is activated again.
        m_lastUploadPhase = -1;
        UpdateUploadStatus();
        const HWND previousFocus = GetFocus();
        ShowWindow(m_hwnd, SW_SHOWNORMAL);
        SetWindowPos(m_hwnd, HWND_TOP, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(m_hwnd);
        SetActiveWindow(m_hwnd);
        SetFocus(IsChild(m_hwnd, previousFocus) ? previousFocus : m_input);
    };
    if (!m_hwnd)
    {
        WNDCLASSEXW windowClass = {};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.lpfnWndProc = WindowProc;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.hIcon = LoadIconW(windowClass.hInstance, MAKEINTRESOURCEW(IDI_LYRICS_EDITOR_ICON));
        windowClass.hIconSm = static_cast<HICON>(LoadImageW(windowClass.hInstance,
            MAKEINTRESOURCEW(IDI_LYRICS_EDITOR_ICON), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
        windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        windowClass.hbrBackground = WindowBrush();
        windowClass.lpszClassName = kClassName;
        RegisterClassExW(&windowClass);
        CreateWindowExW(WS_EX_APPWINDOW, kClassName, L"BeatDrop Lyrics Editor",
            WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
            1160, 720, owner, nullptr, windowClass.hInstance, this);
        activateEditor();
        return;
    }

    const std::wstring source = NormalizeInputText(
        m_manager ? m_manager->CurrentLrc() : std::wstring());
    m_lastLoadedLrc = source;
    Write(m_input, source);
    Write(m_parsed, BuildParsedText(source));
    m_lastAppliedParsed = Read(m_parsed);
    m_undo.clear();
    m_redo.clear();
    FormatParsedText();
    UpdateHistoryButtons();
    SetWindowTextW(m_hwnd, (L"BeatDrop Lyrics Editor - " + m_artist + L" - " + m_title).c_str());
    m_lastManagerStatus = m_manager ? m_manager->Status() : std::wstring();
    const std::wstring parsedLyrics = Read(m_parsed);
    SetStatus(m_title.empty() ?
        L"Write, paste or import lyrics, then select each line and capture timestamps." :
        (parsedLyrics.empty() ? TrackLookupStatus(m_manager) :
            LyricsReadyStatus(parsedLyrics)));
    activateEditor();
}

LRESULT CALLBACK BeatDropLyricsEditor::WindowProc(HWND hwnd, UINT message,
    WPARAM wParam, LPARAM lParam)
{
    BeatDropLyricsEditor* self = reinterpret_cast<BeatDropLyricsEditor*>(
        GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = reinterpret_cast<BeatDropLyricsEditor*>(
            reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self)
            self->m_hwnd = hwnd;
    }
    return self ? self->HandleMessage(message, wParam, lParam) :
        DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT CALLBACK BeatDropLyricsEditor::ParsedEditProc(HWND hwnd, UINT message,
    WPARAM wParam, LPARAM lParam)
{
    BeatDropLyricsEditor* self = reinterpret_cast<BeatDropLyricsEditor*>(
        GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    const WNDPROC oldProc = self && hwnd == self->m_input ?
        self->m_oldInputProc : (self ? self->m_oldParsedProc : nullptr);
    if (!self || !oldProc)
        return DefWindowProcW(hwnd, message, wParam, lParam);

    const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    const bool parsedPane = hwnd == self->m_parsed;
    // WM_KEYDOWN starts timestamp capture, but Windows then emits WM_CHAR for
    // that same physical Space key.  Do not let it overwrite the next line
    // that capture just selected.
    if (parsedPane && message == WM_CHAR && wParam == L' ' && !control && !alt)
        return 0;
    if (message == WM_KEYDOWN)
    {
        if (control && (wParam == 'Z' || wParam == 'z'))
        {
            self->Undo();
            return 0;
        }
        if (control && (wParam == 'Y' || wParam == 'y'))
        {
            self->Redo();
            return 0;
        }
        if (parsedPane && wParam == VK_DELETE && !control)
        {
            self->ResetSelectedTimestamp();
            return 0;
        }
        if (parsedPane && wParam == VK_SPACE && !control && !alt)
        {
            self->CaptureAndAdvance();
            return 0;
        }
        if (!control && !alt && (wParam == VK_BACK || wParam == VK_RETURN ||
            (wParam >= 0x20 && wParam <= 0x7e)))
            self->PushUndo();
    }
    else if (message == WM_PASTE || message == WM_CUT || message == WM_CLEAR)
        self->PushUndo();

    const LRESULT result = CallWindowProcW(oldProc, hwnd,
        message, wParam, lParam);
    // Rich Edit does not reliably bubble EN_CHANGE on all supported Windows
    // versions.  Apply after the control accepts a user content edit instead.
    if (parsedPane && !self->m_writingText &&
        (message == WM_CHAR || message == WM_PASTE || message == WM_CUT ||
            message == WM_CLEAR || message == WM_UNDO))
        self->ApplyParsedToRenderer();
    if (message == WM_LBUTTONUP || message == WM_KEYUP)
        self->HandleEditorSelection();
    return result;
}

LRESULT BeatDropLyricsEditor::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
    {
        const wchar_t* richEditClass = RichEditClass();
        const auto menuId = [](int id) {
            return reinterpret_cast<HMENU>(static_cast<INT_PTR>(id));
        };
        const DWORD editStyle = WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE |
            ES_AUTOVSCROLL | ES_WANTRETURN;
        m_input = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", editStyle,
            0, 0, 1, 1, m_hwnd, menuId(ID_INPUT), nullptr, nullptr);
        m_parsed = CreateWindowExW(WS_EX_CLIENTEDGE, richEditClass, L"", editStyle,
            0, 0, 1, 1, m_hwnd, menuId(ID_PARSED), nullptr, nullptr);
        SetWindowLongPtrW(m_parsed, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        m_oldParsedProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(m_parsed,
            GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(ParsedEditProc)));
        SetWindowLongPtrW(m_input, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        m_oldInputProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(m_input,
            GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(ParsedEditProc)));

        const DWORD buttonStyle = WS_CHILD | WS_VISIBLE | BS_OWNERDRAW;
        const auto button = [&](const wchar_t* caption, int id) {
            return CreateWindowW(L"BUTTON", caption, buttonStyle, 0, 0, 1, 1,
                m_hwnd, menuId(id), nullptr, nullptr);
        };
        button(L"Parse text", ID_PARSE);
        button(L"Import LRC", ID_IMPORT);
        button(L"Delete line", ID_DELETE);
        button(L"Insert silence", ID_INSERT);
        button(L"Reset editor", ID_RESET);
        button(L"Undo", ID_UNDO);
        button(L"Redo", ID_REDO);
        button(L"Seek to line", ID_SEEK);
        button(L"Upload to LRCLIB", ID_UPLOAD);
        button(L"Clear lyrics cache", ID_CLEAR_CACHE);
        button(L"Capture timestamp", ID_CAPTURE);
        button(L"-30s", ID_MINUS30);
        button(L"-10s", ID_MINUS10);
        button(L"-5s", ID_MINUS5);
        button(L"+5s", ID_PLUS5);
        button(L"+10s", ID_PLUS10);
        button(L"+30s", ID_PLUS30);
        button(L"", ID_UP);
        button(L"", ID_DOWN);
        button(L"Save local LRC", ID_SAVE);
        button(L"Close", ID_CLOSE);
        CreateWindowW(L"STATIC", L"Input", WS_CHILD | WS_VISIBLE, 0, 0, 1, 1,
            m_hwnd, menuId(ID_INPUT_LABEL), nullptr, nullptr);
        CreateWindowW(L"STATIC", L"Parsed Text",
            WS_CHILD | WS_VISIBLE, 0, 0, 1, 1, m_hwnd, menuId(ID_PARSED_LABEL), nullptr, nullptr);
        HWND autoApply = CreateWindowW(L"BUTTON", L"Auto-apply to renderer",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 0, 0, 1, 1,
            m_hwnd, menuId(ID_AUTO_APPLY), nullptr, nullptr);
        SendMessageW(autoApply, BM_SETCHECK, BST_CHECKED, 0);
        m_status = CreateWindowW(L"STATIC", L"",
            WS_CHILD | WS_VISIBLE | SS_CENTER | SS_ENDELLIPSIS,
            0, 0, 1, 1, m_hwnd, menuId(ID_STATUS), nullptr, nullptr);

        for (HWND control : {m_input, m_parsed, GetDlgItem(m_hwnd, ID_INPUT_LABEL),
            GetDlgItem(m_hwnd, ID_PARSED_LABEL), autoApply, m_status})
            SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(EditorFont()), TRUE);
        SendMessageW(m_parsed, EM_SETBKGNDCOLOR, 0, RGB(43, 43, 49));
        const std::wstring source = NormalizeInputText(
            m_manager ? m_manager->CurrentLrc() : std::wstring());
        m_lastLoadedLrc = source;
        Write(m_input, source);
        Write(m_parsed, BuildParsedText(source));
        m_lastAppliedParsed = Read(m_parsed);
        FormatParsedText();
        UpdateHistoryButtons();
        SetWindowTextW(m_hwnd, (L"BeatDrop Lyrics Editor - " + m_artist + L" - " + m_title).c_str());
        m_lastManagerStatus = m_manager ? m_manager->Status() : std::wstring();
        const std::wstring parsedLyrics = Read(m_parsed);
        SetStatus(m_title.empty() ?
            L"Write, paste or import lyrics, then select each line and capture timestamps." :
            (parsedLyrics.empty() ? TrackLookupStatus(m_manager) :
                LyricsReadyStatus(parsedLyrics)));
        SetTimer(m_hwnd, STATUS_TIMER, 500, nullptr);
        ResizeControls();
        return 0;
    }
    case WM_SIZE:
        ResizeControls();
        return 0;
    case WM_GETMINMAXINFO:
    {
        MINMAXINFO* info = reinterpret_cast<MINMAXINFO*>(lParam);
        info->ptMinTrackSize.x = 1020;
        info->ptMinTrackSize.y = 580;
        return 0;
    }
    case WM_TIMER:
        if (m_manager)
        {
            const std::wstring currentArtist = songtitlegetter.currentArtist;
            const std::wstring currentTitle = songtitlegetter.currentTitle;
            if (currentArtist != m_artist || currentTitle != m_title)
            {
                // The editor owns a document for exactly one track.  Switch
                // identity immediately so stale lyrics can never be saved to
                // the newly playing artist/title while the lookup is pending.
                m_artist = currentArtist;
                m_title = currentTitle;
                m_lastLoadedLrc.clear();
                m_lastManagerStatus.clear();
                Write(m_input, std::wstring());
                Write(m_parsed, std::wstring());
                m_lastAppliedParsed.clear();
                m_undo.clear();
                m_redo.clear();
                FormatParsedText();
                UpdateHistoryButtons();

                const std::wstring displayName = m_artist.empty() && m_title.empty() ?
                    L"No active track" : (m_artist.empty() ? m_title :
                        (m_title.empty() ? m_artist : m_artist + L" - " + m_title));
                SetWindowTextW(m_hwnd, (L"BeatDrop Lyrics Editor - " + displayName).c_str());
                if (!m_title.empty())
                {
                    m_manager->UpdateTrack(m_artist, m_title, songtitlegetter.currentAlbum,
                        songtitlegetter.GetDurationMilliseconds() / 1000.0);
                    m_manager->Refresh();
                    SetStatus(L"Looking up lyrics for the new track...");
                }
                else
                {
                    m_manager->UpdateTrack(std::wstring(), std::wstring(), std::wstring(), 0.0);
                    SetStatus(L"Write, paste or import lyrics, then select each line and capture timestamps.");
                }
            }

            const std::wstring managerStatus = m_manager->Status();
            const std::wstring fetched = NormalizeInputText(m_manager->CurrentLrc());
            if (!fetched.empty() && fetched != m_lastLoadedLrc &&
                Read(m_input) == m_lastLoadedLrc &&
                Read(m_parsed) == BuildParsedText(m_lastLoadedLrc))
            {
                m_lastLoadedLrc = fetched;
                Write(m_input, fetched);
                Write(m_parsed, BuildParsedText(fetched));
                m_lastAppliedParsed = Read(m_parsed);
                FormatParsedText();
                SetStatus(LyricsReadyStatus(Read(m_parsed)));
            }
            else if (fetched.empty() && managerStatus == L"No lyrics found" &&
                managerStatus != m_lastManagerStatus)
            {
                SetStatus(L"No lyrics found for this track. Import or paste lyrics to synchronize them.");
            }
            m_lastManagerStatus = managerStatus;

            // Covers IME/input-method edits and Rich Edit notification gaps
            // that exist on older Windows controls.
            if (AutoApplyEnabled() && Read(m_parsed) != m_lastAppliedParsed)
                ApplyParsedToRenderer();
        }
        UpdateUploadStatus();
        return 0;
    case WM_ERASEBKGND:
    {
        RECT bounds = {};
        GetClientRect(m_hwnd, &bounds);
        FillRect(reinterpret_cast<HDC>(wParam), &bounds, WindowBrush());
        return 1;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, RGB(232, 232, 238));
        SetBkColor(dc, RGB(30, 30, 34));
        return reinterpret_cast<LRESULT>(WindowBrush());
    }
    case WM_CTLCOLOREDIT:
    {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, RGB(232, 232, 238));
        SetBkColor(dc, RGB(43, 43, 49));
        return reinterpret_cast<LRESULT>(PaneBrush());
    }
    case WM_DRAWITEM:
    {
        DRAWITEMSTRUCT* item = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (!item)
            return 0;
        const bool primary = item->CtlID == ID_SAVE;
        const bool pressed = (item->itemState & ODS_SELECTED) != 0;
        const bool disabled = (item->itemState & ODS_DISABLED) != 0;
        const COLORREF fillColor = disabled ? RGB(48, 48, 53) : primary ?
            (pressed ? RGB(105, 44, 196) : RGB(133, 57, 226)) :
            (pressed ? RGB(72, 72, 80) : RGB(57, 57, 64));
        HBRUSH fill = CreateSolidBrush(fillColor);
        FillRect(item->hDC, &item->rcItem, WindowBrush());
        HGDIOBJ oldBrush = SelectObject(item->hDC, fill);
        RoundRect(item->hDC, item->rcItem.left, item->rcItem.top,
            item->rcItem.right, item->rcItem.bottom, 14, 14);
        SelectObject(item->hDC, oldBrush);
        DeleteObject(fill);
        SetBkMode(item->hDC, TRANSPARENT);
        SetTextColor(item->hDC, disabled ? RGB(125, 125, 132) : RGB(246, 246, 250));
        wchar_t caption[80] = {};
        GetWindowTextW(item->hwndItem, caption, static_cast<int>(_countof(caption)));
        if (item->CtlID == ID_UNDO || item->CtlID == ID_REDO)
        {
            DrawHistoryIcon(item->hDC, item->rcItem, item->CtlID == ID_REDO, !disabled);
            RECT label = item->rcItem;
            label.left += 32;
            SelectObject(item->hDC, StrongEditorFont());
            DrawTextW(item->hDC, caption, -1, &label, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
        else if (item->CtlID == ID_UP || item->CtlID == ID_DOWN)
        {
            DrawReorderArrow(item->hDC, item->rcItem, item->CtlID == ID_UP, !disabled);
        }
        else
        {
            SelectObject(item->hDC, StrongEditorFont());
            DrawTextW(item->hDC, caption, -1, &item->rcItem,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        return 1;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == ID_PARSED && HIWORD(wParam) == EN_CHANGE &&
            !m_writingText && GetFocus() == m_parsed)
        {
            ApplyParsedToRenderer();
            return 0;
        }
        if (LOWORD(wParam) == ID_AUTO_APPLY && HIWORD(wParam) == BN_CLICKED)
        {
            if (AutoApplyEnabled())
            {
                ApplyParsedToRenderer(true);
                SetStatus(L"Auto-apply to renderer is enabled.");
            }
            else
                SetStatus(L"Auto-apply to renderer is disabled.");
            return 0;
        }
        switch (LOWORD(wParam))
        {
        case ID_PARSE: ParseText(); break;
        case ID_IMPORT: Import(); break;
        case ID_DELETE: DeleteSelectedLine(); break;
        case ID_INSERT: InsertSilence(); break;
        case ID_UNDO: Undo(); break;
        case ID_REDO: Redo(); break;
        case ID_SEEK: SeekToLine(); break;
        case ID_RESET: Reset(); break;
        case ID_UPLOAD: Upload(); break;
        case ID_CLEAR_CACHE: ClearCache(); break;
        case ID_CAPTURE: CaptureTimestamp(); break;
        case ID_MINUS30: songtitlegetter.SeekRelative(-30.0); break;
        case ID_MINUS10: songtitlegetter.SeekRelative(-10.0); break;
        case ID_MINUS5: songtitlegetter.SeekRelative(-5.0); break;
        case ID_PLUS5: songtitlegetter.SeekRelative(5.0); break;
        case ID_PLUS10: songtitlegetter.SeekRelative(10.0); break;
        case ID_PLUS30: songtitlegetter.SeekRelative(30.0); break;
        case ID_UP: MoveSelectedLine(-1); break;
        case ID_DOWN: MoveSelectedLine(1); break;
        case ID_SAVE: Save(); break;
        case ID_CLOSE: DestroyWindow(m_hwnd); break;
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(m_hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(m_hwnd, STATUS_TIMER);
        if (m_parsed && m_oldParsedProc)
            SetWindowLongPtrW(m_parsed, GWLP_WNDPROC,
                reinterpret_cast<LONG_PTR>(m_oldParsedProc));
        m_oldParsedProc = nullptr;
        m_hwnd = m_input = m_parsed = m_status = nullptr;
        m_lastUploadPhase = -1;
        return 0;
    }
    return DefWindowProcW(m_hwnd, message, wParam, lParam);
}

void BeatDropLyricsEditor::ResizeControls()
{
    if (!m_hwnd)
        return;
    RECT client = {};
    GetClientRect(m_hwnd, &client);
    const int width = client.right;
    const int height = client.bottom;
    // Keep the roomy, stable two-pane layout from the original editor.  The
    // controls have dedicated rows, so labels and buttons never overlap when
    // the user changes DPI or resizes the window.
    const int paneY = 74;
    const int bottomY = (std::max)(paneY + 110, height - 44);
    const int half = (std::max)(260, (width - 24) / 2);
    const int parsedX = 16 + half;
    const int parsedWidth = (std::max)(0, width - half - 52);
    const int autoApplyWidth = 190;
    const int parsedLabelWidth = (std::max)(80, parsedWidth - autoApplyWidth);
    MoveWindow(GetDlgItem(m_hwnd, ID_INPUT_LABEL), 8, 52, half - 8, 18, TRUE);
    MoveWindow(GetDlgItem(m_hwnd, ID_PARSED_LABEL), parsedX, 52, parsedLabelWidth, 18, TRUE);
    MoveWindow(GetDlgItem(m_hwnd, ID_AUTO_APPLY), parsedX + parsedLabelWidth, 49,
        autoApplyWidth, 22, TRUE);
    MoveWindow(m_input, 8, paneY, half - 4, bottomY - paneY - 4, TRUE);
    MoveWindow(m_parsed, parsedX, paneY, parsedWidth, bottomY - paneY - 4, TRUE);

    const int arrowX = width - 36;
    MoveWindow(GetDlgItem(m_hwnd, ID_UP), arrowX, paneY + 8, 28, 32, TRUE);
    MoveWindow(GetDlgItem(m_hwnd, ID_DOWN), arrowX, paneY + 48, 28, 32, TRUE);
    MakePill(GetDlgItem(m_hwnd, ID_UP), 28);
    MakePill(GetDlgItem(m_hwnd, ID_DOWN), 28);

    int x = 8;
    const auto topButton = [&](int id, int buttonWidth) {
        MoveWindow(GetDlgItem(m_hwnd, id), x, 8, buttonWidth, 32, TRUE);
        MakePill(GetDlgItem(m_hwnd, id), buttonWidth);
        x += buttonWidth + 5;
    };
    topButton(ID_PARSE, 100);
    topButton(ID_IMPORT, 100);
    topButton(ID_DELETE, 100);
    topButton(ID_INSERT, 110);
    topButton(ID_RESET, 105);
    topButton(ID_UNDO, 90);
    topButton(ID_REDO, 90);
    topButton(ID_SEEK, 110);
    topButton(ID_UPLOAD, 140);

    x = 8;
    const auto bottomButton = [&](int id, int buttonWidth) {
        MoveWindow(GetDlgItem(m_hwnd, id), x, bottomY + 4, buttonWidth, 32, TRUE);
        MakePill(GetDlgItem(m_hwnd, id), buttonWidth);
        x += buttonWidth + 4;
    };
    bottomButton(ID_CAPTURE, 150);
    bottomButton(ID_MINUS30, 48);
    bottomButton(ID_MINUS10, 48);
    bottomButton(ID_MINUS5, 48);
    bottomButton(ID_PLUS5, 48);
    bottomButton(ID_PLUS10, 52);
    bottomButton(ID_PLUS30, 52);
    bottomButton(ID_CLEAR_CACHE, 140);
    const int closeWidth = 84;
    const int saveWidth = 130;
    const int closeX = width - 8 - closeWidth;
    const int saveX = closeX - 8 - saveWidth;
    const int statusX = x + 8;
    const int statusWidth = (std::max)(0, saveX - statusX - 8);
    MoveWindow(m_status, statusX, bottomY + 8, statusWidth, 24, TRUE);
    MoveWindow(GetDlgItem(m_hwnd, ID_SAVE), saveX, bottomY + 4, 130, 32, TRUE);
    MakePill(GetDlgItem(m_hwnd, ID_SAVE), saveWidth);
    MoveWindow(GetDlgItem(m_hwnd, ID_CLOSE), closeX, bottomY + 4, closeWidth, 32, TRUE);
    MakePill(GetDlgItem(m_hwnd, ID_CLOSE), closeWidth);
    // Owner-drawn controls move while retaining a rounded window region.
    // Redrawing their old and new bounds prevents stale rounded fragments
    // from remaining after a live resize.
    RedrawWindow(m_hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

std::wstring BeatDropLyricsEditor::Read(HWND control) const
{
    if (!control)
        return std::wstring();
    const int length = GetWindowTextLengthW(control);
    std::wstring value(static_cast<size_t>(length) + 1, L'\0');
    GetWindowTextW(control, &value[0], length + 1);
    value.resize(static_cast<size_t>(length));
    return value;
}

void BeatDropLyricsEditor::Write(HWND control, const std::wstring& text)
{
    if (control)
    {
        const bool wasWritingText = m_writingText;
        m_writingText = true;
        SetWindowTextW(control, text.c_str());
        m_writingText = wasWritingText;
    }
}

void BeatDropLyricsEditor::SetStatus(const std::wstring& text)
{
    if (m_status && !IsUploadActive(m_lastUploadPhase))
        SetWindowTextW(m_status, text.c_str());
}

bool BeatDropLyricsEditor::AutoApplyEnabled() const
{
    return m_hwnd && IsDlgButtonChecked(m_hwnd, ID_AUTO_APPLY) == BST_CHECKED;
}

void BeatDropLyricsEditor::ApplyParsedToRenderer(bool force)
{
    if (!m_manager || !m_parsed || !AutoApplyEnabled())
        return;
    const std::wstring text = Read(m_parsed);
    if (force || text != m_lastAppliedParsed)
    {
        m_manager->SetCurrentLrc(text);
        m_lastAppliedParsed = text;
    }
}

void BeatDropLyricsEditor::PushUndo()
{
    if (!m_input || !m_parsed || m_applyingHistory)
        return;
    const HistoryState snapshot = {Read(m_input), Read(m_parsed)};
    if (!m_undo.empty() && m_undo.back().input == snapshot.input &&
        m_undo.back().parsed == snapshot.parsed)
        return;
    m_undo.push_back(snapshot);
    if (m_undo.size() > 100)
        m_undo.erase(m_undo.begin());
    m_redo.clear();
    UpdateHistoryButtons();
}

void BeatDropLyricsEditor::UpdateHistoryButtons()
{
    if (!m_hwnd)
        return;
    EnableWindow(GetDlgItem(m_hwnd, ID_UNDO), !m_undo.empty());
    EnableWindow(GetDlgItem(m_hwnd, ID_REDO), !m_redo.empty());
    InvalidateRect(GetDlgItem(m_hwnd, ID_UNDO), nullptr, TRUE);
    InvalidateRect(GetDlgItem(m_hwnd, ID_REDO), nullptr, TRUE);
}

void BeatDropLyricsEditor::ParseText()
{
    const std::wstring source = NormalizeInputText(Read(m_input));
    PushUndo();
    Write(m_input, source);
    Write(m_parsed, BuildParsedText(source));
    FormatParsedText();
    ApplyParsedToRenderer();
    if (BeatDropLrc::Trim(source).empty())
        SetStatus(L"Lyrics are empty. Write, paste or import lyrics to begin.");
    else
        SetStatus(BeatDropLrc::Parse(source).empty() ?
            L"Plain lyrics ready. Select each line and capture timestamps to synchronize them." :
            L"Timed lyrics parsed into the editable pane.");
}

void BeatDropLyricsEditor::Save()
{
    if (!m_manager)
        return;
    const std::wstring lrc = Read(m_parsed);
    bool hasEditableHeader = false;
    const std::wstring document = DocumentForSave(Read(m_input), lrc, hasEditableHeader);
    const std::wstring path = m_manager->SaveCurrentLrc(document, hasEditableHeader);
    m_lastLoadedLrc = document;
    m_lastAppliedParsed = lrc;
    if (path.empty())
        SetStatus(L"Saved in memory; start a track before saving a local LRC file.");
    else if (BeatDropLrc::Parse(lrc).empty())
        SetStatus(L"Saved, but no valid timestamps were found.");
    else
        SetStatus(L"Saved local LRC: " + path);
}

void BeatDropLyricsEditor::ClearCache()
{
    if (!m_manager)
        return;

    const int confirmation = MessageBoxW(m_hwnd,
        L"Delete every local .lrc file in BeatDrop's lyrics cache?\n\n"
        L"This cannot be undone. The lyrics currently loaded in memory will remain available until the track changes.",
        L"Clear lyrics cache", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
    if (confirmation != IDYES)
    {
        SetStatus(L"Keeping the local lyrics cache.");
        return;
    }

    const int deleted = m_manager->ClearLocalCache();
    if (deleted == 0)
        SetStatus(L"No local LRC files were found in the lyrics cache.");
    else
        SetStatus(L"Cleared " + std::to_wstring(deleted) +
            (deleted == 1 ? L" local LRC file." : L" local LRC files."));
}

void BeatDropLyricsEditor::Upload()
{
    // A click on a stale Cancel caption must never start another upload.
    if (uploadJob.data && (IsUploadActive(m_lastUploadPhase) ||
        IsUploadActive(CurrentUploadPhase(uploadJob.data))))
    {
        InterlockedCompareExchange(&uploadJob.data->phase, CancelRequested, Preparing);
        UpdateUploadStatus();
        return;
    }
    if (!m_parsed)
        return;

    const std::wstring editorLyrics = Read(m_parsed);
    const std::wstring plainLyrics = PlainLyrics(editorLyrics);
    const std::wstring syncedLyrics = SynchronizedLyrics(editorLyrics);
    const bool hasPlainLyrics = !BeatDropLrc::Trim(plainLyrics).empty();
    const bool hasSyncedLyrics = !BeatDropLrc::Parse(syncedLyrics).empty();
    if (!hasPlainLyrics && !hasSyncedLyrics)
    {
        SetStatus(L"Add lyric text before publishing to LRCLIB.");
        return;
    }
    const std::wstring sourceLyrics = Read(m_input);
    const std::wstring headerArtist = LrcMetadataValue(sourceLyrics, L"ar");
    const std::wstring headerTitle = LrcMetadataValue(sourceLyrics, L"ti");
    const std::wstring headerAlbum = LrcMetadataValue(sourceLyrics, L"al");
    const std::wstring artist = headerArtist.empty() ? m_artist : headerArtist;
    const std::wstring title = headerTitle.empty() ? m_title : headerTitle;
    const std::wstring album = headerAlbum.empty() ?
        songtitlegetter.currentAlbum : headerAlbum;
    if (artist.empty() || title.empty())
    {
        SetStatus(L"Artist and title are required. Add [ar:] and [ti:] tags, "
            L"or make sure the current track provides them.");
        return;
    }

    double durationSeconds = 0.0;
    const std::wstring headerDuration = LrcMetadataValue(sourceLyrics, L"length");
    const std::wstring headerDurationFallback = headerDuration.empty() ?
        LrcMetadataValue(sourceLyrics, L"duration") : std::wstring();
    if (!ParseDurationValue(headerDuration.empty() ? headerDurationFallback : headerDuration,
        durationSeconds))
    {
        const int64_t durationMilliseconds = songtitlegetter.GetDurationMilliseconds();
        durationSeconds = durationMilliseconds > 0 ?
            durationMilliseconds / 1000.0 : 0.0;
    }

    std::wstring publicationType;
    if (hasSyncedLyrics && hasPlainLyrics)
        publicationType = L"plain lyrics and the timestamped lines as synchronized lyrics";
    else if (hasSyncedLyrics)
        publicationType = L"synchronized lyrics";
    else
        publicationType = L"plain, unsynchronized lyrics only";

    std::wstring durationLabel = durationSeconds > 0.0 ?
        std::to_wstring(durationSeconds) + L" seconds" : L"unavailable (0 seconds)";
    const std::wstring confirmationMessage =
        L"This will publish the artist, title, album, duration, and " +
        publicationType + L" to the public LRCLIB service. Untimestamped lines "
        L"will be included in the plain lyrics; only timestamped lines will be "
        L"included in synchronized lyrics. LRCLIB also requires a proof-of-work "
        L"calculation before publishing.\n\nTrack: " + title + L"\nArtist: " +
        artist + L"\nAlbum: " + (album.empty() ? L"(not provided)" : album) +
        L"\nDuration: " + durationLabel + L"\n\nContinue?";
    const int confirmation = MessageBoxW(m_hwnd, confirmationMessage.c_str(),
        L"Publish lyrics to LRCLIB", MB_YESNO | MB_ICONINFORMATION | MB_DEFBUTTON2);
    if (confirmation != IDYES)
        return;

    const std::wstring successMessage = L"Lyrics uploaded to LRCLIB.\n\nTrack: " +
        title + L"\nArtist: " + artist;
    const std::string plainUtf8 = BeatDropLyricsManager::Utf8(plainLyrics);
    const std::string syncedUtf8 = BeatDropLyricsManager::Utf8(syncedLyrics);
    const std::string plainJson = BeatDropLrc::Trim(plainLyrics).empty() ?
        std::string("null") : std::string("\"") + JsonEscape(plainUtf8) + "\"";
    const std::string syncedJson = BeatDropLrc::Trim(syncedLyrics).empty() ?
        std::string("null") : std::string("\"") + JsonEscape(syncedUtf8) + "\"";
    const std::string payload =
        "{\"trackName\":\"" + JsonEscape(BeatDropLyricsManager::Utf8(title)) +
        "\",\"artistName\":\"" + JsonEscape(BeatDropLyricsManager::Utf8(artist)) +
        "\",\"albumName\":\"" + JsonEscape(BeatDropLyricsManager::Utf8(album)) +
        "\",\"duration\":" + std::to_string(durationSeconds) +
        ",\"plainLyrics\":" + plainJson +
        ",\"syncedLyrics\":" + syncedJson + "}";

    if (!BeginUpload(payload, successMessage))
    {
        SetStatus(L"Could not start the background lyrics upload. Check available memory and executable access.");
        return;
    }
    m_lastUploadPhase = -1;
    UpdateUploadStatus();
}

// This entry point runs before DirectX, audio, media sessions or visualizer
// threads are started. The helper owns a copy of the confirmed publication.
int RunBeatDropLyricsUploadHelper(const char* commandLine)
{
    const std::string command = commandLine ? commandLine : "";
    const std::string prefix = "--beatdrop-lyrics-upload ";
    if (command.compare(0, prefix.size(), prefix) != 0)
        return -1;
    const std::string id = command.substr(prefix.size());
    if (id.empty() || id.find_first_not_of("0123456789") != std::string::npos)
        return 1;
    HANDLE mapping = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(std::strtoull(id.c_str(), nullptr, 10)));
    if (!mapping)
        return 1;
    workerUpload = static_cast<SharedUpload*>(MapViewOfFile(mapping,
        FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedUpload)));
    if (!workerUpload)
    {
        CloseHandle(mapping);
        return 1;
    }
    // Always release our handles, including when proof-of-work or HTTP fails.
    struct Cleanup
    {
        HANDLE mapping;
        ~Cleanup() { UnmapViewOfFile(workerUpload); workerUpload = nullptr; CloseHandle(mapping); }
    } cleanup{mapping};
    workerUpload->payload[_countof(workerUpload->payload) - 1] = '\0';
    workerUpload->successMessage[_countof(workerUpload->successMessage) - 1] = L'\0';
    try
    {
        const std::string payload = workerUpload->payload;
        if (CurrentUploadPhase(workerUpload) == CancelRequested)
        {
            PostUploadResult(false, L"Lyrics upload cancelled.");
            return 0;
        }
        DWORD status = 0;
        std::string challenge;
        if (!PostLrclib(L"/api/request-challenge", "{}", L"", status, challenge) ||
            status < 200 || status >= 300)
        {
            PostUploadResult(false,
                L"Could not request an LRCLIB publishing challenge.");
            return 1;
        }
        const std::string prefix = JsonStringValue(challenge, "prefix");
        const std::string target = JsonStringValue(challenge, "target");
        if (prefix.empty() || target.empty())
        {
            PostUploadResult(false,
                L"LRCLIB returned an invalid publishing challenge.");
            return 1;
        }
        const std::string nonce = SolveChallenge(prefix, target);
        if (nonce.empty())
        {
            PostUploadResult(false,
                L"Could not solve the LRCLIB proof-of-work challenge.");
            return 1;
        }

        const std::wstring token = L"X-Publish-Token: " +
            BeatDropLyricsManager::Wide(prefix) + L":" +
            BeatDropLyricsManager::Wide(nonce) + L"\r\n";
        // This is not a batch, but leaving a short gap between the challenge
        // and publish calls follows LRCLIB's client-throttling guidance.
        Sleep(250);
        if (InterlockedCompareExchange(&workerUpload->phase, Publishing, Preparing) != Preparing)
        {
            PostUploadResult(false, L"Lyrics upload cancelled.");
            return 0;
        }
        status = 0;
        std::string response;
        if (!PostLrclib(L"/api/publish", payload, token, status, response) ||
            status < 200 || status >= 300)
        {
            PostUploadResult(false,
                status ? L"LRCLIB rejected the upload (HTTP " + std::to_wstring(status) + L")." :
                L"No confirmation was received from LRCLIB. The upload may have been accepted. "
                L"Check LRCLIB before trying again.");
            return 1;
        }
        PostUploadResult(true, workerUpload->successMessage,
            L"Lyrics uploaded to LRCLIB");
        return 0;
    }
    catch (...)
    {
        PostUploadResult(false, L"The lyrics upload stopped unexpectedly. If publishing had started, "
            L"check LRCLIB before trying again.");
        return 1;
    }
}

void BeatDropLyricsEditor::UpdateUploadStatus()
{
    const HWND button = m_hwnd ? GetDlgItem(m_hwnd, ID_UPLOAD) : nullptr;
    if (!button || !m_status || !uploadJob.data)
        return;

    LONG phase = CurrentUploadPhase(uploadJob.data);
    if (IsUploadActive(phase) && WaitForSingleObject(uploadJob.process, 0) == WAIT_OBJECT_0)
    {
        // The helper may have published its final result before exiting.
        phase = CurrentUploadPhase(uploadJob.data);
        if (IsUploadActive(phase))
        {
            wcscpy_s(uploadJob.data->statusMessage,
                L"The upload process stopped. Check LRCLIB before trying again.");
            InterlockedExchange(&uploadJob.data->phase, UploadFailed);
            phase = UploadFailed;
        }
    }
    if (phase == m_lastUploadPhase)
        return;

    m_lastUploadPhase = phase;
    const wchar_t* caption = phase == Preparing ? L"Cancel upload" :
        phase == CancelRequested ? L"Cancelling..." :
        phase == Publishing ? L"Publishing..." : L"Upload to LRCLIB";
    SetWindowTextW(button, caption);
    EnableWindow(button, phase != Publishing && phase != CancelRequested);
    InvalidateRect(button, nullptr, TRUE);
    SetWindowTextW(m_status, phase == Preparing ? L"Preparing lyrics upload. You can cancel before publishing." :
        phase == CancelRequested ? L"Cancelling lyrics upload..." :
        phase == Publishing ? L"Publishing to LRCLIB. Waiting for confirmation..." :
        uploadJob.data->statusMessage);
}

void BeatDropLyricsEditor::Import()
{
    wchar_t path[32768] = {};
    OPENFILENAMEW dialog = {};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = m_hwnd;
    dialog.lpstrFilter = L"LRC lyrics\0*.lrc\0Text files\0*.txt\0All files\0*.*\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = static_cast<DWORD>(_countof(path));
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&dialog))
        return;
    const std::wstring text = NormalizeInputText(ReadUtf8OrAnsi(path));
    PushUndo();
    Write(m_input, text);
    Write(m_parsed, BuildParsedText(text));
    if (m_manager)
        m_manager->SetCurrentLrc(text);
    m_lastLoadedLrc = text;
    m_lastAppliedParsed = Read(m_parsed);
    FormatParsedText();
    SetStatus(BeatDropLrc::Parse(text).empty() ?
        L"Imported lyrics into the editor; add timestamps to render them." :
        L"Imported synchronized lyrics are now active in the renderer.");
}

int BeatDropLyricsEditor::SelectedLine() const
{
    if (!m_parsed)
        return -1;
    CHARRANGE selection = {};
    SendMessageW(m_parsed, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&selection));

    // EM_LINEFROMCHAR counts wrapped display rows in a Rich Edit control.
    // Lyrics are one logical row per newline, so derive that row from the
    // document itself; otherwise Space can capture/select the wrong lyric.
    const std::wstring document = Read(m_parsed);
    const size_t position = RichEditPositionToDocumentIndex(document, selection.cpMin);
    int line = 0;
    for (size_t index = 0; index < position; ++index)
        if (document[index] == L'\n')
            ++line;
    return line;
}

void BeatDropLyricsEditor::SelectLine(int line)
{
    if (!m_parsed || line < 0)
        return;
    const std::wstring document = Read(m_parsed);
    size_t start = 0;
    size_t end = 0;
    if (!LineRange(document, line, start, end))
        return;
    CHARRANGE selection = {
        DocumentIndexToRichEditPosition(document, start),
        DocumentIndexToRichEditPosition(document, end)
    };
    SendMessageW(m_parsed, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&selection));
    m_selectedLine = line;
}

void BeatDropLyricsEditor::CaptureTimestamp()
{
    const int line = SelectedLine();
    std::wstring document = Read(m_parsed);
    size_t start = 0;
    size_t end = 0;
    if (!LineRange(document, line, start, end))
        return;
    PushUndo();
    std::wstring row = document.substr(start, end - start);
    size_t timestampStart = 0;
    size_t timestampEnd = 0;
    double ignored = 0.0;
    const std::wstring timestamp = FormatTimestamp(songtitlegetter.GetPositionMilliseconds() / 1000.0);
    if (FirstTimestamp(row, timestampStart, timestampEnd, ignored))
        row.replace(timestampStart, timestampEnd - timestampStart + 1, timestamp);
    else
        row.insert(0, timestamp + L" ");
    document.replace(start, end - start, row);
    Write(m_parsed, document);
    FormatParsedText();
    ApplyParsedToRenderer();
    SelectLine(line + 1);
    SetFocus(m_parsed);
    SetStatus(L"Captured the current playback timestamp and selected the next line.");
}

void BeatDropLyricsEditor::CaptureAndAdvance()
{
    CaptureTimestamp();
}

void BeatDropLyricsEditor::ResetSelectedTimestamp()
{
    const int line = SelectedLine();
    std::wstring document = Read(m_parsed);
    size_t start = 0;
    size_t end = 0;
    if (!LineRange(document, line, start, end))
        return;
    std::wstring row = document.substr(start, end - start);
    size_t timestampStart = 0;
    size_t timestampEnd = 0;
    double ignored = 0.0;
    if (!FirstTimestamp(row, timestampStart, timestampEnd, ignored))
    {
        SetStatus(L"The selected line has no timestamp to remove.");
        return;
    }
    PushUndo();
    size_t removeEnd = timestampEnd + 1;
    if (removeEnd < row.size() && row[removeEnd] == L' ')
        ++removeEnd;
    row.erase(timestampStart, removeEnd - timestampStart);
    document.replace(start, end - start, row);
    Write(m_parsed, document);
    FormatParsedText();
    ApplyParsedToRenderer();
    SelectLine(line);
    SetStatus(L"Removed the selected timestamp.");
}

void BeatDropLyricsEditor::DeleteSelectedLine()
{
    const int line = SelectedLine();
    std::wstring document = Read(m_parsed);
    size_t start = 0;
    size_t end = 0;
    if (!LineRange(document, line, start, end))
        return;
    PushUndo();
    if (end < document.size() && document[end] == L'\r') ++end;
    if (end < document.size() && document[end] == L'\n') ++end;
    document.erase(start, end - start);
    Write(m_parsed, document);
    FormatParsedText();
    ApplyParsedToRenderer();
    SelectLine(line);
    SetStatus(L"Deleted the selected lyric line.");
}

void BeatDropLyricsEditor::InsertSilence()
{
    const int line = SelectedLine();
    std::wstring document = Read(m_parsed);
    size_t start = 0;
    size_t end = 0;
    if (!LineRange(document, line, start, end))
        return;
    const std::wstring row = document.substr(start, end - start);
    size_t timestampStart = 0;
    size_t timestampEnd = 0;
    double seconds = 0.0;
    if (!FirstTimestamp(row, timestampStart, timestampEnd, seconds))
    {
        SetStatus(L"Capture or select a timestamped line before inserting silence.");
        return;
    }
    PushUndo();
    document.insert(end, L"\r\n" + FormatTimestamp(seconds + 5.0));
    Write(m_parsed, document);
    FormatParsedText();
    ApplyParsedToRenderer();
    SelectLine(line + 1);
    SetStatus(L"Inserted a five-second silence marker.");
}

void BeatDropLyricsEditor::MoveSelectedLine(int direction)
{
    const int line = SelectedLine();
    if (!direction || line < 0)
        return;
    std::wstring document = Read(m_parsed);
    std::vector<std::wstring> rows;
    std::wistringstream stream(document);
    std::wstring row;
    while (std::getline(stream, row))
    {
        if (!row.empty() && row.back() == L'\r')
            row.pop_back();
        rows.push_back(row);
    }
    const int target = line + direction;
    if (target < 0 || target >= static_cast<int>(rows.size()))
        return;
    PushUndo();
    std::swap(rows[static_cast<size_t>(line)], rows[static_cast<size_t>(target)]);
    std::wostringstream result;
    for (size_t i = 0; i < rows.size(); ++i)
    {
        if (i) result << L"\r\n";
        result << rows[i];
    }
    Write(m_parsed, result.str());
    FormatParsedText();
    ApplyParsedToRenderer();
    SelectLine(target);
}

void BeatDropLyricsEditor::SeekToLine()
{
    const int line = SelectedLine();
    std::wstring document = Read(m_parsed);
    size_t start = 0;
    size_t end = 0;
    if (!LineRange(document, line, start, end))
        return;
    const std::wstring row = document.substr(start, end - start);
    size_t timestampStart = 0;
    size_t timestampEnd = 0;
    double seconds = 0.0;
    if (!FirstTimestamp(row, timestampStart, timestampEnd, seconds))
    {
        SetStatus(L"Select a valid timestamped lyric line first.");
        return;
    }
    SetStatus(songtitlegetter.SeekTo(seconds) ? L"Seeked to the selected lyric line." :
        L"The active player does not expose a seekable now-playing session.");
}

void BeatDropLyricsEditor::Undo()
{
    if (!m_input || !m_parsed || m_undo.empty())
        return;
    const HWND focus = GetFocus();
    m_applyingHistory = true;
    m_redo.push_back({Read(m_input), Read(m_parsed)});
    Write(m_input, m_undo.back().input);
    Write(m_parsed, m_undo.back().parsed);
    m_undo.pop_back();
    m_applyingHistory = false;
    FormatParsedText();
    ApplyParsedToRenderer();
    UpdateHistoryButtons();
    SetFocus(focus == m_input ? m_input : m_parsed);
}

void BeatDropLyricsEditor::Redo()
{
    if (!m_input || !m_parsed || m_redo.empty())
        return;
    const HWND focus = GetFocus();
    m_applyingHistory = true;
    m_undo.push_back({Read(m_input), Read(m_parsed)});
    Write(m_input, m_redo.back().input);
    Write(m_parsed, m_redo.back().parsed);
    m_redo.pop_back();
    m_applyingHistory = false;
    FormatParsedText();
    ApplyParsedToRenderer();
    UpdateHistoryButtons();
    SetFocus(focus == m_input ? m_input : m_parsed);
}

void BeatDropLyricsEditor::Reset()
{
    const std::wstring source = NormalizeInputText(
        m_manager ? m_manager->CurrentLrc() : std::wstring());
    Write(m_input, source);
    Write(m_parsed, BuildParsedText(source));
    m_lastLoadedLrc = source;
    m_lastAppliedParsed = Read(m_parsed);
    m_undo.clear();
    m_redo.clear();
    FormatParsedText();
    UpdateHistoryButtons();
    SetStatus(L"Reset the editor to the current local lyric cache.");
}

void BeatDropLyricsEditor::FormatParsedText()
{
    if (!m_parsed)
        return;
    CHARRANGE saved = {};
    SendMessageW(m_parsed, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&saved));
    const std::wstring text = Read(m_parsed);
    const CHARRANGE all = {0, static_cast<LONG>(text.size())};
    SendMessageW(m_parsed, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&all));
    CHARFORMAT2W normal = {};
    normal.cbSize = sizeof(normal);
    normal.dwMask = CFM_COLOR | CFM_BOLD;
    normal.dwEffects = 0;
    normal.crTextColor = RGB(232, 232, 238);
    SendMessageW(m_parsed, EM_SETCHARFORMAT, SCF_SELECTION,
        reinterpret_cast<LPARAM>(&normal));

    CHARFORMAT2W timestamp = {};
    timestamp.cbSize = sizeof(timestamp);
    timestamp.dwMask = CFM_COLOR | CFM_BOLD;
    timestamp.dwEffects = CFE_BOLD;
    timestamp.crTextColor = RGB(244, 156, 64);
    LONG richTextCursor = 0;
    for (size_t cursor = 0; cursor < text.size(); )
    {
        const size_t open = text.find(L'[', cursor);
        if (open == std::wstring::npos)
            break;
        const size_t close = text.find(L']', open + 1);
        if (close == std::wstring::npos)
            break;
        double seconds = 0.0;
        if (BeatDropLrc::ParseTimestamp(text.substr(open + 1, close - open - 1), seconds))
        {
            const std::wstring token = text.substr(open, close - open + 1);
            FINDTEXTEXW found = {};
            found.chrg.cpMin = richTextCursor;
            found.chrg.cpMax = -1;
            found.lpstrText = const_cast<wchar_t*>(token.c_str());
            if (SendMessageW(m_parsed, EM_FINDTEXTEXW, FR_DOWN,
                reinterpret_cast<LPARAM>(&found)) >= 0)
            {
                SendMessageW(m_parsed, EM_EXSETSEL, 0,
                    reinterpret_cast<LPARAM>(&found.chrgText));
                SendMessageW(m_parsed, EM_SETCHARFORMAT, SCF_SELECTION,
                    reinterpret_cast<LPARAM>(&timestamp));
                richTextCursor = found.chrgText.cpMax;
            }
        }
        cursor = close + 1;
    }
    SendMessageW(m_parsed, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&saved));
}

void BeatDropLyricsEditor::HandleEditorSelection()
{
    const int line = SelectedLine();
    if (line >= 0)
        m_selectedLine = line;
}
