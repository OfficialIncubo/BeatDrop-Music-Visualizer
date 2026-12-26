#define NOMINMAX
#include "recording.h"
#include "portable_dll_loader.h"
#include "../audio/loopback-capture.h"
#include "defines.h"
#include <d3d9.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include <libavutil/hwcontext.h>
#include <libavcodec/bsf.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#define H264E_SVC_API 0
#define H264E_MAX_THREADS 0
#include "minih264e.h"

namespace Recording {
namespace {
// Fine enough for fractional refresh rates and within MPEG-4 Part 2's 16-bit limit.
constexpr int videoClock = 60000;
constexpr int audioBitRate = 320000;

int RecordingSampleRate(UINT32 input)
{
    // Match the source clock family, including 88.2/176.4 and 96/192 kHz.
    return input && (input % 44100 == 0 || 44100 % input == 0) ? 44100 : 48000;
}
constexpr int64_t second = 10000000; // WASAPI QPC timestamps use 100 ns units.
constexpr int64_t latency = second / 10; // Allow time for late audio packets.
constexpr int packetSize = 2048;
// A single 8K BGRA frame takes 127 MiB. Keep the smaller allocation
// ceiling in 32-bit processes with limited address space.
constexpr int64_t maxPixels = sizeof(void*) == 8 ? 7680LL * 4320 : 4096LL * 2304;
constexpr int maxSide = 8190; // MPEG-4 Part 2 stores each dimension in 13 bits.

int64_t Now()
{
    static const double scale = [] {
        LARGE_INTEGER frequency;
        QueryPerformanceFrequency(&frequency);
        return double(second) / frequency.QuadPart;
    }();
    LARGE_INTEGER ticks;
    QueryPerformanceCounter(&ticks);
    return int64_t(ticks.QuadPart * scale);
}

struct Picture {
    int width, height;
    int64_t pts;
    int nominalFps;
    bool hdr = false;
    std::vector<uint8_t> pixels;
};

struct Sound {
    int count, frequency;
    int64_t time;
    float stereo[packetSize * 2];
};

// Each queue has exactly one producer and one consumer. A slot stays
// reserved until the consumer has finished reading its contents.
template<typename T, size_t N>
struct Queue {
    std::array<T, N> data;
    std::atomic<size_t> head{0}, tail{0};
    T* Write() { return (tail + 1) % N == head ? nullptr : &data[tail]; }
    void Publish() { tail = (tail + 1) % N; }
    T* Read() { return head == tail ? nullptr : &data[head]; }
    void Release() { head = (head + 1) % N; }
};

struct Session {
    Queue<Picture, 4> pictures;
    Queue<Sound, 257> sound;
    std::atomic<int64_t> origin{0}, stop{0};
    std::atomic<bool> done{false};
    int64_t lastQueued = -1;
    int64_t failureSince = 0;
    const wchar_t* captureError = nullptr;
    const wchar_t* error = nullptr;
    std::wstring filename, path, exportError;
    unsigned parts = 0;
    bool exporting = false, created = false;
    const int rate = RecordingSampleRate(ReadAudioCaptureSampleRate());
    std::string fileUtf8;
    std::atomic<bool> fallback{false}, warn{false};
    HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ~Session() { if (wake) CloseHandle(wake); }
    std::thread worker;
};

std::unique_ptr<Session> current;
std::mutex audioGate;
Session* audioTarget = nullptr; // Protected only during publication, copy and removal.
std::atomic<bool> crashSave{false};
Microsoft::WRL::ComPtr<IDirect3DSurface9> readback, scaledTarget;

void Check(int result, const wchar_t* message)
{
    if (result < 0) throw message;
}

std::string OutputPath(Session& session, bool hdr)
{
    wchar_t path[MAX_PATH];
    DWORD size = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!size || size >= MAX_PATH) throw L"Recording path is too long.";
    std::wstring dir(path, size);
    dir.resize(dir.find_last_of(L"\\/") + 1);
    dir += SUBDIR L"recordings";
    if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        throw L"Cannot create the recordings folder. Check write permissions.";

    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t name[100];
    swprintf_s(name, L"BeatDrop-%04u%02u%02u-%02u%02u%02u-%03u-%lu-%s.mp4",
        t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, GetCurrentProcessId(), hdr ? L"HDR" : L"SDR");
    ++session.parts;
    session.filename = name;
    dir += L"\\";
    dir += name;
    if (dir.size() >= MAX_PATH || GetFileAttributesW(dir.c_str()) != INVALID_FILE_ATTRIBUTES)
        throw L"Recording path is too long or already exists.";
    char utf8[MAX_PATH * 4];
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, dir.c_str(), -1, utf8, sizeof(utf8), nullptr, nullptr))
        throw L"Invalid recording path.";
    session.path = dir;
    session.fileUtf8 = utf8;
    return utf8;
}

// SDR has sRGB code values, not PQ. Map diffuse white to 203 nits and
// transform linear Rec.709 to Rec.2020. Cache the transfer curves so that
// switching back to SDR needs no per-pixel powers or extra frame buffer.
void PromoteSdr(Picture& picture)
{
    struct Tables {
        int matrix[3][256][3];
        uint32_t pq[65536];
        Tables()
        {
            constexpr double coefficients[3][3] = {
                {.627404,.329283,.043313}, {.069097,.919540,.011363}, {.016391,.088013,.895596}
            };
            for (int i = 0; i < 256; ++i) {
                double x = i / 255.0;
                double light = x <= .04045 ? x / 12.92 : std::pow((x + .055) / 1.055, 2.4);
                for (int c = 0; c < 3; ++c)
                    for (int k = 0; k < 3; ++k)
                        matrix[c][i][k] = int(light * 65535 * coefficients[k][c] + .5);
            }
            for (int i = 0; i < 65536; ++i) {
                double v = std::pow(i * (203.0 / (65535 * 10000.0)), 2610.0/16384);
                pq[i] = uint32_t(1023 * std::pow((3424 + 2413*32*v)/(4096 + 2392*32*v), 2523.0/32) + .5);
            }
        }
    };
    static const Tables table;
    auto pixel = picture.pixels.data();
    for (int n = picture.width * picture.height; n; --n, pixel += 4) {
        auto r = table.matrix[0][pixel[2]], g = table.matrix[1][pixel[1]], b = table.matrix[2][pixel[0]];
        uint32_t packed = 0;
        for (int c = 0; c < 3; ++c)
            packed = (packed << 10) | table.pq[std::min(65535, r[c]+g[c]+b[c])];
        memcpy(pixel, &packed, sizeof packed);
    }
    picture.hdr = true;
}

// Only the worker touches FFmpeg. Each resource is owned immediately, even
// if setting up a subsequent stream, converter or file fails.
struct Encoder {
    int rate = 0;
    bool hdr = false;
    AVFrame* hardware = nullptr;
    AVBSFContext* headers = nullptr;
    bool headerWritten = false;
    AVFormatContext* mux = nullptr;
    AVCodecContext *video = nullptr, *audio = nullptr;
    AVStream *vs = nullptr, *as = nullptr;
    AVFrame *image = nullptr, *samples = nullptr;
    AVPacket* packet = nullptr;
    AVPacket* heldVideo = nullptr;
    SwsContext* scaler = nullptr;
    SwrContext* resampler = nullptr;
    int inputRate = 0;
    int64_t origin = 0, audioPts = 0, nextSample = 0, lastVideo = -1;
    int pending = 0, offset = 0;
    std::vector<float> converted[2];

