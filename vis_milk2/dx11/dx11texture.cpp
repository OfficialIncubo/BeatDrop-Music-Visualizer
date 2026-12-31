/*
  BeatDrop Direct3D 11 rendering layer: textures, surfaces and image files.
*/
#include <new>
#include "dx11impl.h"
#include "dx11jpeg.h"
#include <wincodec.h>

// With a current SDK the plain name means the Windows 8 factory, which Windows
// Vista and an unpatched Windows 7 do not have. The first version is on all of them.
static const CLSID& kWicFactory = CLSID_WICImagingFactory1;
#include <stdio.h>

using Microsoft::WRL::ComPtr;

DXGI_FORMAT DX11FormatFromD3D(D3DFORMAT format)
{
    switch (format)
    {
    case D3DFMT_A8R8G8B8: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case D3DFMT_X8R8G8B8: return DXGI_FORMAT_B8G8R8X8_UNORM;
    case D3DFMT_A8B8G8R8: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case D3DFMT_X8B8G8R8: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case D3DFMT_R5G6B5: return DXGI_FORMAT_B5G6R5_UNORM;
    case D3DFMT_A1R5G5B5: return DXGI_FORMAT_B5G5R5A1_UNORM;
    case D3DFMT_A8: return DXGI_FORMAT_A8_UNORM;
    case D3DFMT_L8: return DXGI_FORMAT_R8_UNORM;
    case D3DFMT_L16: return DXGI_FORMAT_R16_UNORM;
    case D3DFMT_A8L8: return DXGI_FORMAT_R8G8_UNORM;
    case D3DFMT_G16R16: return DXGI_FORMAT_R16G16_UNORM;
    // Direct3D 11 has one 10-bit layout; these are only ever render targets.
    case D3DFMT_A2R10G10B10:
    case D3DFMT_A2B10G10R10: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case D3DFMT_A16B16G16R16: return DXGI_FORMAT_R16G16B16A16_UNORM;
    case D3DFMT_R16F: return DXGI_FORMAT_R16_FLOAT;
    case D3DFMT_G16R16F: return DXGI_FORMAT_R16G16_FLOAT;
    case D3DFMT_A16B16G16R16F: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case D3DFMT_R32F: return DXGI_FORMAT_R32_FLOAT;
    case D3DFMT_G32R32F: return DXGI_FORMAT_R32G32_FLOAT;
    case D3DFMT_A32B32G32R32F: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case D3DFMT_DXT1: return DXGI_FORMAT_BC1_UNORM;
    case D3DFMT_DXT2:
    case D3DFMT_DXT3: return DXGI_FORMAT_BC2_UNORM;
    case D3DFMT_DXT4:
    case D3DFMT_DXT5: return DXGI_FORMAT_BC3_UNORM;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

UINT DX11FormatBytes(DXGI_FORMAT format)
{
    switch (format)
    {
    case DXGI_FORMAT_R32G32B32A32_FLOAT: return 16;
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
    case DXGI_FORMAT_R16G16B16A16_UNORM:
    case DXGI_FORMAT_R32G32_FLOAT: return 8;
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8X8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R10G10B10A2_UNORM:
    case DXGI_FORMAT_R16G16_UNORM:
    case DXGI_FORMAT_R16G16_FLOAT:
    case DXGI_FORMAT_R32_FLOAT: return 4;
    case DXGI_FORMAT_B5G6R5_UNORM:
    case DXGI_FORMAT_B5G5R5A1_UNORM:
    case DXGI_FORMAT_R8G8_UNORM:
    case DXGI_FORMAT_R16_UNORM:
    case DXGI_FORMAT_R16_FLOAT: return 2;
    case DXGI_FORMAT_A8_UNORM:
    case DXGI_FORMAT_R8_UNORM: return 1;
    default: return 0; // block-compressed: not lockable here
    }
}

static UINT LevelSize(UINT size, UINT level) { return max(1u, size >> level); }

// ---------------------------------------------------------------------------
// Creation
// ---------------------------------------------------------------------------
HRESULT DX11Device::CreateTexture(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool,
    DX11Texture** texture, HANDLE* shared)
{
    if (!texture || !width || !height) return D3DERR_INVALIDCALL;
    *texture = nullptr;
    DX11Lock lock(m_impl);
    ID3D11Device* device = m_impl->device.Get();

    // A handle that is already set names a texture another device or process
    // shares; open that instead of creating one.
    if (shared && *shared)
    {
        ComPtr<ID3D11Texture2D> opened;
        HRESULT hr = device->OpenSharedResource(*shared, IID_PPV_ARGS(&opened));
        if (FAILED(hr)) return hr;
        D3D11_TEXTURE2D_DESC desc = {};
        opened->GetDesc(&desc);
        DX11Texture* t = new DX11Texture();
        t->m_device = this;
        t->m_resource = opened;
        t->m_levels = desc.MipLevels;
        t->m_usage = (desc.BindFlags & D3D11_BIND_RENDER_TARGET) ? D3DUSAGE_RENDERTARGET : 0;
        // Some senders share a typeless texture. A view of one needs the type
        // named, and the rest of the layer wants the typed format too.
        const DXGI_FORMAT typed =
            desc.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS ? DXGI_FORMAT_R8G8B8A8_UNORM :
            desc.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS ? DXGI_FORMAT_B8G8R8A8_UNORM :
            desc.Format == DXGI_FORMAT_B8G8R8X8_TYPELESS ? DXGI_FORMAT_B8G8R8X8_UNORM :
            desc.Format == DXGI_FORMAT_R10G10B10A2_TYPELESS ? DXGI_FORMAT_R10G10B10A2_UNORM :
            desc.Format == DXGI_FORMAT_R16G16B16A16_TYPELESS ? DXGI_FORMAT_R16G16B16A16_FLOAT : desc.Format;
        const bool typeless = typed != desc.Format;
        desc.Format = typed;
        t->m_dxgiFormat = desc.Format;
        t->m_format = desc.Format == DXGI_FORMAT_B8G8R8X8_UNORM ? D3DFMT_X8R8G8B8 : desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM ? D3DFMT_A8B8G8R8 :
            desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? D3DFMT_A16B16G16R16F : desc.Format == DXGI_FORMAT_R32G32B32A32_FLOAT ? D3DFMT_A32B32G32R32F :
            desc.Format == DXGI_FORMAT_R10G10B10A2_UNORM ? D3DFMT_A2B10G10R10 : desc.Format == DXGI_FORMAT_R16G16B16A16_UNORM ? D3DFMT_A16B16G16R16 : D3DFMT_A8R8G8B8;
        t->m_width = desc.Width;
        t->m_height = desc.Height;
        t->m_pool = pool;
        t->m_hasContent = true;
        D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc = {};
        viewDesc.Format = typed;
        viewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        viewDesc.Texture2D.MipLevels = desc.MipLevels ? desc.MipLevels : 1;
        D3D11_RENDER_TARGET_VIEW_DESC targetDesc = {};
        targetDesc.Format = typed;
        targetDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        if (desc.BindFlags & D3D11_BIND_SHADER_RESOURCE) hr = device->CreateShaderResourceView(opened.Get(), typeless ? &viewDesc : nullptr, &t->m_view);
        if (SUCCEEDED(hr) && (desc.BindFlags & D3D11_BIND_RENDER_TARGET))
            hr = device->CreateRenderTargetView(opened.Get(), typeless ? &targetDesc : nullptr, &t->m_target);
        if (FAILED(hr))
        {
            t->Release();
            return hr;
        }
        *texture = t;
        return D3D_OK;
    }

    const DXGI_FORMAT dxgi = DX11FormatFromD3D(format);
    if (dxgi == DXGI_FORMAT_UNKNOWN) return D3DERR_INVALIDCALL;

    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = width;
    desc.Height = height;
    desc.ArraySize = 1;
    desc.Format = dxgi;
    desc.SampleDesc.Count = 1;
    bool autoMips = false;
    if (pool == D3DPOOL_SYSTEMMEM)
    {
        desc.MipLevels = 1;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE;
    }
    else
    {
        const bool target = (usage & D3DUSAGE_RENDERTARGET) != 0;
        autoMips = (usage & D3DUSAGE_AUTOGENMIPMAP) != 0;
        if (autoMips)
        {
            UINT support = 0;
            if (FAILED(device->CheckFormatSupport(dxgi, &support)) || !(support & D3D11_FORMAT_SUPPORT_MIP_AUTOGEN)) autoMips = false;
        }
        desc.MipLevels = autoMips ? 0 : (target ? 1 : levels);
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | ((target || autoMips) ? D3D11_BIND_RENDER_TARGET : 0);
        if (autoMips) desc.MiscFlags |= D3D11_RESOURCE_MISC_GENERATE_MIPS;
        if (shared) desc.MiscFlags |= D3D11_RESOURCE_MISC_SHARED;
    }

    ComPtr<ID3D11Texture2D> resource;
    HRESULT hr = device->CreateTexture2D(&desc, nullptr, &resource);
    if (FAILED(hr)) return hr == E_OUTOFMEMORY ? D3DERR_OUTOFVIDEOMEMORY : hr;
    resource->GetDesc(&desc);

    DX11Texture* t = new DX11Texture();
    t->m_device = this;
    t->m_resource = resource;
    t->m_levels = desc.MipLevels;
    t->m_usage = usage;
    t->m_format = format;
    t->m_dxgiFormat = dxgi;
    t->m_autoMips = autoMips;
    t->m_width = width;
    t->m_height = height;
    t->m_pool = pool;
    if (desc.BindFlags & D3D11_BIND_SHADER_RESOURCE) hr = device->CreateShaderResourceView(resource.Get(), nullptr, &t->m_view);
    if (SUCCEEDED(hr) && (usage & D3DUSAGE_RENDERTARGET))
    {
        D3D11_RENDER_TARGET_VIEW_DESC view = {};
        view.Format = dxgi;
        view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        hr = device->CreateRenderTargetView(resource.Get(), &view, &t->m_target);
    }
    if (SUCCEEDED(hr) && shared)
    {
        ComPtr<IDXGIResource> dxgiResource;
        hr = resource.As(&dxgiResource);
        if (SUCCEEDED(hr)) hr = dxgiResource->GetSharedHandle(shared);
    }
    if (FAILED(hr))
    {
        t->Release();
        return hr;
    }
    *texture = t;
    return D3D_OK;
}

HRESULT DX11CreateTexture(DX11Device* device, UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format,
    D3DPOOL pool, DX11Texture** texture)
{
    if (!device) return D3DERR_INVALIDCALL;
    if (format == D3DFMT_UNKNOWN) format = D3DFMT_A8R8G8B8;
    return device->CreateTexture(width, height, levels == D3DX_DEFAULT ? 0 : levels, usage, format, pool, texture, nullptr);
}

HRESULT DX11Device::CreateVolumeTexture(UINT width, UINT height, UINT depth, UINT levels, DWORD usage, D3DFORMAT format,
    D3DPOOL, DX11VolumeTexture** texture, HANDLE*)
{
    if (!texture || !width || !height || !depth) return D3DERR_INVALIDCALL;
    *texture = nullptr;
    const DXGI_FORMAT dxgi = DX11FormatFromD3D(format);
    if (dxgi == DXGI_FORMAT_UNKNOWN) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    ID3D11Device* device = m_impl->device.Get();
    bool autoMips = (usage & D3DUSAGE_AUTOGENMIPMAP) != 0;
    if (autoMips)
    {
        UINT support = 0;
        if (FAILED(device->CheckFormatSupport(dxgi, &support)) || !(support & D3D11_FORMAT_SUPPORT_MIP_AUTOGEN)) autoMips = false;
    }
    D3D11_TEXTURE3D_DESC desc = {};
    desc.Width = width;
    desc.Height = height;
    desc.Depth = depth;
    desc.MipLevels = autoMips ? 0 : levels;
    desc.Format = dxgi;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | (autoMips ? D3D11_BIND_RENDER_TARGET : 0);
    desc.MiscFlags = autoMips ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;
    ComPtr<ID3D11Texture3D> resource;
    HRESULT hr = device->CreateTexture3D(&desc, nullptr, &resource);
    if (FAILED(hr)) return hr;
    resource->GetDesc(&desc);
    DX11VolumeTexture* t = new DX11VolumeTexture();
    t->m_device = this;
    t->m_resource = resource;
    t->m_levels = desc.MipLevels;
    t->m_usage = usage;
    t->m_format = format;
    t->m_dxgiFormat = dxgi;
    t->m_autoMips = autoMips;
    t->m_width = width;
    t->m_height = height;
    t->m_depth = depth;
    hr = device->CreateShaderResourceView(resource.Get(), nullptr, &t->m_view);
    if (FAILED(hr))
    {
        t->Release();
        return hr;
    }
    *texture = t;
    return D3D_OK;
}

HRESULT DX11Device::CreateRenderTarget(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE, DWORD, BOOL,
    DX11Surface** surface, HANDLE*)
{
    if (!surface) return D3DERR_INVALIDCALL;
    *surface = nullptr;
    DX11Texture* texture = nullptr;
    HRESULT hr = CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, format, D3DPOOL_DEFAULT, &texture, nullptr);
    if (FAILED(hr)) return hr;
    hr = texture->GetSurfaceLevel(0, surface);
    texture->Release();
    return hr;
}

HRESULT DX11Device::CreateOffscreenPlainSurface(UINT width, UINT height, D3DFORMAT format, D3DPOOL pool, DX11Surface** surface, HANDLE*)
{
    if (!surface) return D3DERR_INVALIDCALL;
    *surface = nullptr;
    DX11Texture* texture = nullptr;
    HRESULT hr = CreateTexture(width, height, 1, 0, format, pool, &texture, nullptr);
    if (FAILED(hr)) return hr;
    hr = texture->GetSurfaceLevel(0, surface);
    texture->Release();
    return hr;
}

// ---------------------------------------------------------------------------
// Textures
// ---------------------------------------------------------------------------
void DX11BaseTexture::GenerateMipSubLevels()
{
    if (!m_autoMips || !m_view || !m_device) return;
    DX11Lock lock(m_device->Impl());
    m_device->Context()->GenerateMips(m_view.Get());
    m_mipsDirty = false;
}

DX11Texture::~DX11Texture() {}

HRESULT DX11Texture::GetLevelDesc(UINT level, D3DSURFACE_DESC* desc)
{
    if (!desc || level >= m_levels) return D3DERR_INVALIDCALL;
    desc->Format = m_format;
    desc->Usage = m_usage;
    desc->Pool = m_pool;
    desc->MultiSampleType = D3DMULTISAMPLE_NONE;
    desc->MultiSampleQuality = 0;
    desc->Width = LevelSize(m_width, level);
    desc->Height = LevelSize(m_height, level);
    return D3D_OK;
}

HRESULT DX11Texture::GetSurfaceLevel(UINT level, DX11Surface** surface)
{
    if (!surface) return D3DERR_INVALIDCALL;
    *surface = nullptr;
    if (level != 0) return D3DERR_INVALIDCALL; // only the top level is ever drawn to or copied
    DX11Lock lock(m_device->Impl());
    if (m_surface && m_surface->TryAddRef()) // not one whose last reference has just gone on another thread
    {
        *surface = m_surface;
        return D3D_OK;
    }
    DX11Surface* s = new DX11Surface();
    s->m_texture = this;
    AddRef();
    m_surface = s;
    *surface = s;
    return D3D_OK;
}

// Copies one level of the GPU texture into CPU memory.
HRESULT DX11Texture::ReadBack(UINT level, std::vector<BYTE>& pixels, UINT& pitch)
{
    const UINT bytes = DX11FormatBytes(m_dxgiFormat);
    if (!bytes) return D3DERR_INVALIDCALL;
    const UINT width = LevelSize(m_width, level), height = LevelSize(m_height, level);
    ID3D11Device* device = m_device->D3D();
    ID3D11DeviceContext* context = m_device->Context();
    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = m_dxgiFormat;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    // The top level is read again and again (screenshots, recording), so its
    // staging copy is kept; the other levels are rare and get one for the call.
    ComPtr<ID3D11Texture2D> staging = level == 0 ? m_staging : nullptr;
    HRESULT hr = staging ? S_OK : device->CreateTexture2D(&desc, nullptr, &staging);
    if (FAILED(hr)) return hr;
    if (level == 0) m_staging = staging;
    context->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, m_resource.Get(), level, nullptr);
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    hr = context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) return hr;
    pitch = width * bytes;
    pixels.resize(static_cast<size_t>(pitch) * height);
    for (UINT y = 0; y < height; y++)
        memcpy(pixels.data() + static_cast<size_t>(y) * pitch, static_cast<const BYTE*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch, pitch);
    context->Unmap(staging.Get(), 0);
    return D3D_OK;
}

