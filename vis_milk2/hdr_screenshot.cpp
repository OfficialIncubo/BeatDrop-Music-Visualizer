#define NOMINMAX
#include "hdr_screenshot.h"

#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <locale>
#include <sstream>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {
struct ComApartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

struct Jpeg {
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;

    HRESULT Open(IWICImagingFactory* factory, UINT width, UINT height)
    {
        ComPtr<IPropertyBag2> options;
        HRESULT hr;
        if (FAILED(hr = CreateStreamOnHGlobal(nullptr, TRUE, &stream)) ||
            FAILED(hr = factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &encoder)) ||
            FAILED(hr = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
            FAILED(hr = encoder->CreateNewFrame(&frame, &options))) return hr;

        PROPBAG2 props[2]{};
        props[0].pstrName = const_cast<wchar_t*>(L"ImageQuality");
        props[1].pstrName = const_cast<wchar_t*>(L"JpegYCrCbSubsampling");
        VARIANT values[2]{};
        values[0].vt = VT_R4;
        values[0].fltVal = .98f;
        values[1].vt = VT_UI1;
        values[1].bVal = WICJpegYCrCbSubsampling444;
        WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
        if (FAILED(hr = options->Write(2, props, values)) ||
            FAILED(hr = frame->Initialize(options.Get())) ||
            FAILED(hr = frame->SetSize(width, height)) ||
            FAILED(hr = frame->SetPixelFormat(&format))) return hr;
        return format == GUID_WICPixelFormat24bppBGR ? S_OK : WINCODEC_ERR_UNSUPPORTEDPIXELFORMAT;
    }

    HRESULT Finish(DWORD& size)
    {
        HRESULT hr;
        STATSTG stat{};
        if (FAILED(hr = frame->Commit()) || FAILED(hr = encoder->Commit()) ||
            FAILED(hr = stream->Stat(&stat, STATFLAG_NONAME)) ||
            FAILED(hr = stream->Seek({2}, STREAM_SEEK_SET, nullptr))) return hr;
        if (stat.cbSize.HighPart || stat.cbSize.LowPart < 4) return E_FAIL;
        size = stat.cbSize.LowPart;
        return S_OK;
    }
};

// SDR white is 1.0 in the base and gain map. Decode the PQ export to
// absolute luminance, then return to the renderer's original Rec.709 gamut.
float DecodePq(unsigned code, float paperWhite)
{
    const double v = std::pow(code / 1023.0, 32.0 / 2523);
    return static_cast<float>(std::pow(std::max(v - 3424.0 / 4096, 0.0) /
        (2413.0 / 128 - (2392.0 / 128) * v), 16384.0 / 2610) * (10000 / paperWhite));
}

BYTE Quantize(float value)
{
    return static_cast<BYTE>(std::clamp(value, 0.0f, 1.0f) * 255 + .5f);
}

constexpr float mapRange = 7; // Up to 128x SDR reference white.
constexpr float mapOffset = 1.0f / 64; // Protect dark colors from unstable ratios.

void EncodeRow(const uint32_t* pixels, UINT width, const std::array<float, 1024>& pq,
               BYTE* base, BYTE* map)
{
    for (UINT x = 0; x < width; ++x) {
        const auto pixel = pixels[x];
        const float r = pq[(pixel >> 20) & 1023], g = pq[(pixel >> 10) & 1023], b = pq[pixel & 1023];
        const float rgb[] = {
            std::max(0.0f, 1.660491f*r - .587641f*g - .072850f*b),
            std::max(0.0f, -.124550f*r + 1.132900f*g - .008349f*b),
            std::max(0.0f, -.018151f*r - .100579f*g + 1.118730f*b)
        };
        const float peak = std::max({rgb[0], rgb[1], rgb[2]});
        const float excess = peak - .75f;
        const float scale = excess > 0 ? (.75f + .25f * excess / (.25f + excess)) / peak : 1;
        for (int channel = 0; channel < 3; ++channel) {
            const float sdr = rgb[channel] * scale;
            const size_t index = size_t(x) * 3 + (2 - channel); // WIC accepts BGR.
            base[index] = Quantize(sdr <= .0031308f ? 12.92f * sdr
                : 1.055f * std::pow(sdr, 1 / 2.4f) - .055f);
            map[index] = Quantize(std::log2((rgb[channel] + mapOffset) / (sdr + mapOffset)) / mapRange);
        }
    }
}