    ~Encoder()
    {
        if (mux && mux->pb) avio_closep(&mux->pb);
        avformat_free_context(mux);
        avcodec_free_context(&video);
        avcodec_free_context(&audio);
        av_bsf_free(&headers);
        av_frame_free(&hardware);
        av_frame_free(&image);
        av_frame_free(&samples);
        av_packet_free(&packet);
        av_packet_free(&heldVideo);
        sws_freeContext(scaler);
        swr_free(&resampler);
    }

    AVStream* OpenStream(AVCodecContext* codec, const AVCodec* impl)
    {
        codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        Check(avcodec_open2(codec, impl, nullptr), L"FFmpeg could not initialize the recording encoder.");
        auto stream = avformat_new_stream(mux, nullptr);
        if (!stream) throw std::bad_alloc();
        stream->time_base = codec->time_base;
        Check(avcodec_parameters_from_context(stream->codecpar, codec), L"Cannot configure MP4 stream.");
        return stream;
    }

    void PrepareHdr()
    {
        video->pix_fmt = AV_PIX_FMT_D3D12;
        video->profile = AV_PROFILE_HEVC_MAIN_10;
        video->color_primaries = AVCOL_PRI_BT2020;
        video->color_trc = AVCOL_TRC_SMPTE2084;
        video->colorspace = AVCOL_SPC_BT2020_NCL;
        video->color_range = AVCOL_RANGE_MPEG;
        hardware = av_frame_alloc();
        if (!hardware) throw std::bad_alloc();
        AVBufferRef* device = nullptr;
        Check(av_hwdevice_ctx_create(&device, AV_HWDEVICE_TYPE_D3D12VA, nullptr, nullptr, 0), L"No D3D12 encoder.");
        video->hw_frames_ctx = av_hwframe_ctx_alloc(device);
        av_buffer_unref(&device);
        if (!video->hw_frames_ctx) throw std::bad_alloc();
        auto frames = reinterpret_cast<AVHWFramesContext*>(video->hw_frames_ctx->data);
        frames->format = video->pix_fmt;
        frames->sw_format = AV_PIX_FMT_P010;
        frames->width = video->width;
        frames->height = video->height;
        Check(av_hwframe_ctx_init(video->hw_frames_ctx), L"Cannot initialize 10-bit recording.");
    }

    void Open(Session& session, const Picture& first)
    {
        rate = session.rate;
        hdr = first.hdr;
        Check(avformat_alloc_output_context2(&mux, nullptr, "mp4", nullptr), L"MP4 output unavailable.");
        // Do not select h264_mf implicitly. The portable DLLs ship the native
        // MPEG-4 Part 2 encoder, and some FFmpeg builds also include x264.
        auto v = avcodec_find_encoder_by_name("libx264");
        const bool h264 = v != nullptr;
        if (hdr) v = avcodec_find_encoder_by_name("hevc_d3d12va");
        else if (!v) v = avcodec_find_encoder_by_name("mpeg4");
        auto a = avcodec_find_encoder_by_name("aac");
        if (!v || !a) throw L"FFmpeg needs a software video encoder and AAC to record.";
        video = avcodec_alloc_context3(v);
        audio = avcodec_alloc_context3(a);
        image = av_frame_alloc();
        samples = av_frame_alloc();
        packet = av_packet_alloc();
        heldVideo = av_packet_alloc();
        if (!video || !audio || !image || !samples || !packet || !heldVideo) throw std::bad_alloc();

        video->width = (first.width + 1) & ~1;
        video->height = (first.height + 1) & ~1;
        video->pix_fmt = AV_PIX_FMT_YUV420P;
        // The measured rate is an encoder hint only. Frame times come from QPC.
        video->time_base = {1, videoClock};
        video->framerate = {first.nominalFps, 1};
        video->gop_size = 600; // Force keyframes by elapsed time below.
        video->max_b_frames = 0;
        video->thread_count = 2;
        video->bit_rate = std::clamp<int64_t>(int64_t(video->width) * video->height * std::clamp(first.nominalFps / 8 + 3, 6, 16), 1500000, int64_t(video->width) * video->height > 4096LL * 2304 ? 240000000 : 80000000);
        if (hdr) PrepareHdr();
        else {
            video->color_primaries = AVCOL_PRI_BT709;
            video->color_trc = AVCOL_TRC_BT709;
            video->colorspace = AVCOL_SPC_BT709;
            video->color_range = AVCOL_RANGE_MPEG;
        }
        if (!hdr && h264) {
            av_opt_set(video->priv_data, "preset", "veryfast", 0);
            av_opt_set(video->priv_data, "tune", "zerolatency", 0);
            av_opt_set(video->priv_data, "crf", "18", 0);
        }
        vs = OpenStream(video, v);

        image->width = video->width;
        image->height = video->height;
        image->format = hdr ? AV_PIX_FMT_P010 : video->pix_fmt;
        if (hdr && !vs->codecpar->extradata_size) {
            // D3D12 emits VPS/SPS/PPS in the first access unit. MP4 needs
            // these parameters before it can write its initial sample entry.
            const auto filter = av_bsf_get_by_name("extract_extradata");
            if (!filter) throw L"Missing video header filter.";
            Check(av_bsf_alloc(filter, &headers), L"Cannot allocate video header filter.");
            Check(avcodec_parameters_copy(headers->par_in, vs->codecpar), L"Invalid video parameters.");
            headers->time_base_in = video->time_base;
            Check(av_bsf_init(headers), L"Cannot initialize video header filter.");
        }
        Check(av_frame_get_buffer(image, 32), L"Cannot allocate recording image.");

        audio->sample_rate = rate;
        audio->time_base = {1, rate};
        audio->sample_fmt = AV_SAMPLE_FMT_FLTP;
        av_channel_layout_default(&audio->ch_layout, 2);
        audio->bit_rate = audioBitRate;
        as = OpenStream(audio, a);
        samples->format = audio->sample_fmt;
        samples->sample_rate = rate;
        samples->nb_samples = audio->frame_size;
        Check(av_channel_layout_copy(&samples->ch_layout, &audio->ch_layout), L"Cannot set recording audio layout.");
        Check(av_frame_get_buffer(samples, 0), L"Cannot allocate recording audio.");

        ConfigureHybridMp4();
        const auto path = OutputPath(session, hdr);
        Check(avio_open(&mux->pb, path.c_str(), AVIO_FLAG_WRITE), L"Cannot open MP4 for writing.");
        if (!headers) WriteHeader();
    }