HRESULT DX11Texture::LockRect(UINT level, D3DLOCKED_RECT* locked, const RECT* rect, DWORD flags)
{
    if (!locked || level >= m_levels) return D3DERR_INVALIDCALL;
    const UINT bytes = DX11FormatBytes(m_dxgiFormat);
    if (!bytes) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_device->Impl());
    const UINT left = rect ? rect->left : 0, top = rect ? rect->top : 0;

    if (m_pool == D3DPOOL_SYSTEMMEM)
    {
        D3D11_MAPPED_SUBRESOURCE mapped = {};
        const HRESULT hr = m_device->Context()->Map(m_resource.Get(), 0,
            (flags & D3DLOCK_READONLY) ? D3D11_MAP_READ : D3D11_MAP_READ_WRITE, 0, &mapped);
        if (FAILED(hr)) return hr;
        m_mapped = true;
        locked->Pitch = mapped.RowPitch;
        locked->pBits = static_cast<BYTE*>(mapped.pData) + static_cast<size_t>(top) * mapped.RowPitch + static_cast<size_t>(left) * bytes;
        return D3D_OK;
    }

    // GPU textures are locked through a CPU copy that is uploaded on unlock.
    const UINT width = LevelSize(m_width, level), height = LevelSize(m_height, level);
    const UINT pitch = width * bytes;
    if (m_shadow.size() < m_levels) m_shadow.resize(m_levels);
    std::vector<BYTE>& pixels = m_shadow[level];
    const bool render = (m_usage & D3DUSAGE_RENDERTARGET) != 0;
    if (render || (pixels.empty() && m_hasContent && !(flags & D3DLOCK_DISCARD)))
    {
        UINT readPitch = 0;
        const HRESULT hr = ReadBack(level, pixels, readPitch);
        if (FAILED(hr)) return hr;
    }
    if (pixels.empty()) pixels.assign(static_cast<size_t>(pitch) * height, 0);
    m_lockReadOnly = (flags & D3DLOCK_READONLY) != 0;
    locked->Pitch = pitch;
    locked->pBits = pixels.data() + static_cast<size_t>(top) * pitch + static_cast<size_t>(left) * bytes;
    return D3D_OK;
}