std::string Xmp(const std::string& description)
{
    constexpr char id[] = "http://ns.adobe.com/xap/1.0/";
    return std::string(id, sizeof(id)) +
        R"(<x:xmpmeta xmlns:x="adobe:ns:meta/"><rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">)" +
        description + "</rdf:RDF></x:xmpmeta>";
}

void AppendBigEndian32(std::vector<BYTE>& data, uint32_t value)
{
    for (int shift = 24; shift >= 0; shift -= 8) data.push_back(static_cast<BYTE>(value >> shift));
}

std::vector<BYTE> Mpf(DWORD baseSize, DWORD gainSize, DWORD tiffPosition)
{
    // Big-endian TIFF MP Index IFD. The second image offset is relative
    // to the TIFF header, while the primary image offset is always zero.
    std::vector<BYTE> data{
        'M','P','F',0, 'M','M',0,42, 0,0,0,8, 0,3,
        0xb0,0, 0,7, 0,0,0,4, '0','1','0','0',
        0xb0,1, 0,4, 0,0,0,1, 0,0,0,2,
        0xb0,2, 0,7, 0,0,0,32, 0,0,0,50,
        0,0,0,0
    };
    AppendBigEndian32(data, 0x00030000); // Primary image.
    AppendBigEndian32(data, baseSize);
    AppendBigEndian32(data, 0);
    AppendBigEndian32(data, 0); // No dependent image indices.
    AppendBigEndian32(data, 0);
    AppendBigEndian32(data, gainSize);
    AppendBigEndian32(data, baseSize - tiffPosition);
    AppendBigEndian32(data, 0);
    return data;
}

HRESULT WriteUltraHdr(const wchar_t* path, Jpeg& base, Jpeg& gain)
{
    DWORD baseSize, gainSize;
    HRESULT hr;
    if (FAILED(hr = base.Finish(baseSize)) || FAILED(hr = gain.Finish(gainSize))) return hr;
    std::ostringstream mapXml;
    mapXml.imbue(std::locale::classic());
    mapXml << R"(<rdf:Description rdf:about="" xmlns:hdrgm="http://ns.adobe.com/hdr-gain-map/1.0/" hdrgm:Version="1.0" hdrgm:GainMapMax=")"
           << mapRange << R"(" hdrgm:HDRCapacityMax=")" << mapRange
           << R"(" hdrgm:OffsetSDR=")" << mapOffset << R"(" hdrgm:OffsetHDR=")" << mapOffset
           << R"(" hdrgm:BaseRenditionIsHDR="False"/>)";
    const auto gainXmp = Xmp(mapXml.str());
    const uint64_t gainLength = uint64_t(gainSize) + 4 + gainXmp.size();
    const auto baseXmp = Xmp(
        R"(<rdf:Description rdf:about="" xmlns:hdrgm="http://ns.adobe.com/hdr-gain-map/1.0/" hdrgm:Version="1.0" xmlns:Container="http://ns.google.com/photos/1.0/container/" xmlns:Item="http://ns.google.com/photos/1.0/container/item/"><Container:Directory><rdf:Seq><rdf:li rdf:parseType="Resource"><Container:Item Item:Semantic="Primary" Item:Mime="image/jpeg"/></rdf:li><rdf:li rdf:parseType="Resource"><Container:Item Item:Semantic="GainMap" Item:Mime="image/jpeg" Item:Length=")" +
        std::to_string(gainLength) + R"("/></rdf:li></rdf:Seq></Container:Directory></rdf:Description>)");
    const uint64_t baseLength = uint64_t(baseSize) + 4 + baseXmp.size() + 4 + 86;
    if (gainLength + baseLength > MAXDWORD) return E_OUTOFMEMORY;
    const auto mpf = Mpf(static_cast<DWORD>(baseLength), static_cast<DWORD>(gainLength),
                        static_cast<DWORD>(2 + 4 + baseXmp.size() + 4 + 4));

    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());
    auto write = [&](const void* data, DWORD size) -> HRESULT {
        DWORD written = 0;
        if (!WriteFile(file, data, size, &written, nullptr)) return HRESULT_FROM_WIN32(GetLastError());
        return written == size ? S_OK : STG_E_WRITEFAULT;
    };
    auto segment = [&](BYTE marker, const void* data, size_t size) -> HRESULT {
        const size_t length = size + 2;
        if (length > 65535) return E_INVALIDARG;
        const BYTE header[]{0xff, marker, BYTE(length >> 8), BYTE(length)};
        const auto result = write(header, sizeof(header));
        return FAILED(result) ? result : write(data, static_cast<DWORD>(size));
    };
    auto copy = [&](IStream* stream) -> HRESULT {
        BYTE bytes[16384];
        for (;;) {
            ULONG read = 0;
            auto result = stream->Read(bytes, sizeof(bytes), &read);
            if (FAILED(result)) return result;
            if (!read) return S_OK;
            result = write(bytes, read);
            if (FAILED(result)) return result;
        }
    };
    const BYTE start[]{0xff, 0xd8};
    if (SUCCEEDED(hr = write(start, sizeof(start))) &&
        SUCCEEDED(hr = segment(0xe1, baseXmp.data(), baseXmp.size())) &&
        SUCCEEDED(hr = segment(0xe2, mpf.data(), mpf.size())) &&
        SUCCEEDED(hr = copy(base.stream.Get())) &&
        SUCCEEDED(hr = write(start, sizeof(start))) &&
        SUCCEEDED(hr = segment(0xe1, gainXmp.data(), gainXmp.size())))
        hr = copy(gain.stream.Get());
    CloseHandle(file);
    if (FAILED(hr)) DeleteFileW(path);
    return hr;
}
}