    void ConfigureHybridMp4()
    {
        // Each keyframe commits the preceding fragment. A successful trailer
        // turns this same file into an ordinary, seekable MP4 without a copy.
        Check(av_opt_set(mux->priv_data, "movflags", "hybrid_fragmented+frag_keyframe+empty_moov", 0),
              L"This FFmpeg build lacks hybrid MP4 support.");
        mux->flags |= AVFMT_FLAG_FLUSH_PACKETS;
    }

    void WriteHeader()
    {
        Check(avformat_write_header(mux, nullptr), L"Cannot write recording header.");
        headerWritten = true;
    }

    void ReadHeaders()
    {
        Check(av_bsf_send_packet(headers, packet), L"Cannot read video headers.");
        Check(av_bsf_receive_packet(headers, packet), L"Missing video headers.");
        size_t size = 0;
        auto bytes = av_packet_get_side_data(packet, AV_PKT_DATA_NEW_EXTRADATA, &size);
        if (!bytes || !size || size > INT_MAX) throw L"Missing video parameter sets.";
        auto par = vs->codecpar;
        par->extradata = static_cast<uint8_t*>(av_mallocz(size + AV_INPUT_BUFFER_PADDING_SIZE));
        if (!par->extradata) throw std::bad_alloc();
        memcpy(par->extradata, bytes, size);
        par->extradata_size = int(size);
        av_bsf_free(&headers);
        WriteHeader();
    }

    void Write(AVPacket* data, AVCodecContext* codec, AVStream* stream)
    {
        av_packet_rescale_ts(data, codec->time_base, stream->time_base);
        data->stream_index = stream->index;
        Check(av_interleaved_write_frame(mux, data), L"Recording write failed. Check free disk space.");
        Check(mux->pb->error, L"Recording write failed. Check free disk space.");
    }

    // The following frame tells us how long the previous picture was visible.
    // Keep only one encoded packet, including across a resize or skipped frame.
    void WriteHeldVideo(int64_t end)
    {
        if (!heldVideo->size) return;
        heldVideo->duration = std::max<int64_t>(1, end - heldVideo->pts);
        Write(heldVideo, video, vs);
    }

    void Encode(AVCodecContext* codec, AVStream* stream, AVFrame* frame)
    {
        Check(avcodec_send_frame(codec, frame), L"Recording encoder rejected a frame.");
        for (;;) {
            int result = avcodec_receive_packet(codec, packet);
            if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) return;
            Check(result, L"Recording encoder failed.");
            if (codec == video) {
                if (headers) ReadHeaders();
                WriteHeldVideo(packet->pts);
                av_packet_move_ref(heldVideo, packet);
            } else {
                if (!packet->duration) packet->duration = audio->frame_size;
                Write(packet, codec, stream);
            }
        }
    }

    void Video(Picture* source, int64_t pts)
    {
        if (source) {
            if (hdr && !source->hdr) PromoteSdr(*source);
            Check(av_frame_make_writable(image), L"Cannot prepare video frame.");
            const int w = image->width, h = image->height;
            const double scale = std::min(double(w) / source->width, double(h) / source->height);
            const int dw = std::clamp(int(std::round(source->width * scale / 2)) * 2, 2, w);
            const int dh = std::clamp(int(std::round(source->height * scale / 2)) * 2, 2, h);
            const int x = ((w - dw) / 2) & ~1, y = ((h - dh) / 2) & ~1;
            uint8_t* dst[4]{};
            if (hdr) {
                for (int i = 0; i < 2; ++i) {
                    const int stride = image->linesize[i];
                    if (dw != w || dh != h)
                        std::fill_n(reinterpret_cast<uint16_t*>(image->data[i]), size_t(stride/2) * (i ? h/2 : h),
                                    uint16_t((i ? 512 : 64) << 6));
                    dst[i] = image->data[i] + (i ? y/2 : y) * stride + x*2;
                }
            } else for (int i = 0; i < 3; ++i) {
                if (dw != w || dh != h)
                    memset(image->data[i], i ? 128 : 16, size_t(image->linesize[i]) * (i ? h/2 : h));
                dst[i] = image->data[i] + (i ? y/2 : y) * image->linesize[i] + (i ? x/2 : x);
            }
            scaler = sws_getCachedContext(scaler, source->width, source->height, hdr ? AV_PIX_FMT_X2RGB10LE : AV_PIX_FMT_BGRA,
                dw, dh, AVPixelFormat(image->format), SWS_BILINEAR, nullptr, nullptr, nullptr);
            if (scaler) {
                const int* matrix = sws_getCoefficients(hdr ? SWS_CS_BT2020 : SWS_CS_ITU709);
                Check(sws_setColorspaceDetails(scaler, matrix, 1, matrix, 0, 0, 65536, 65536),
                      L"Cannot configure recording colors.");
            }
            const uint8_t* src[4] = {source->pixels.data()};
            const int stride[4] = {source->width * 4};
            if (!scaler || sws_scale(scaler, src, stride, 0, source->height, dst, image->linesize) != dh)
                throw L"Cannot convert recording frame.";
        }
        image->pts = pts;
        image->pict_type = pts / videoClock != lastVideo / videoClock || lastVideo < 0 ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
        if (hdr) {
            av_frame_unref(hardware);
            Check(av_hwframe_get_buffer(video->hw_frames_ctx, hardware, 0), L"Cannot allocate HEVC surface.");
            Check(av_hwframe_transfer_data(hardware, image, 0), L"Cannot upload HEVC frame.");
            hardware->pts = pts;
            hardware->pict_type = image->pict_type;
            Encode(video, vs, hardware);
        } else Encode(video, vs, image);
        lastVideo = pts;
    }

    void Convert(const Sound& sound, int64_t origin)
    {
        const int64_t start = av_rescale(sound.time - origin, rate, second);
        // Ignore packet jitter. Re-anchor on a real gap or a device rate change.
        if (inputRate != sound.frequency || std::abs(start - nextSample) > rate / 25) {
            swr_free(&resampler);
            inputRate = sound.frequency;
            nextSample = start;
            Check(swr_alloc_set_opts2(&resampler, &audio->ch_layout, audio->sample_fmt, rate,
                &audio->ch_layout, AV_SAMPLE_FMT_FLT, inputRate, 0, nullptr), L"Cannot configure audio conversion.");
            Check(swr_init(resampler), L"Cannot initialize audio conversion.");
        }
        int capacity = swr_get_out_samples(resampler, sound.count);
        Check(capacity, L"Invalid recording audio buffer size.");
        for (auto& plane : converted) plane.resize(capacity);
        uint8_t* out[] = {reinterpret_cast<uint8_t*>(converted[0].data()), reinterpret_cast<uint8_t*>(converted[1].data())};
        const uint8_t* in[] = {reinterpret_cast<const uint8_t*>(sound.stereo)};
        pending = swr_convert(resampler, out, capacity, in, sound.count);
        Check(pending, L"Recording audio conversion failed.");
        offset = 0;
    }

    void AudioUntil(Session& session, int64_t until, bool final = false)
    {
        const int count = samples->nb_samples;
        while (audioPts + count <= until || (final && audioPts < until)) {
            Check(av_frame_make_writable(samples), L"Cannot prepare audio frame.");
            av_samples_set_silence(samples->data, 0, count, 2, audio->sample_fmt);
            const int64_t end = std::min(audioPts + count, until);
            while (true) {
                if (!pending) {
                    Sound* sound = session.sound.Read();
                    if (!sound) break;
                    if (av_rescale(sound->time - origin, rate, second) >= end) break;
                    Convert(*sound, origin);
                    if (!pending) {
                        session.sound.Release();
                        continue;
                    }
                }
                if (nextSample >= end) break;
                const int skip = int(std::clamp<int64_t>(audioPts - nextSample, 0, pending));
                const int used = int(std::min<int64_t>(end - nextSample, pending));
                if (used > skip) {
                    for (int c = 0; c < 2; ++c)
                        memcpy(reinterpret_cast<float*>(samples->data[c]) + (nextSample + skip - audioPts),
                               converted[c].data() + offset + skip, (used - skip) * sizeof(float));
                }
                offset += used;
                pending -= used;
                nextSample += used;
                // Keep a packet spanning a mode change available to the next part.
                if (!pending) session.sound.Release();
            }
            // Leave the unused tail silent. A full AAC block avoids discard
            // metadata that some players cannot timestamp at a part boundary.
            samples->pts = audioPts;
            Encode(audio, as, samples);
            audioPts = end;
        }
    }

    void Finish(Session& session, int64_t end, int64_t until)
    {
        Encode(video, vs, nullptr);
        if (!headerWritten) throw L"No HEVC frames available.";
        WriteHeldVideo(end);
        AudioUntil(session, std::max<int64_t>(1, until), true);
        Encode(audio, as, nullptr);
        CloseFile();
    }

    void CloseFile()
    {
        Check(av_write_trailer(mux), L"Could not finalize MP4. Earlier fragments may be recoverable.");
        const int writeError = mux->pb->error;
        const int closeError = avio_closep(&mux->pb);
        if (writeError < 0 || closeError < 0) throw L"MP4 write failed. Check disk space.";
    }
};