HRESULT DX11Texture::UnlockRect(UINT level)
{
    if (level >= m_levels) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_device->Impl());
    if (m_pool == D3DPOOL_SYSTEMMEM)
    {
        if (m_mapped) m_device->Context()->Unmap(m_resource.Get(), 0);
        m_mapped = false;
        return D3D_OK;
    }
    if (level >= m_shadow.size() || m_shadow[level].empty()) return D3D_OK;
    if (!m_lockReadOnly)
    {
        const UINT pitch = LevelSize(m_width, level) * DX11FormatBytes(m_dxgiFormat);
        m_device->Context()->UpdateSubresource(m_resource.Get(), level, nullptr, m_shadow[level].data(), pitch, 0);
        m_hasContent = true;
        if (m_autoMips && level == 0) GenerateMipSubLevels();
    }
    // Render targets change on the GPU, so their copy is stale as soon as it is released.
    if (m_usage & D3DUSAGE_RENDERTARGET) std::vector<BYTE>().swap(m_shadow[level]);
    return D3D_OK;
}

HRESULT DX11VolumeTexture::LockBox(UINT level, D3DLOCKED_BOX* locked, const void*, DWORD)
{
    if (!locked || level >= m_levels) return D3DERR_INVALIDCALL;
    const UINT bytes = DX11FormatBytes(m_dxgiFormat);
    if (!bytes) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_device->Impl());
    const UINT width = LevelSize(m_width, level), height = LevelSize(m_height, level), depth = LevelSize(m_depth, level);
    if (m_shadow.size() < m_levels) m_shadow.resize(m_levels);
    if (m_shadow[level].empty()) m_shadow[level].assign(static_cast<size_t>(width) * height * depth * bytes, 0);
    locked->RowPitch = width * bytes;
    locked->SlicePitch = width * height * bytes;
    locked->pBits = m_shadow[level].data();
    return D3D_OK;
}

