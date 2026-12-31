#include "discord_presence.h"

#include <windows.h>
#include <winver.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <ctime>
#include <vector>

#pragma comment(lib, "version.lib")

namespace
{
    constexpr auto ApplicationId = "1581353012096667811";
    constexpr auto ApplicationName = "BeatDrop Music Visualizer";
    constexpr auto Website = "https://officialincubo.github.io/BeatDrop-Music-Visualizer/";
    constexpr auto Artwork = "https://officialincubo.github.io/BeatDrop-Music-Visualizer/assets/beatdrop-icon.png";
    using Clock = std::chrono::steady_clock;
    using namespace std::chrono_literals;

    enum class Opcode : DWORD { Handshake, Frame, Close, Ping, Pong };

    class Handle
    {
    public:
        explicit Handle(HANDLE value = nullptr) : value(value) {}
        ~Handle() { if (Valid()) CloseHandle(value); }
        Handle(const Handle&) = delete;
        Handle& operator=(const Handle&) = delete;
        bool Valid() const { return value && value != INVALID_HANDLE_VALUE; }
        HANDLE Get() const { return value; }

    private:
        HANDLE value;
    };

    HANDLE OpenPipe()
    {
        wchar_t name[] = LR"(\\.\pipe\discord-ipc-0)";
        for (wchar_t index = L'0'; index <= L'9'; ++index)
        {
            name[_countof(name) - 2] = index;
            HANDLE pipe = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
            if (pipe != INVALID_HANDLE_VALUE)
                return pipe;
        }
        return INVALID_HANDLE_VALUE;
    }

    class Connection
    {
    public:
        bool Valid() const { return pipe.Valid() && event.Valid(); }

        bool Send(Opcode opcode, std::string_view json) const
        {
            const std::array<DWORD, 2> header{static_cast<DWORD>(opcode), static_cast<DWORD>(json.size())};
            // Send one frame in one write so the peer can use byte or message mode.
            std::string buffer(reinterpret_cast<const char*>(header.data()), sizeof(header));
            buffer += json;
            return Transfer(buffer.data(), static_cast<DWORD>(buffer.size()), true);
        }

        bool Receive(std::string& json, Opcode& opcode, bool& available) const
        {
            std::array<DWORD, 2> header{};
            DWORD pending = 0;
            if (!PeekNamedPipe(pipe.Get(), nullptr, 0, nullptr, &pending, nullptr))
                return false;
            available = pending >= sizeof(header);
            if (!available)
                return true;
            if (!Transfer(header.data(), sizeof(header), false) || header[1] > 65536)
                return false;
            opcode = static_cast<Opcode>(header[0]);
            json.resize(header[1]);
            return json.empty() || Transfer(json.data(), header[1], false);
        }

    private:
        bool Transfer(void* buffer, DWORD bytes, bool write) const
        {
            const auto deadline = Clock::now() + 200ms;
            DWORD offset = 0;
            while (offset < bytes)
            {
                if (Clock::now() >= deadline)
                    return false;
                OVERLAPPED operation{};
                operation.hEvent = event.Get();
                ResetEvent(operation.hEvent);
                auto* data = static_cast<char*>(buffer) + offset;
                DWORD moved = 0;
                const BOOL done = write
                    ? WriteFile(pipe.Get(), data, bytes - offset, &moved, &operation)
                    : ReadFile(pipe.Get(), data, bytes - offset, &moved, &operation);
                if (!done)
                {
                    if (GetLastError() != ERROR_IO_PENDING)
                        return false;
                    const auto timeLeft = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
                    if (timeLeft.count() <= 0 ||
                        WaitForSingleObject(operation.hEvent, static_cast<DWORD>(timeLeft.count())) != WAIT_OBJECT_0)
                    {
                        CancelIoEx(pipe.Get(), &operation);
                        GetOverlappedResult(pipe.Get(), &operation, &moved, TRUE);
                        return false;
                    }
                    if (!GetOverlappedResult(pipe.Get(), &operation, &moved, FALSE))
                        return false;
                }
                if (!moved)
                    return false;
                offset += moved;
            }
            return true;
        }

        Handle pipe{OpenPipe()};
        Handle event{pipe.Valid() ? CreateEventW(nullptr, TRUE, FALSE, nullptr) : nullptr};
    };

    bool FieldIs(std::string_view json, std::string_view field, std::string_view value)
    {
        const auto key = json.find(field);
        if (key == json.npos)
            return false;
        const auto colon = json.find_first_not_of(" \t\r\n", key + field.size());
        if (colon == json.npos || json[colon] != ':')
            return false;
        const auto quote = json.find_first_not_of(" \t\r\n", colon + 1);
        return quote != json.npos && json[quote] == '"' &&
            json.substr(quote + 1, value.size()) == value &&
            quote + 1 + value.size() < json.size() && json[quote + 1 + value.size()] == '"';
    }