// Only a take that starts in SDR and reaches HDR needs a final pass.
// Decode the SDR prefix only. The HEVC tail and AAC packets are copied.
// Keep both recoverable originals until the new MP4 is closed successfully.
struct RecordingInput {
    AVFormatContext* file = nullptr;
    AVCodecContext* decoder = nullptr;
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    AVBSFContext* annex = nullptr;
    SwsContext* scaler = nullptr;
    ~RecordingInput()
    {
        avformat_close_input(&file);
        avcodec_free_context(&decoder);
        av_packet_free(&packet);
        av_frame_free(&frame);
        av_bsf_free(&annex);
        sws_freeContext(scaler);
    }

    void Copy(const std::string& path, Encoder& out, int64_t base)
    {
        if (!packet || !frame) throw std::bad_alloc();
        constexpr auto error = L"Could not combine recording. Original parts kept.";
        Check(avformat_open_input(&file, path.c_str(), nullptr, nullptr), error);
        Check(avformat_find_stream_info(file, nullptr), error);
        if (file->nb_streams != 2 || file->streams[1]->codecpar->sample_rate != out.rate)
            throw error;
        auto stream = file->streams[0];
        auto par = stream->codecpar;
        if (par->width != out.video->width || par->height != out.video->height) throw error;
        Picture picture{};
        if (!base) {
            auto codec = avcodec_find_decoder(par->codec_id);
            if (!codec) throw error;
            decoder = avcodec_alloc_context3(codec);
            if (!decoder) throw std::bad_alloc();
            Check(avcodec_parameters_to_context(decoder, par), error);
            decoder->thread_count = 1;
            Check(avcodec_open2(decoder, codec, nullptr), error);
            picture.width = par->width;
            picture.height = par->height;
            picture.pixels.resize(size_t(par->width)*par->height*4 + AV_INPUT_BUFFER_PADDING_SIZE);
        } else {
            auto filter = av_bsf_get_by_name("hevc_mp4toannexb");
            if (!filter || par->codec_id != AV_CODEC_ID_HEVC) throw error;
            Check(av_bsf_alloc(filter, &annex), error);
            Check(avcodec_parameters_copy(annex->par_in, par), error);
            annex->time_base_in = stream->time_base;
            Check(av_bsf_init(annex), error);
        }

        // Hybrid MP4 moves the video timeline forward by AAC encoder delay
        // after the first frame. Keep that offset once for the whole take.
        const int64_t delay = av_rescale(out.audio->initial_padding, videoClock, out.rate);
        bool firstAudio = true, firstVideo = true;
        int64_t packets[2]{};
        // HEVC can defer its first packet until flush on very short takes.
        std::vector<std::vector<uint8_t>> waiting;
        auto writeAudio = [&](AVPacket* data) {
            data->pts = data->dts = out.audioPts;
            data->duration = out.audio->frame_size;
            out.audioPts += data->duration;
            out.Write(data, out.audio, out.as);
        };
        auto drain = [&] {
            if (!out.headerWritten) return;
            for (const auto& bytes : waiting) {
                Check(av_new_packet(packet, int(bytes.size())), error);
                memcpy(packet->data, bytes.data(), bytes.size());
                writeAudio(packet);
            }
            waiting.clear();
        };
        for (;;) {
            int result = av_read_frame(file, packet);
            bool eof = result == AVERROR_EOF;
            if (!eof) {
                Check(result, error);
                if (unsigned(packet->stream_index) >= 2) throw error;
                ++packets[packet->stream_index];
            }
            if (!eof && packet->stream_index == 1) {
                if (!base || !firstAudio) {
                    if (out.headerWritten) writeAudio(packet);
                    else {
                        if (waiting.size() >= 256) throw error;
                        waiting.emplace_back(packet->data, packet->data + packet->size);
                    }
                }
                firstAudio = false;
            } else if (decoder) {
                Check(avcodec_send_packet(decoder, eof ? nullptr : packet), error);
                for (;;) {
                    result = avcodec_receive_frame(decoder, frame);
                    if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) break;
                    Check(result, error);
                    if (frame->decode_error_flags || frame->width != picture.width || frame->height != picture.height)
                        throw error;
                    scaler = sws_getCachedContext(scaler, frame->width, frame->height, AVPixelFormat(frame->format),
                        picture.width, picture.height, AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr, nullptr);
                    // Older SDR recordings used swscale's default BT.601.
                    if (scaler) {
                        auto matrix = sws_getCoefficients(par->color_space == AVCOL_SPC_BT709 ?
                            SWS_CS_ITU709 : SWS_CS_DEFAULT);
                        Check(sws_setColorspaceDetails(scaler, matrix, par->color_range == AVCOL_RANGE_JPEG,
                            matrix, 1, 0, 65536, 65536), error);
                    }
                    uint8_t* dst[4] = {picture.pixels.data()};
                    int stride[4] = {picture.width*4};
                    if (!scaler || sws_scale(scaler, frame->data, frame->linesize, 0, picture.height, dst, stride) != picture.height)
                        throw error;
                    picture.hdr = false;
                    out.Video(&picture, av_rescale_q(frame->pts, stream->time_base, out.video->time_base));
                    firstVideo = false;
                }
            } else if (!eof) {
                Check(av_bsf_send_packet(annex, packet), error);
                Check(av_bsf_receive_packet(annex, packet), error);
                av_packet_rescale_ts(packet, stream->time_base, out.video->time_base);
                if (firstVideo && !(packet->flags & AV_PKT_FLAG_KEY)) throw error;
                packet->pts += base + (firstVideo ? delay : 0);
                packet->dts = packet->pts;
                if (firstVideo && packet->duration > delay) packet->duration -= delay;
                out.Write(packet, out.video, out.vs);
                firstVideo = false;
            }
            av_packet_unref(packet);
            drain();
            if (eof) break;
        }
        // A truncated input may report EOF without an I/O error. Never remove
        // the recovery files if the finalized sample tables disagree.
        for (int i = 0; i < 2; ++i)
            if (file->streams[i]->nb_frames && packets[i] != file->streams[i]->nb_frames) throw error;
        if (firstVideo || firstAudio || (file->pb && file->pb->error)) throw error;
        if (decoder) {
            out.Encode(out.video, out.vs, nullptr);
            out.WriteHeldVideo(base + delay);
            drain();
        }
    }
};