HRESULT DX11VolumeTexture::UnlockBox(UINT level)
{
    if (level >= m_levels || level >= m_shadow.size() || m_shadow[level].empty()) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_device->Impl());
    const UINT bytes = DX11FormatBytes(m_dxgiFormat);
    const UINT width = LevelSize(m_width, level), height = LevelSize(m_height, level);
    m_device->Context()->UpdateSubresource(m_resource.Get(), level, nullptr, m_shadow[level].data(), width * bytes, width * height * bytes);
    if (m_autoMips && level == 0) GenerateMipSubLevels();
    // Volume textures are filled once; the copy is not needed again.
    std::vector<BYTE>().swap(m_shadow[level]);
    return D3D_OK;
}

// ---------------------------------------------------------------------------
// Surfaces
// ---------------------------------------------------------------------------
DX11Surface::~DX11Surface()
{
    if (m_texture)
    {
        {
            DX11Lock lock(m_texture->Device()->Impl());
            if (m_texture->m_surface == this) m_texture->m_surface = nullptr; // a newer surface may have taken the place
        }
        m_texture->Release();
    }
}
HRESULT DX11Surface::GetDesc(D3DSURFACE_DESC* desc) { return m_texture->GetLevelDesc(0, desc); }
HRESULT DX11Surface::LockRect(D3DLOCKED_RECT* locked, const RECT* rect, DWORD flags) { return m_texture->LockRect(0, locked, rect, flags); }
HRESULT DX11Surface::UnlockRect() { return m_texture->UnlockRect(0); }