HRESULT SaveHdrScreenshotJpeg(IDirect3DDevice9* device, IDirect3DSurface9* source,
                              float paperWhite, const wchar_t* path)
{
    if (!device || !source || !path || !(paperWhite > 0) || !std::isfinite(paperWhite)) return E_INVALIDARG;
    D3DSURFACE_DESC desc{};
    HRESULT hr = source->GetDesc(&desc);
    if (FAILED(hr)) return hr;
    if (desc.Format != D3DFMT_A2R10G10B10 || !desc.Width || !desc.Height ||
        desc.Width > 65535 || desc.Height > 65535) return E_INVALIDARG;

    try {
        ComApartment apartment;
        if (FAILED(apartment.result) && apartment.result != RPC_E_CHANGED_MODE) return apartment.result;
        ComPtr<IWICImagingFactory> factory;
        hr = CoCreateInstance(CLSID_WICImagingFactory1, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
        if (FAILED(hr)) return hr;

        Jpeg base, gain;
        if (FAILED(hr = base.Open(factory.Get(), desc.Width, desc.Height)) ||
            FAILED(hr = gain.Open(factory.Get(), desc.Width, desc.Height))) return hr;

        const UINT stride = desc.Width * 3;
        std::vector<BYTE> baseRow(stride), gainRow(stride);
        std::array<float, 1024> pq;
        for (unsigned i = 0; i < pq.size(); ++i) pq[i] = DecodePq(i, paperWhite);

        ComPtr<IDirect3DSurface9> readback;
        if (FAILED(hr = device->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format,
                                                           D3DPOOL_SYSTEMMEM, &readback, nullptr)) ||
            FAILED(hr = device->GetRenderTargetData(source, readback.Get()))) return hr;

        D3DLOCKED_RECT lock{};
        hr = readback->LockRect(&lock, nullptr, D3DLOCK_READONLY);
        if (FAILED(hr)) return hr;
        for (UINT y = 0; y < desc.Height; ++y) {
            const auto* pixels = reinterpret_cast<const uint32_t*>(
                static_cast<const BYTE*>(lock.pBits) + size_t(y) * lock.Pitch);
            EncodeRow(pixels, desc.Width, pq, baseRow.data(), gainRow.data());
            if (FAILED(hr = base.frame->WritePixels(1, stride, stride, baseRow.data())) ||
                FAILED(hr = gain.frame->WritePixels(1, stride, stride, gainRow.data()))) break;
        }
        readback->UnlockRect();
        if (FAILED(hr)) return hr;
        return WriteUltraHdr(path, base, gain);
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    }
}