void JoinRecording(Session& s, const Picture& format, const std::string& prefix,
                   const std::string& tail, int64_t base)
{
    Encoder result;
    result.Open(s, format);
    try {
        RecordingInput{}.Copy(prefix, result, 0);
        RecordingInput{}.Copy(tail, result, base);
        result.CloseFile();
    } catch (...) {
        if (result.mux->pb) avio_closep(&result.mux->pb);
        DeleteFileW(s.path.c_str());
        throw;
    }
}


// Decode absolute PQ values to linear light before converting the primaries.
// Roll highlights smoothly above 75% of diffuse white and compress out-of-gamut
// colors toward neutral at constant luminance.
void ToneMap(Picture& picture)
{
    struct Curves {
        double linear[1024];
        uint8_t gamma[65536];
        Curves()
        {
            for (int i = 0; i < 1024; ++i) {
                double v = std::pow(i / 1023., 32./2523);
                linear[i] = (10000./203) * std::pow(std::max(0., v - 3424./4096) /
                    (2413./128 - (2392./128)*v), 16384./2610);
            }
            for (int i = 0; i < 65536; ++i) {
                double x = i / 65535.;
                gamma[i] = uint8_t(255 * (x < .018 ? 4.5*x : 1.099*std::pow(x,.45) - .099) + .5);
            }
        }
    };
    static const Curves lut;
    auto pixel = picture.pixels.data();
    for (int n = picture.width * picture.height; n; --n, pixel += 4) {
        uint32_t packed;
        memcpy(&packed, pixel, 4);
        double r = lut.linear[(packed>>20)&1023];
        double g = lut.linear[(packed>>10)&1023];
        double b = lut.linear[packed&1023];
        double y = .2627*r + .6780*g + .0593*b;
        double luma = y <= .75 ? y : 1 - .0625/(y-.5);
        double rgb[] = {1.660491*r-.587641*g-.072850*b,
                        -.124550*r+1.132900*g-.008350*b,
                        -.018151*r-.100579*g+1.118730*b};
        double chroma = y > 0 ? luma/y : 0;
        for (double c : rgb) {
            if (c > y) chroma = std::min(chroma, (1-luma)/(c-y));
            if (c < y) chroma = std::min(chroma, luma/(y-c));
        }
        for (int c = 0; c < 3; ++c)
            pixel[2-c] = lut.gamma[int(65535*std::clamp(luma + chroma*(rgb[c]-y),0.,1.) + .5)];
        pixel[3] = 255;
    }
}

std::string Utf8Path(const std::wstring& path)
{
    char bytes[MAX_PATH*4];
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path.c_str(), -1, bytes, sizeof bytes, nullptr, nullptr))
        throw L"Invalid recording path.";
    return bytes;
}

struct SdrEncoder : Encoder {
    std::vector<uint8_t> state, scratch;
    H264E_persist_t* encoder = nullptr;
    H264E_run_param_t options{};