HRESULT DX11Device::UpdateTexture(DX11BaseTexture* source, DX11BaseTexture* dest)
{
    if (!source || !dest || source == dest) return D3DERR_INVALIDCALL;
    if (source->m_dxgiFormat != dest->m_dxgiFormat) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    const UINT levels = dest->m_autoMips ? 1 : min(source->m_levels, dest->m_levels);
    for (UINT level = 0; level < levels; level++)
        m_impl->context->CopySubresourceRegion(dest->m_resource.Get(), level, 0, 0, 0, source->m_resource.Get(), level, nullptr);
    dest->m_shadow.clear();
    dest->m_hasContent = true; // a later lock must read this back, not start from nothing
    if (dest->m_autoMips) dest->GenerateMipSubLevels();
    return D3D_OK;
}

// ---------------------------------------------------------------------------
// Image files
// ---------------------------------------------------------------------------
namespace
{
    struct ComScope
    {
        HRESULT hr;
        ComScope() : hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
        ~ComScope() { if (SUCCEEDED(hr)) CoUninitialize(); }
    };

    // Truevision TGA: true colour, grey and colour-mapped, plain or run-length encoded.
    bool LoadTga(LPCWSTR file, std::vector<DWORD>& pixels, UINT& width, UINT& height)
    {
        FILE* f = nullptr;
        if (_wfopen_s(&f, file, L"rb") || !f) return false;
        std::vector<BYTE> data;
        fseek(f, 0, SEEK_END);
        const long size = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (size > 18 && size < (256 << 20))
        {
            data.resize(size);
            if (fread(data.data(), 1, size, f) != static_cast<size_t>(size)) data.clear();
        }
        fclose(f);
        if (data.size() < 18) return false;
        const BYTE* h = data.data();
        const UINT idLength = h[0], mapType = h[1], type = h[2];
        const UINT mapStart = h[3] | (h[4] << 8), mapLength = h[5] | (h[6] << 8), mapBits = h[7];
        width = h[12] | (h[13] << 8);
        height = h[14] | (h[15] << 8);
        const UINT bits = h[16], descriptor = h[17];
        const bool rle = (type & 8) != 0;
        const UINT kind = type & 7; // 1 mapped, 2 true colour, 3 grey
        if (!width || !height || width > 16384 || height > 16384 || kind < 1 || kind > 3) return false;
        if (kind == 2 && bits != 16 && bits != 24 && bits != 32) return false;
        if (kind != 2 && bits != 8) return false;
        if (kind == 1 && (!mapType || (mapBits != 24 && mapBits != 32))) return false;
        size_t pos = 18 + idLength;
        const BYTE* map = data.data() + pos;
        const UINT mapBytes = mapType ? mapLength * ((mapBits + 7) / 8) : 0;
        pos += mapBytes;
        if (pos > data.size()) return false;
        const UINT bytes = bits / 8;
        auto decode = [&](const BYTE* p) -> DWORD
        {
            if (kind == 3) return 0xFF000000 | (p[0] << 16) | (p[0] << 8) | p[0];
            if (kind == 1)
            {
                const UINT index = p[0] >= mapStart ? p[0] - mapStart : 0;
                if (index >= mapLength) return 0xFF000000;
                const BYTE* c = map + static_cast<size_t>(index) * (mapBits / 8);
                return (mapBits == 32 ? (c[3] << 24) : 0xFF000000) | (c[2] << 16) | (c[1] << 8) | c[0];
            }
            if (bits == 16)
            {
                const UINT v = p[0] | (p[1] << 8);
                const UINT r = (v >> 10) & 31, g = (v >> 5) & 31, b = v & 31;
                return 0xFF000000 | ((r * 255 / 31) << 16) | ((g * 255 / 31) << 8) | (b * 255 / 31);
            }
            return (bits == 32 ? (p[3] << 24) : 0xFF000000) | (p[2] << 16) | (p[1] << 8) | p[0];
        };
        const size_t total = static_cast<size_t>(width) * height;
        std::vector<DWORD> raw(total);
        size_t n = 0;
        if (!rle)
        {
            if (pos + total * bytes > data.size()) return false;
            for (; n < total; n++, pos += bytes) raw[n] = decode(data.data() + pos);
        }
        else
        {
            while (n < total)
            {
                if (pos >= data.size()) return false;
                const BYTE packet = data[pos++];
                const UINT count = (packet & 127) + 1;
                if (packet & 128)
                {
                    if (pos + bytes > data.size()) return false;
                    const DWORD value = decode(data.data() + pos);
                    pos += bytes;
                    for (UINT i = 0; i < count && n < total; i++) raw[n++] = value;
                }
                else
                {
                    if (pos + static_cast<size_t>(count) * bytes > data.size()) return false;
                    for (UINT i = 0; i < count && n < total; i++, pos += bytes) raw[n++] = decode(data.data() + pos);
                }
            }
        }
        // 32-bit files that declare no alpha bits often carry an empty alpha channel.
        if (kind == 2 && bits == 32 && !(descriptor & 15))
        {
            bool anyAlpha = false;
            for (DWORD v : raw) if (v >> 24) { anyAlpha = true; break; }
            if (!anyAlpha) for (DWORD& v : raw) v |= 0xFF000000;
        }
        const bool topDown = (descriptor & 0x20) != 0, rightToLeft = (descriptor & 0x10) != 0;
        pixels.resize(total);
        for (UINT y = 0; y < height; y++)
        {
            const DWORD* row = raw.data() + static_cast<size_t>(topDown ? y : height - 1 - y) * width;
            DWORD* out = pixels.data() + static_cast<size_t>(y) * width;
            for (UINT x = 0; x < width; x++) out[x] = row[rightToLeft ? width - 1 - x : x];
        }
        return true;
    }