    std::wstring CleanText(std::wstring_view value)
    {
        const auto first = value.find_first_not_of(L" \t\r\n");
        if (first == value.npos)
            return {};
        const auto last = value.find_last_not_of(L" \t\r\n");
        std::wstring result(value.substr(first, last - first + 1));
        for (auto& ch : result)
            if (ch < 32)
                ch = L' ';
        return result;
    }

    std::string Utf8(std::wstring_view text)
    {
        if (text.empty())
            return {};
        const int chars = static_cast<int>(text.size());
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, text.data(), chars, nullptr, 0, nullptr, nullptr);
        std::string result(bytes, '\0');
        if (bytes)
            WideCharToMultiByte(CP_UTF8, 0, text.data(), chars, result.data(), bytes, nullptr, nullptr);
        return result;
    }

    std::string Shorten(std::string text, size_t limit)
    {
        if (text.size() <= limit)
            return text;
        size_t end = limit - 3;
        while (end && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80)
            --end;
        text.resize(end);
        return text + "\xe2\x80\xa6";
    }

    std::string Quote(std::string_view text)
    {
        std::string result = "\"";
        for (char ch : text)
        {
            if (ch == '"' || ch == '\\')
                result += '\\';
            result += ch;
        }
        return result + '"';
    }

    std::string ReadVersion()
    {
        wchar_t path[MAX_PATH]{};
        const DWORD length = GetModuleFileNameW(nullptr, path, _countof(path));
        if (!length || length == _countof(path))
            return {};
        const auto bytes = GetFileVersionInfoSizeW(path, nullptr);
        if (!bytes)
            return {};
        std::vector<char> resource(bytes);
        if (!GetFileVersionInfoW(path, 0, bytes, resource.data()))
            return {};
        void* value = nullptr;
        UINT size = 0;
        if (!VerQueryValueW(resource.data(), L"\\", &value, &size) || size < sizeof(VS_FIXEDFILEINFO))
            return {};
        const auto& version = *static_cast<const VS_FIXEDFILEINFO*>(value);
        const auto patch = HIWORD(version.dwProductVersionLS);
        const auto revision = LOWORD(version.dwProductVersionLS);
        std::string label = "v" + std::to_string(HIWORD(version.dwProductVersionMS)) + "." +
            std::to_string(LOWORD(version.dwProductVersionMS));
        if (patch || revision)
            label += "." + std::to_string(patch);
        if (revision)
            label += "." + std::to_string(revision);
        return label;
    }

    std::string Activity(std::wstring_view preset, bool locked, std::wstring_view artist,
        std::wstring_view title, int rating, int presets, const std::string& version, std::int64_t start)
    {
        constexpr std::string_view separator = " \xe2\x80\xa2 ";
        const std::string lock = locked ? " (locked)" : "";
        auto name = Utf8(CleanText(preset));
        if (name.empty())
            name = "No preset loaded";
        const auto details = Shorten(std::move(name), 128 - lock.size()) + lock;

        auto song = CleanText(artist);
        const auto songTitle = CleanText(title);
        if (!song.empty() && !songTitle.empty())
            song += L" - ";
        song += songTitle;

        const std::string ratingText = rating < 0 ? "Unrated" : std::to_string(rating) + "/5";
        std::string stats = "Rating: " + ratingText;
        stats += separator;
        stats += std::to_string(presets) + (presets == 1 ? " preset loaded" : " presets loaded");
        if (!version.empty())
        {
            stats += separator;
            stats += version;
        }
        std::string state = stats;
        if (!song.empty())
        {
            state = Shorten(Utf8(song), 128 - stats.size() - separator.size());
            state += separator;
            state += stats;
        }
        return "{\"type\":3,\"name\":" + Quote(ApplicationName) +
            ",\"details\":" + Quote(details) + ",\"details_url\":" + Quote(Website) +
            ",\"state\":" + Quote(state) + ",\"timestamps\":{\"start\":" + std::to_string(start) +
            "},\"assets\":{\"large_image\":" + Quote(Artwork) + ",\"large_url\":" + Quote(Website) +
            ",\"large_text\":" + Quote(ApplicationName) +
            "},\"buttons\":[{\"label\":\"Visit official BeatDrop website\",\"url\":" + Quote(Website) + "}]}";
    }

    std::string Command(std::string_view activity, unsigned nonce)
    {
        return "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(GetCurrentProcessId()) +
            ",\"activity\":" + std::string(activity) + "},\"nonce\":" + Quote(std::to_string(nonce)) + "}";
    }
}

DiscordPresence::~DiscordPresence()
{
    Shutdown();
}