    void Open(Session& session, const Picture& pic, AVStream* sound)
    {
        H264E_create_param_t params{};
        params.width = pic.width;
        params.height = pic.height;
        params.const_input_flag = 1;
        params.gop = 120;
        int persistentSize = 0, scratchSize = 0;
        if (H264E_sizeof(&params, &persistentSize, &scratchSize) || persistentSize <= 0 || scratchSize <= 0)
            throw L"Unsupported SDR dimensions.";
        state.resize(persistentSize);
        scratch.resize(scratchSize);
        encoder = reinterpret_cast<H264E_persist_t*>(state.data());
        if (H264E_init(encoder, &params)) throw L"Could not initialize H.264.";
        options.encode_speed = H264E_SPEED_BALANCED;
        options.qp_min = options.qp_max = 20;
        options.desired_frame_bytes = std::max(1, pic.width * pic.height / 64);
        constexpr auto error = L"Cannot initialize SDR MP4.";
        Check(avformat_alloc_output_context2(&mux,nullptr,"mp4",nullptr),error);
        vs = avformat_new_stream(mux,nullptr);
        as = avformat_new_stream(mux,nullptr);
        video = avcodec_alloc_context3(nullptr);
        image = av_frame_alloc();
        packet = av_packet_alloc();
        heldVideo = av_packet_alloc();
        if (!vs || !as || !video || !image || !packet || !heldVideo) throw std::bad_alloc();
        as->time_base = sound->time_base;
        Check(avcodec_parameters_copy(as->codecpar,sound->codecpar),error);
        video->time_base = vs->time_base = {1,videoClock};
        auto par = vs->codecpar;
        par->codec_type = AVMEDIA_TYPE_VIDEO;
        par->codec_id = AV_CODEC_ID_H264;
        par->width = image->width = pic.width;
        par->height = image->height = pic.height;
        par->format = image->format = AV_PIX_FMT_YUV420P;
        par->color_space = AVCOL_SPC_BT709;
        par->color_primaries = AVCOL_PRI_BT709;
        par->color_trc = AVCOL_TRC_BT709;
        par->color_range = AVCOL_RANGE_MPEG;
        Check(av_frame_get_buffer(image,32),error);
        scaler = sws_getContext(pic.width,pic.height,AV_PIX_FMT_BGRA,pic.width,pic.height,
            AV_PIX_FMT_YUV420P,SWS_BILINEAR,nullptr,nullptr,nullptr);
        auto matrix = sws_getCoefficients(SWS_CS_ITU709);
        if (!scaler) throw error;
        Check(sws_setColorspaceDetails(scaler,matrix,1,matrix,0,0,65536,65536),error);
        auto filter = av_bsf_get_by_name("extract_extradata");
        if (!filter) throw error;
        Check(av_bsf_alloc(filter,&headers),error);
        Check(avcodec_parameters_copy(headers->par_in,par),error);
        headers->time_base_in = video->time_base;
        Check(av_bsf_init(headers),error);
        ConfigureHybridMp4();
        HANDLE file = CreateFileW(session.path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (file == INVALID_HANDLE_VALUE) throw L"Cannot create SDR copy.";
        CloseHandle(file);
        session.created = true;
        Check(avio_open(&mux->pb,session.fileUtf8.c_str(),AVIO_FLAG_WRITE),error);
    }

    void Submit(const Picture& pic, int64_t pts)
    {
        const uint8_t* src[4] = {pic.pixels.data()};
        int stride[4] = {pic.width*4};
        if (sws_scale(scaler,src,stride,0,pic.height,image->data,image->linesize) != pic.height)
            throw L"Cannot convert SDR frame.";
        H264E_io_yuv_t planes{};
        for (int i=0; i<3; ++i) {
            planes.yuv[i] = image->data[i];
            planes.stride[i] = image->linesize[i];
        }
        unsigned char* data = nullptr;
        int size = 0;
        bool key = lastVideo < 0 || pts/(2*videoClock) != lastVideo/(2*videoClock);
        options.frame_type = key ? H264E_FRAME_TYPE_KEY : H264E_FRAME_TYPE_P;
        if (H264E_encode(encoder,reinterpret_cast<H264E_scratch_t*>(scratch.data()),&options,&planes,&data,&size) || size <= 0)
            throw L"H.264 encoding failed.";
        Check(av_new_packet(packet,size),L"Cannot allocate H.264 packet.");
        memcpy(packet->data,data,size);
        packet->pts = packet->dts = pts;
        if (key) packet->flags |= AV_PKT_FLAG_KEY;
        if (headers) ReadHeaders();
        WriteHeldVideo(pts);
        av_packet_move_ref(heldVideo,packet);
        lastVideo = pts;
    }
};

void ExportVideo(Session& session, const std::wstring& source)
{
    constexpr auto error = L"Could not read HDR recording.";
    RecordingInput input, sound;
    auto path = Utf8Path(source);
    if (!input.packet || !input.frame || !sound.packet) throw std::bad_alloc();
    Check(avformat_open_input(&input.file, path.c_str(), nullptr, nullptr), error);
    Check(avformat_find_stream_info(input.file, nullptr), error);
    if (input.file->nb_streams != 2) throw error;
    auto stream = input.file->streams[0];
    auto par = stream->codecpar;
    auto audio = input.file->streams[1];
    if (par->codec_id != AV_CODEC_ID_HEVC || par->color_trc != AVCOL_TRC_SMPTE2084 ||
        par->color_primaries != AVCOL_PRI_BT2020 || audio->codecpar->codec_id != AV_CODEC_ID_AAC ||
        par->width < 2 || par->height < 2 || par->width > maxSide || par->height > maxSide ||
        int64_t(par->width)*par->height > maxPixels + 2*maxSide)
        throw L"Choose a BeatDrop HDR MP4 recording.";
    auto codec = avcodec_find_decoder(par->codec_id);
    if (!codec) throw error;
    input.decoder = avcodec_alloc_context3(codec);
    if (!input.decoder) throw std::bad_alloc();
    Check(avcodec_parameters_to_context(input.decoder, par), error);
    input.decoder->thread_count = 2;
    Check(avcodec_open2(input.decoder, codec, nullptr), error);
    // A second cursor lets us copy AAC only once the hardware encoder has
    // produced its first headers, without buffering audio for the entire take.
    Check(avformat_open_input(&sound.file, path.c_str(), nullptr, nullptr), error);
    if (sound.file->nb_streams != 2) throw error;
    sound.file->streams[0]->discard = AVDISCARD_ALL;
    input.file->streams[1]->discard = AVDISCARD_ALL;
    Picture pic{};
    pic.width = par->width;
    pic.height = par->height;
    pic.pixels.resize(size_t(pic.width)*pic.height*4 + AV_INPUT_BUFFER_PADDING_SIZE);
    SdrEncoder out;
    out.Open(session, pic, audio);
    bool audioEnd = false;
    int64_t audioCount = 0, videoCount = 0;
    auto copyAudio = [&](int64_t until) {
        while (!audioEnd && out.headerWritten) {
            auto packet = sound.packet;
            int result = av_read_frame(sound.file, packet);
            if (result == AVERROR_EOF) { audioEnd = true; break; }
            Check(result, error);
            if (packet->stream_index != 1) { av_packet_unref(packet); continue; }
            av_packet_rescale_ts(packet, sound.file->streams[1]->time_base, out.as->time_base);
            const auto time = av_rescale_q(packet->pts,out.as->time_base,out.video->time_base);
            Check(av_interleaved_write_frame(out.mux,packet), L"Could not write SDR audio.");
            ++audioCount;
            if (time >= until) break;
        }
    };
    int64_t end = 0, nextFrame = 0;
    for (;;) {
        int result = av_read_frame(input.file,input.packet);
        bool eof = result == AVERROR_EOF;
        if (!eof) {
            Check(result,error);
            if (input.packet->stream_index != 0) { av_packet_unref(input.packet); continue; }
        }
        Check(avcodec_send_packet(input.decoder,eof ? nullptr : input.packet),error);
        av_packet_unref(input.packet);
        auto frame = input.frame;
        while ((result = avcodec_receive_frame(input.decoder,frame)) >= 0) {
            if (frame->decode_error_flags || frame->pts == AV_NOPTS_VALUE ||
                frame->width != par->width || frame->height != par->height) throw error;
            ++videoCount;
            auto pts = av_rescale_q(frame->pts,stream->time_base,out.video->time_base);
            end = pts + av_rescale_q(frame->duration,stream->time_base,out.video->time_base);
            // Keep the 60 Hz sampling grid stable across frame-time jitter.
            if (pts < nextFrame || pts <= out.lastVideo) continue;
            nextFrame = (pts / (videoClock / 60) + 1) * (videoClock / 60);
            input.scaler = sws_getCachedContext(input.scaler,frame->width,frame->height,AVPixelFormat(frame->format),
                pic.width,pic.height,AV_PIX_FMT_X2RGB10LE,SWS_BICUBIC,nullptr,nullptr,nullptr);
            if (!input.scaler) throw error;
            auto matrix = sws_getCoefficients(SWS_CS_BT2020);
            Check(sws_setColorspaceDetails(input.scaler,matrix,0,matrix,1,0,65536,65536),error);
            uint8_t* dst[4] = {pic.pixels.data()};
            int stride[4] = {pic.width*4};
            if (sws_scale(input.scaler,frame->data,frame->linesize,0,frame->height,dst,stride) != pic.height) throw error;
            ToneMap(pic);
            out.Submit(pic,pts);
            copyAudio(pts);
        }
        if (result != AVERROR_EOF && result != AVERROR(EAGAIN)) throw error;
        if (eof) break;
    }

    if (!out.headerWritten || !videoCount) throw error;
    out.WriteHeldVideo(end);
    copyAudio(INT64_MAX);
    if (!audioCount || (stream->nb_frames && videoCount != stream->nb_frames) ||
        (audio->nb_frames && audioCount != audio->nb_frames)) throw error;
    out.CloseFile();
}

void RunExport(Session& session, std::wstring source) noexcept
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    try {
        if (!BeatDropPortableDll::PreloadFFmpeg(session.exportError)) {
            session.done = true;
            return;
        }
        auto stem = source.substr(0,source.find_last_of(L'.'));
        session.path = stem + L"-SDR-Share.mp4";
        for (int i = 2; GetFileAttributesW(session.path.c_str()) != INVALID_FILE_ATTRIBUTES; ++i)
            session.path = stem + L"-SDR-Share-" + std::to_wstring(i) + L".mp4";
        session.filename = session.path.substr(session.path.find_last_of(L"\\/")+1);
        session.fileUtf8 = Utf8Path(session.path);
        ExportVideo(session,source);
    } catch (const wchar_t* message) { session.error = message; }
    catch (...) { session.error = L"SDR export failed."; }
    if (session.error && session.created) DeleteFileW(session.path.c_str());
    session.done = true;
}
void Run(Session& s) noexcept
{
    try {
        std::unique_ptr<Encoder> output;
        int64_t base = 0;
        Picture format{};
        std::wstring prefix;
        std::string prefixUtf8;
        auto finish = [&](int64_t tick) {
            if (!output) return;
            const auto duration = std::max<int64_t>(1, tick - base);
            const auto until = av_rescale(duration, output->rate, videoClock);
            output->Finish(s, duration, until);
            output.reset();
        };
        for (;;) {
            if (crashSave.load() && !s.stop) s.stop = Now();
            const int64_t stop = s.stop.load();
            auto picture = s.pictures.Read();
            if (picture) {
                if (picture->hdr && s.fallback) {
                    s.pictures.Release();
                    continue;
                }
                if (!format.width) {
                    format.width = picture->width;
                    format.height = picture->height;
                    format.nominalFps = picture->nominalFps;
                }
                // Validate HEVC with a real frame before closing a working SDR
                // stream. If unsupported, leave that stream and its audio intact.
                if (picture->hdr && (!output || !output->hdr)) {
                    auto next = std::make_unique<Encoder>();
                    format.hdr = true;
                    auto oldPath = s.path, oldName = s.filename;
                    auto oldUtf8 = s.fileUtf8;
                    unsigned oldParts = s.parts;
                    try {
                        next->Open(s, format);
                        next->Video(picture, 0);
                    } catch (const wchar_t*) {
                        if (next->headerWritten || (next->mux && next->mux->pb && next->mux->pb->error)) throw;
                        bool created = next->mux && next->mux->pb;
                        next.reset();
                        if (created) DeleteFileW(s.path.c_str());
                        s.path = oldPath;
                        s.filename = oldName;
                        s.fileUtf8 = oldUtf8;
                        s.parts = oldParts;
                        s.fallback = true;
                        s.warn = true;
                    }
                    if (next) {
                        if (output) {
                            finish(picture->pts);
                            prefix = oldPath;
                            prefixUtf8 = oldUtf8;
                        }
                        base = picture->pts;
                        output = std::move(next);
                        output->origin = s.origin + av_rescale(base, second, videoClock);
                    }
                } else {
                    if (!output) {
                        format.hdr = false;
                        output = std::make_unique<Encoder>();
                        output->origin = s.origin;
                        output->Open(s, format);
                    }
                    if (picture->pts - base > output->lastVideo)
                        output->Video(picture, picture->pts - base);
                }
                s.pictures.Release();
            }
            const auto now = stop ? stop : Now();
            if (stop && !picture) {
                if (output) finish(av_rescale(stop - s.origin, videoClock, second));
                if (!prefix.empty() && !crashSave.load()) {
                    auto tail = s.path;
                    auto tailUtf8 = s.fileUtf8;
                    JoinRecording(s, format, prefixUtf8, tailUtf8, base);
                    if (!DeleteFileW(prefix.c_str()) || !DeleteFileW(tail.c_str()))
                        throw L"Recording saved. Could not remove temporary files.";
                    s.parts = 1;
                }
                else if (!s.parts) s.error = L"No video frames were captured.";
                break;
            }
            if (output) {
                const int64_t elapsed = std::max<int64_t>(0, now - output->origin);
                const int64_t tick = av_rescale(elapsed, videoClock, second);
                if (!picture && tick - output->lastVideo >= videoClock / 2)
                    output->Video(nullptr, tick);
                // Keep audio behind queued video so a mode change can split at its timestamp.
                const auto audioTime = std::max<int64_t>(0, elapsed - latency);
                if (output->headerWritten) {
                    const auto queued = s.pictures.Read();
                    const auto limit = queued ? std::min(audioTime,
                        av_rescale(queued->pts - base, second, videoClock)) : audioTime;
                    output->AudioUntil(s, av_rescale(limit, output->rate, second));
                }
            }
            if (!picture) WaitForSingleObject(s.wake, 10);
        }
    }
    catch (const wchar_t* message) { s.error = message; }
    catch (...) { s.error = L"Recording failed. Check available memory and disk space."; }
    s.done = true;
}