    // DirectDraw Surface: the first image of the file, uncompressed (any bit
    // masks up to 32 bits) or DXT1/DXT3/DXT5. The Windows decoder reads only the
    // DXT kinds, and only from Windows 8.1 on.
    bool LoadDds(LPCWSTR file, std::vector<DWORD>& pixels, UINT& width, UINT& height)
    {
        FILE* f = nullptr;
        if (_wfopen_s(&f, file, L"rb") || !f) return false;
        std::vector<BYTE> data;
        fseek(f, 0, SEEK_END);
        const long size = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (size > 128 && size < (512 << 20))
        {
            data.resize(size);
            if (fread(data.data(), 1, size, f) != static_cast<size_t>(size)) data.clear();
        }
        fclose(f);
        if (data.size() <= 128 || memcmp(data.data(), "DDS ", 4) != 0) return false;
        auto field = [&](size_t at) { DWORD v; memcpy(&v, data.data() + at, 4); return v; };
        if (field(4) != 124 || field(76) != 32) return false;
        height = field(12);
        width = field(16);
        if (!width || !height || width > 16384 || height > 16384) return false;
        const DWORD kind = field(80), fourCC = field(84), bits = field(88);
        const DWORD mask[4] = { field(92), field(96), field(100), field(104) }; // red, green, blue, alpha
        const BYTE* source = data.data() + 128;
        const size_t available = data.size() - 128;
        const size_t total = static_cast<size_t>(width) * height;

        if (kind & 4) // a four-character code
        {
            const bool dxt1 = fourCC == MAKEFOURCC('D', 'X', 'T', '1');
            const bool dxt3 = fourCC == MAKEFOURCC('D', 'X', 'T', '2') || fourCC == MAKEFOURCC('D', 'X', 'T', '3');
            const bool dxt5 = fourCC == MAKEFOURCC('D', 'X', 'T', '4') || fourCC == MAKEFOURCC('D', 'X', 'T', '5');
            if (!dxt1 && !dxt3 && !dxt5) return false;
            const UINT across = (width + 3) / 4, down = (height + 3) / 4;
            const size_t blockBytes = dxt1 ? 8 : 16;
            if (static_cast<size_t>(across) * down * blockBytes > available) return false;
            pixels.assign(total, 0);
            for (UINT by = 0; by < down; by++)
            {
                for (UINT bx = 0; bx < across; bx++)
                {
                    const BYTE* block = source + (static_cast<size_t>(by) * across + bx) * blockBytes;
                    const BYTE* colour = dxt1 ? block : block + 8;
                    const UINT c0 = colour[0] | (colour[1] << 8), c1 = colour[2] | (colour[3] << 8);
                    DWORD palette[4];
                    auto expand = [](UINT c) -> DWORD
                    {
                        const UINT r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
                        return 0xFF000000 | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
                    };
                    auto mix = [](DWORD a, DWORD b, UINT wa, UINT wb) -> DWORD
                    {
                        DWORD out = 0xFF000000;
                        for (int shift = 0; shift < 24; shift += 8)
                            out |= ((((a >> shift) & 255) * wa + ((b >> shift) & 255) * wb) / (wa + wb)) << shift;
                        return out;
                    };
                    palette[0] = expand(c0);
                    palette[1] = expand(c1);
                    if (!dxt1 || c0 > c1)
                    {
                        palette[2] = mix(palette[0], palette[1], 2, 1);
                        palette[3] = mix(palette[0], palette[1], 1, 2);
                    }
                    else
                    {
                        palette[2] = mix(palette[0], palette[1], 1, 1);
                        palette[3] = 0; // transparent black
                    }
                    BYTE alpha[8] = {};
                    ULONGLONG alphaBits = 0;
                    if (dxt5)
                    {
                        alpha[0] = block[0];
                        alpha[1] = block[1];
                        for (int i = 2; i < 8; i++)
                        {
                            if (alpha[0] > alpha[1]) alpha[i] = static_cast<BYTE>(((8 - i) * alpha[0] + (i - 1) * alpha[1]) / 7);
                            else alpha[i] = i < 6 ? static_cast<BYTE>(((6 - i) * alpha[0] + (i - 1) * alpha[1]) / 5) : (i == 6 ? 0 : 255);
                        }
                        for (int i = 0; i < 6; i++) alphaBits |= static_cast<ULONGLONG>(block[2 + i]) << (8 * i);
                    }
                    else if (dxt3)
                    {
                        memcpy(&alphaBits, block, 8);
                    }
                    const DWORD indices = colour[4] | (colour[5] << 8) | (colour[6] << 16) | (static_cast<DWORD>(colour[7]) << 24);
                    for (UINT py = 0; py < 4; py++)
                    {
                        for (UINT px = 0; px < 4; px++)
                        {
                            const UINT x = bx * 4 + px, y = by * 4 + py, n = py * 4 + px;
                            if (x >= width || y >= height) continue;
                            DWORD pixel = palette[(indices >> (2 * n)) & 3];
                            if (dxt5) pixel = (pixel & 0x00FFFFFF) | (static_cast<DWORD>(alpha[(alphaBits >> (3 * n)) & 7]) << 24);
                            else if (dxt3) pixel = (pixel & 0x00FFFFFF) | (static_cast<DWORD>(((alphaBits >> (4 * n)) & 15) * 17) << 24);
                            pixels[static_cast<size_t>(y) * width + x] = pixel;
                        }
                    }
                }
            }
            return true;
        }

        // Uncompressed: each channel is where its bit mask says.
        if (bits != 8 && bits != 16 && bits != 24 && bits != 32) return false;
        const UINT bytes = bits / 8;
        if (total * bytes > available) return false;
        const bool luminance = (kind & 0x20000) != 0 || (!(kind & 0x40) && !(kind & 2)); // grey, in the red mask
        const bool hasAlpha = (kind & 1) != 0 && mask[3] != 0;
        const bool alphaOnly = (kind & 2) != 0 && !(kind & 0x40) && !luminance;
        auto channel = [](DWORD value, DWORD m) -> DWORD
        {
            if (!m) return 0;
            DWORD shift = 0;
            while (!((m >> shift) & 1)) shift++;
            const DWORD top = m >> shift;
            return top ? static_cast<DWORD>(static_cast<ULONGLONG>((value & m) >> shift) * 255 / top) : 0;
        };
        pixels.resize(total);
        for (size_t n = 0; n < total; n++)
        {
            DWORD value = 0;
            memcpy(&value, source + n * bytes, bytes);
            DWORD r, g, b, a = hasAlpha ? channel(value, mask[3]) : 255;
            if (alphaOnly) { r = g = b = 255; a = channel(value, mask[3] ? mask[3] : 0xFF); }
            else if (luminance) r = g = b = channel(value, mask[0] ? mask[0] : 0xFF);
            else { r = channel(value, mask[0]); g = channel(value, mask[1]); b = channel(value, mask[2]); }
            pixels[n] = (a << 24) | (r << 16) | (g << 8) | b;
        }
        return true;
    }