bool DiscordPresence::SetEnabled(bool enabled)
{
    if (enabled == enabled_)
        return true;
    try
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (enabled && !worker_.joinable())
            worker_ = std::thread(&DiscordPresence::Run, this);
        activity_.clear();
        ++session_;
        enabled_ = enabled;
        start_ = enabled ? static_cast<std::int64_t>(std::time(nullptr)) : 0;
        nextSnapshot_ = {};
    }
    catch (const std::system_error&)
    {
        return false;
    }
    changed_.notify_one();
    return true;
}

void DiscordPresence::Shutdown()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        enabled_ = false;
        quit_ = true;
    }
    changed_.notify_one();
    if (worker_.joinable())
        worker_.join();
}

void DiscordPresence::Update(std::wstring_view preset, bool locked, std::wstring_view artist,
    std::wstring_view title, int rating, int presets)
{
    if (!enabled_)
        return;
    const auto now = Clock::now();
    if (now < nextSnapshot_)
        return;
    nextSnapshot_ = now + 500ms;
    static const std::string version = ReadVersion();
    auto activity = Activity(preset, locked, artist, title, rating, presets, version, start_);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (activity_ == activity)
            return;
        activity_ = std::move(activity);
    }
    changed_.notify_one();
}

void DiscordPresence::Run()
{
    unsigned nonce = 0;
    std::unique_lock<std::mutex> lock(mutex_);
    while (!quit_)
    {
        changed_.wait(lock, [&]{ return quit_ || (enabled_ && !activity_.empty()); });
        if (quit_)
            break;
        const auto connectionSession = session_;
        lock.unlock();
        {
            Connection connection;
            const bool connected = connection.Valid() &&
                connection.Send(Opcode::Handshake, std::string("{\"v\":1,\"client_id\":") + Quote(ApplicationId) + "}");
            bool ready = false;
            bool published = false;
            bool clearing = false;
            auto nextUpdate = Clock::now();
            const auto handshakeTimeout = nextUpdate + 3s;
            auto responseDeadline = nextUpdate;
            auto retryAt = nextUpdate;
            unsigned publishedSession = 0;
            std::string pendingNonce;
            std::string sent;
            std::string response;
            while (connected)
            {
                lock.lock();
                const bool quitting = quit_;
                const bool enabled = enabled_;
                const auto session = session_;
                const auto activity = activity_;
                lock.unlock();

                if (quitting)
                {
                    if (published)
                        connection.Send(Opcode::Frame, Command("null", ++nonce));
                    break;
                }

                bool available = false;
                Opcode opcode{};
                if (!connection.Receive(response, opcode, available) ||
                    (available && opcode == Opcode::Close))
                    break;
                const auto now = Clock::now();
                if (available)
                {
                    if (opcode == Opcode::Ping && !connection.Send(Opcode::Pong, response))
                        break;
                    if (opcode == Opcode::Frame)
                    {
                        const bool error = FieldIs(response, "\"evt\"", "ERROR");
                        if (!ready && error)
                            break;
                        ready = ready || FieldIs(response, "\"evt\"", "READY");
                        if (!pendingNonce.empty() && FieldIs(response, "\"nonce\"", pendingNonce))
                        {
                            if (error)
                            {
                                // Keep the connection and retry the latest intent after a rejection.
                                if (clearing)
                                    published = true;
                                else
                                    sent.clear();
                                retryAt = now + 5s;
                            }
                            pendingNonce.clear();
                        }
                    }
                }
                if (!ready && now >= handshakeTimeout)
                    break;
                if (now >= responseDeadline)
                    pendingNonce.clear();

                // Leave the IPC connection open when sharing is off. Reconnecting
                // on each toggle can exhaust Discord's connection rate limit.
                const bool clear = published && (!enabled || publishedSession != session);
                const bool update = enabled && !activity.empty() && activity != sent;
                if (ready && pendingNonce.empty() && now >= retryAt && (clear || (update && now >= nextUpdate)))
                {
                    if (!connection.Send(Opcode::Frame, Command(clear ? std::string_view("null") : std::string_view(activity), ++nonce)))
                        break;
                    pendingNonce = std::to_string(nonce);
                    responseDeadline = now + 1500ms;
                    clearing = clear;
                    published = !clear;
                    if (clear)
                    {
                        sent.clear();
                        nextUpdate = now + 250ms;
                    }
                    else
                    {
                        publishedSession = session;
                        sent = activity;
                        nextUpdate = now + 2s;
                    }
                }

                lock.lock();
                changed_.wait_for(lock, enabled || published || !pendingNonce.empty() ? 150ms : 500ms,
                    [&]{ return quit_ || session_ != session; });
                lock.unlock();
            }
        }
        lock.lock();
        changed_.wait_for(lock, 5s, [&]{ return quit_ || session_ != connectionSession; });
    }
}