void DetachAudio()
{
    std::lock_guard<std::mutex> lock(audioGate);
    audioTarget = nullptr;
}

void FailCapture(const wchar_t* message)
{
    current->captureError = message;
    Stop();
}
} // namespace

bool Active() { return current && !current->exporting && !current->stop && !current->done; }

bool WantsHdr() { return Active() && !current->fallback; }

void FallbackToSdr()
{
    if (current && !current->fallback.exchange(true)) current->warn = true;
}

bool ExportSdr(const std::wstring& source, std::wstring& message)
{
    if (current) { message = L"Wait for the current recording or export to finish."; return false; }
    try {
        auto session = std::make_unique<Session>();
        session->exporting = true;
        session->worker = std::thread(RunExport, std::ref(*session), source);
        current = std::move(session);
        message = L"Exporting SDR H.264 copy...";
        return true;
    } catch (...) { message = L"Could not start SDR export."; return false; }
}

bool Start(std::wstring& error)
{
    if (current) {
        error = L"Recording or export in progress. Please try again in a moment.";
        return false;
    }
    try {
        if (!BeatDropPortableDll::PreloadFFmpeg(error)) return false;
        auto session = std::make_unique<Session>();
        if (!session->wake) throw std::bad_alloc();
        session->worker = std::thread(Run, std::ref(*session));
        current = std::move(session);
        std::lock_guard<std::mutex> lock(audioGate);
        audioTarget = current.get();
        return true;
    }
    catch (...) { error = L"Could not start recording."; return false; }
}

void ResetSurface()
{
    readback.Reset();
    scaledTarget.Reset();
}

void Stop()
{
    if (!current) return;
    DetachAudio();
    if (!current->stop) current->stop = Now();
    SetEvent(current->wake);
    ResetSurface();
}