    // JPEG files go through the decoder that matches the Direct3D 9 path pixel for pixel
    // (see dx11jpeg.h). A file it does not handle is left to WIC.
    bool LoadJpeg(LPCWSTR file, std::vector<DWORD>& pixels, UINT& width, UINT& height)
    {
        FILE* in = nullptr;
        if (_wfopen_s(&in, file, L"rb") || !in) return false;
        std::vector<uint8_t> data;
        BYTE start[2] = {};
        bool read = fread(start, 1, 2, in) == 2 && start[0] == 0xFF && start[1] == 0xD8; // a JPEG, whatever its name says
        if (read)
        {
            _fseeki64(in, 0, SEEK_END);
            const __int64 size = _ftelli64(in);
            _fseeki64(in, 0, SEEK_SET);
            read = size > 2 && size <= 256ll * 1024 * 1024;
            if (read)
            {
                data.resize(static_cast<size_t>(size));
                read = fread(data.data(), 1, data.size(), in) == data.size();
            }
        }
        fclose(in);
        if (!read) return false;
        std::vector<uint32_t> decoded;
        unsigned w = 0, h = 0;
        if (!DX11DecodeJpeg(data.data(), data.size(), decoded, w, h) || !w || !h || w > 16384 || h > 16384) return false;
        width = w;
        height = h;
        pixels.assign(decoded.begin(), decoded.end());
        return true;
    }