bool Poll(std::wstring& message, bool& failed)
{
    if (current && current->warn.exchange(false)) {
        failed = true;
        message = L"HDR recording unavailable. Continuing in SDR.";
        return true;
    }
    if (!current || !current->done) return false;
    DetachAudio();
    current->worker.join();
    ResetSurface();
    const auto error = current->error ? current->error : current->captureError;
    failed = error != nullptr || !current->exportError.empty();
    if (error) message = error;
    else if (failed) message = current->exportError;
    else if (current->exporting) message = L"SDR sharing copy saved: " + current->filename;
    else if (current->parts > 1) message = L"Saved recording parts in " SUBDIR L"recordings";
    else if (current->filename.size() >= 8 &&
             current->filename.compare(current->filename.size() - 8, 8, L"-HDR.mp4") == 0)
        message = L"HDR recording saved. Right-click the visualizer and choose Convert a video to SDR MP4 if you need an SDR copy.";
    else message = L"Saved " SUBDIR L"recordings\\" + current->filename;
    current.reset();
    return true;
}

void Shutdown()
{
    Stop();
    if (current) current->worker.join();
    current.reset();
}

void RequestCrashSave() noexcept { crashSave.store(true); }

bool FrameDue()
{
    return Active() && current->pictures.Write();
}

void Capture(IDirect3DDevice9* device, IDirect3DSurface9* source, int width, int height, float measuredFps)
{
    if (!Active()) return;
    auto& s = *current;
    auto slot = s.pictures.Write();
    if (!slot) return;

    // A reset may briefly remove the capture source. Keep the timeline alive
    // and retry, independent of the display frame rate.
    const auto unavailable = [&] {
        ResetSurface();
        const auto now = Now();
        if (!s.failureSince) s.failureSince = now;
        if (now - s.failureSince >= 3 * second)
            FailCapture(L"Recording stopped. Cannot read the video surface.");
    };
    D3DSURFACE_DESC desc{}, previous{};
    if (!source || FAILED(source->GetDesc(&desc))) {
        unavailable();
        return;
    }
    slot->hdr = desc.Format == D3DFMT_A2R10G10B10;
    if (!slot->hdr && desc.Format != D3DFMT_X8R8G8B8 && desc.Format != D3DFMT_A8R8G8B8) {
        FailCapture(L"Unsupported recording surface format.");
        return;
    }
    if (width <= 0 || width > int(desc.Width)) width = desc.Width;
    if (height <= 0 || height > int(desc.Height)) height = desc.Height;
    // Bound the CPU queue even on multi-monitor desktops. Scale oversized
    // frames on the GPU first. Never retain a default-pool surface over Reset.
    if (width > maxSide || height > maxSide || int64_t(width) * height > maxPixels) {
        const double ratio = std::min(double(maxSide) / std::max(width, height),
            std::sqrt(double(maxPixels) / (double(width) * height)));
        const LONG left = (desc.Width - width) / 2, top = (desc.Height - height) / 2;
        const RECT region{left, top, left + width, top + height};
        width = std::max(2, int(width * ratio) & ~1);
        height = std::max(2, int(height * ratio) & ~1);
        D3DSURFACE_DESC scaled{};
        if (!scaledTarget || FAILED(scaledTarget->GetDesc(&scaled)) || scaled.Width != UINT(width) ||
            scaled.Height != UINT(height) || scaled.Format != desc.Format) {
            scaledTarget.Reset();
            if (FAILED(device->CreateRenderTarget(width, height, desc.Format, D3DMULTISAMPLE_NONE,
                0, FALSE, &scaledTarget, nullptr))) {
                unavailable();
                return;
            }
        }
        if (FAILED(device->StretchRect(source, &region, scaledTarget.Get(), nullptr, D3DTEXF_LINEAR)) ||
            FAILED(scaledTarget->GetDesc(&desc))) {
            unavailable();
            return;
        }
        source = scaledTarget.Get();
    }

    if (!readback || FAILED(readback->GetDesc(&previous)) || previous.Width != desc.Width ||
        previous.Height != desc.Height || previous.Format != desc.Format) {
        readback.Reset();
        if (FAILED(device->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format,
            D3DPOOL_SYSTEMMEM, &readback, nullptr))) {
            unavailable();
            return;
        }
    }

    const auto timestamp = Now();
    const int64_t pts = s.origin ? av_rescale(timestamp - s.origin, videoClock, second) : 0;
    if (pts <= s.lastQueued) return;
    try { slot->pixels.resize(size_t(width) * height * 4 + AV_INPUT_BUFFER_PADDING_SIZE); }
    catch (...) { FailCapture(L"Not enough memory to record at this resolution."); return; }

    D3DLOCKED_RECT locked{};
    if (FAILED(device->GetRenderTargetData(source, readback.Get())) ||
        FAILED(readback->LockRect(&locked, nullptr, D3DLOCK_READONLY))) {
        if (slot->hdr) FallbackToSdr();
        unavailable();
        return;
    }
    s.failureSince = 0;
    const auto pixels = static_cast<const BYTE*>(locked.pBits) +
        ((desc.Height - height) / 2) * locked.Pitch + ((desc.Width - width) / 2) * 4;
    for (int y = 0; y < height; ++y)
        memcpy(slot->pixels.data() + size_t(y) * width * 4, pixels + y * locked.Pitch, size_t(width) * 4);
    readback->UnlockRect();
    slot->nominalFps = std::isfinite(measuredFps) && measuredFps >= 1
        ? int(std::round(std::min(measuredFps, 600.0f))) : 60;
    slot->width = width;
    slot->height = height;
    if (!s.origin) s.origin = timestamp;
    slot->pts = s.lastQueued = pts;
    s.pictures.Publish();
    SetEvent(s.wake);
}

void Audio(const BYTE* data, UINT32 frames, const WAVEFORMATEX& f, bool int16, UINT64 packetTime100ns) noexcept
{
    std::unique_lock<std::mutex> lock(audioGate, std::try_to_lock);
    auto s = lock ? audioTarget : nullptr;
    if (!s || !s->origin || s->done || s->stop || !frames || !f.nChannels || f.nSamplesPerSec < 8000 ||
        f.nSamplesPerSec > 768000 || f.wBitsPerSample != (int16 ? 16 : 32) ||
        f.nBlockAlign < f.nChannels * (int16 ? 2 : 4)) return;

    const int64_t now = Now();
    int64_t start = int64_t(packetTime100ns);
    if (start > now || start < now - second)
        start = now - frames * second / f.nSamplesPerSec;

    for (UINT32 i = 0; i < frames;) {
        Sound* chunk = s->sound.Write();
        if (!chunk) return;
        chunk->count = int(std::min<UINT32>(frames - i, packetSize));
        chunk->time = start + i * second / f.nSamplesPerSec;
        chunk->frequency = f.nSamplesPerSec;
        for (int j = 0; j < chunk->count; ++j, ++i) {
            for (int c = 0; c < 2; ++c) {
                float value = 0;
                if (data) {
                    const BYTE* p = data + size_t(i) * f.nBlockAlign + (f.nChannels > 1 ? c * (int16 ? 2 : 4) : 0);
                    if (int16) {
                        int16_t pcm;
                        memcpy(&pcm, p, sizeof(pcm));
                        value = pcm / 32768.0f;
                    } else memcpy(&value, p, sizeof(value));
                }
                chunk->stereo[j*2+c] = std::isfinite(value) ? std::clamp(value, -1.0f, 1.0f) : 0;
            }
        }
        s->sound.Publish();
    }
}
} // namespace Recording