    bool LoadWic(LPCWSTR file, std::vector<DWORD>& pixels, UINT& width, UINT& height)
    {
        ComScope com;
        ComPtr<IWICImagingFactory> factory;
        if (FAILED(CoCreateInstance(kWicFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return false;
        ComPtr<IWICBitmapDecoder> decoder;
        if (FAILED(factory->CreateDecoderFromFilename(file, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder))) return false;
        ComPtr<IWICBitmapFrameDecode> frame;
        if (FAILED(decoder->GetFrame(0, &frame))) return false;
        ComPtr<IWICFormatConverter> converter;
        if (FAILED(factory->CreateFormatConverter(&converter)) ||
            FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
            return false;
        if (FAILED(converter->GetSize(&width, &height)) || !width || !height || width > 16384 || height > 16384) return false;
        pixels.resize(static_cast<size_t>(width) * height);
        return SUCCEEDED(converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(pixels.size() * 4), reinterpret_cast<BYTE*>(pixels.data())));
    }
}

HRESULT DX9CreateTextureFromFile(DX11Device* device, LPCWSTR file, D3DCOLOR colorKey, D3DXIMAGE_INFO* info, DX11Texture** texture); // dx9backend.cpp

HRESULT DX11CreateTextureFromFileW(DX11Device* device, LPCWSTR file, D3DCOLOR colorKey, D3DXIMAGE_INFO* info, DX11Texture** texture)
{
    if (!device || !file || !texture) return D3DERR_INVALIDCALL;
    *texture = nullptr;
    if (DX9LegacyActive()) return DX9CreateTextureFromFile(device, file, colorKey, info, texture);
    std::vector<DWORD> pixels;
    UINT width = 0, height = 0;
    const size_t length = wcslen(file);
    const bool tga = length > 4 && _wcsicmp(file + length - 4, L".tga") == 0;
    const bool dds = length > 4 && _wcsicmp(file + length - 4, L".dds") == 0;
    try
    {
        if (!(tga && LoadTga(file, pixels, width, height)) && !(dds && LoadDds(file, pixels, width, height)) &&
            !(!tga && !dds && LoadJpeg(file, pixels, width, height)) &&
            !LoadWic(file, pixels, width, height) && !(!tga && LoadTga(file, pixels, width, height)))
            return D3DERR_NOTFOUND;
    }
    catch (const std::bad_alloc&)
    {
        return E_OUTOFMEMORY; // an image too large to hold in memory
    }
    if (colorKey)
    {
        // Pixels of the key colour become transparent black.
        for (DWORD& pixel : pixels) if (pixel == colorKey) pixel = 0;
    }
    D3DCAPS9 caps = {};
    device->GetDeviceCaps(&caps);
    if (width > caps.MaxTextureWidth || height > caps.MaxTextureHeight) return D3DERR_INVALIDCALL;

    DX11Texture* t = nullptr;
    HRESULT hr = device->CreateTexture(width, height, 0, D3DUSAGE_AUTOGENMIPMAP, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr);
    if (FAILED(hr)) return hr;
    D3DLOCKED_RECT locked = {};
    hr = t->LockRect(0, &locked, nullptr, D3DLOCK_DISCARD);
    if (SUCCEEDED(hr))
    {
        for (UINT y = 0; y < height; y++)
            memcpy(static_cast<BYTE*>(locked.pBits) + static_cast<size_t>(y) * locked.Pitch, pixels.data() + static_cast<size_t>(y) * width, width * 4);
        hr = t->UnlockRect(0);
    }
    if (FAILED(hr))
    {
        t->Release();
        return hr;
    }
    t->DropCpuCopy(); // read back on demand instead of keeping every image twice
    if (info)
    {
        info->Width = width;
        info->Height = height;
        info->Depth = 1;
        info->MipLevels = t->GetLevelCount();
        info->Format = D3DFMT_A8R8G8B8;
    }
    *texture = t;
    return D3D_OK;
}

static HRESULT WritePng(LPCWSTR file, UINT width, UINT height, UINT pitch, std::vector<BYTE>& pixels, bool alpha);
HRESULT DX9ReadSurface(DX11Surface* surface, std::vector<BYTE>& pixels, UINT& width, UINT& height, UINT& pitch, bool& alpha); // dx9backend.cpp

HRESULT DX11SaveSurfaceToFileW(LPCWSTR file, int, DX11Surface* surface)
{
    if (!file || !surface) return D3DERR_INVALIDCALL;
    if (DX11UsingDirect3D9())
    {
        std::vector<BYTE> pixels;
        UINT width = 0, height = 0, pitch = 0;
        bool alpha = false;
        const HRESULT hr = DX9ReadSurface(surface, pixels, width, height, pitch, alpha);
        return FAILED(hr) ? hr : WritePng(file, width, height, pitch, pixels, alpha);
    }
    if (!surface->Texture()) return D3DERR_INVALIDCALL;
    DX11Texture* texture = surface->Texture();
    DX11Device* device = texture->Device();
    const UINT width = texture->Width(), height = texture->Height();

    // Anything that is not plain 8-bit BGR is converted on the GPU first.
    DX11Texture* converted = nullptr;
    if (texture->DxgiFormat() != DXGI_FORMAT_B8G8R8A8_UNORM && texture->DxgiFormat() != DXGI_FORMAT_B8G8R8X8_UNORM)
    {
        DX11Surface* target = nullptr;
        HRESULT hr = device->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &converted, nullptr);
        if (SUCCEEDED(hr)) hr = converted->GetSurfaceLevel(0, &target);
        if (SUCCEEDED(hr)) hr = device->StretchRect(surface, nullptr, target, nullptr, D3DTEXF_POINT);
        if (target) target->Release();
        if (FAILED(hr))
        {
            if (converted) converted->Release();
            return hr;
        }
        texture = converted;
    }
    const bool alpha = texture->DxgiFormat() == DXGI_FORMAT_B8G8R8A8_UNORM;
    std::vector<BYTE> pixels;
    UINT pitch = 0;
    HRESULT hr;
    {
        DX11Lock lock(device->Impl());
        hr = texture->ReadBack(0, pixels, pitch);
    }
    if (converted) converted->Release();
    if (FAILED(hr)) return hr;
    return WritePng(file, width, height, pitch, pixels, alpha);
}

static HRESULT WritePng(LPCWSTR file, UINT width, UINT height, UINT pitch, std::vector<BYTE>& pixels, bool alpha)
{
    HRESULT hr = S_OK;
    ComScope com;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<IWICFormatConverter> converter;
    WICPixelFormatGUID format = alpha ? GUID_WICPixelFormat32bppBGRA : GUID_WICPixelFormat24bppBGR;
    hr = CoCreateInstance(kWicFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr)) hr = factory->CreateBitmapFromMemory(width, height, alpha ? GUID_WICPixelFormat32bppBGRA : GUID_WICPixelFormat32bppBGR,
        pitch, static_cast<UINT>(pixels.size()), pixels.data(), &bitmap);
    if (SUCCEEDED(hr)) hr = factory->CreateStream(&stream);
    if (SUCCEEDED(hr)) hr = stream->InitializeFromFilename(file, GENERIC_WRITE);
    if (SUCCEEDED(hr)) hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
    if (SUCCEEDED(hr)) hr = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
    if (SUCCEEDED(hr)) hr = encoder->CreateNewFrame(&frame, nullptr);
    if (SUCCEEDED(hr)) hr = frame->Initialize(nullptr);
    if (SUCCEEDED(hr)) hr = frame->SetSize(width, height);
    if (SUCCEEDED(hr)) hr = frame->SetPixelFormat(&format);
    if (SUCCEEDED(hr)) hr = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(hr)) hr = converter->Initialize(bitmap.Get(), format, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(hr)) hr = frame->WriteSource(converter.Get(), nullptr);
    if (SUCCEEDED(hr)) hr = frame->Commit();
    if (SUCCEEDED(hr)) hr = encoder->Commit();
    return hr;
}
