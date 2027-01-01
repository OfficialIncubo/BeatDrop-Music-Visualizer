/*
  BeatDrop rendering layer: the Direct3D 9 backend.

  The layer's public classes (dx11gfx.h) keep the Direct3D 9 drawing model, so
  on Direct3D 9 nearly every call is handed straight to the real device. The
  classes here derive from the layer's classes and override their methods.

  With the D3DX libraries present this is the legacy path: shaders are compiled
  by D3DX with the legacy compiler and image files are loaded by D3DX, as in the
  original program (dx9legacy.cpp holds those calls). Without them, shaders are
  compiled by the same compiler as the Direct3D 11 backend (see dx11shader.cpp)
  for a Direct3D 9 target. Either way a shader's constants are read from the
  table the compiler stores in the bytecode.
*/
#include <d3d9.h>
#include "dx11gfx.h"
#include "dx9legacy.h"
#include <map>

void DX9SetPixelShader3(bool supported); // dx11shader.cpp: lets failed model 2 shaders try model 3
#include <mutex>

using Microsoft::WRL::ComPtr;

void DX11Log(const char* format, ...);
void DX11DumpFrame(DX11Device* device);

// ---------------------------------------------------------------------------
// Renderer choice
// ---------------------------------------------------------------------------
static int g_renderer = DX11_RENDERER_D3D11;
void DX11SetRenderer(int renderer) { g_renderer = renderer == DX11_RENDERER_D3D9 ? DX11_RENDERER_D3D9 : DX11_RENDERER_D3D11; }
int DX11GetRenderer() { return g_renderer; }
// The number goes up whenever the source fixes in dx11shader.cpp change what a shader
// compiles to, so that older cached results are not picked up again.
// The legacy Direct3D 9 path keeps the original program's extension: its cached shaders are the same.
const char* DX11ShaderCacheExtension() { return DX9LegacyActive() ? "shader" : g_renderer == DX11_RENDERER_D3D9 ? "dx9shader3" : "dx11shader12"; }

namespace
{
// Each wrapper leaves its address on the Direct3D object it wraps, so that an
// object the device hands back (the bound texture, the render target) can be
// matched to the wrapper the application already holds.
// {6B1D7A52-3C0E-4E0B-9A54-2F0D6C5E1B11}
const GUID kWrapper = { 0x6b1d7a52, 0x3c0e, 0x4e0b, { 0x9a, 0x54, 0x2f, 0x0d, 0x6c, 0x5e, 0x1b, 0x11 } };

// Direct3D 9Ex wants the display mode spelled out for exclusive full screen, and
// none for a window.
D3DDISPLAYMODEEX* FullscreenMode(const D3DPRESENT_PARAMETERS& pp, D3DDISPLAYMODEEX& mode)
{
    if (pp.Windowed) return nullptr;
    mode = {};
    mode.Size = sizeof(mode);
    mode.Width = pp.BackBufferWidth;
    mode.Height = pp.BackBufferHeight;
    mode.RefreshRate = pp.FullScreen_RefreshRateInHz;
    mode.Format = pp.BackBufferFormat;
    mode.ScanLineOrdering = D3DSCANLINEORDERING_PROGRESSIVE;
    return &mode;
}

template <class T, class R> T* WrapperOf(R* raw)
{
    if (!raw) return nullptr;
    T* wrapper = nullptr;
    DWORD size = sizeof(wrapper);
    return SUCCEEDED(raw->GetPrivateData(kWrapper, &wrapper, &size)) && size == sizeof(wrapper) ? wrapper : nullptr;
}
template <class R> void Remember(R* raw, void* wrapper) { raw->SetPrivateData(kWrapper, &wrapper, sizeof(wrapper), 0); }
template <class R> void Forget(R* raw) { if (raw) raw->FreePrivateData(kWrapper); }
// Held while a wrapper is looked up or removed, so that one being destroyed on
// another thread is neither handed out again nor allowed to erase its successor.
std::mutex g_wrapperLock;

class NineDevice;
class NineTexture;

class NineSurface : public DX11Surface
{
public:
    NineSurface(IDirect3DSurface9* surface, NineTexture* owner, UINT level);
    ~NineSurface() override;
    HRESULT GetDesc(D3DSURFACE_DESC* desc) override { return desc ? raw->GetDesc(desc) : D3DERR_INVALIDCALL; }
    HRESULT LockRect(D3DLOCKED_RECT* locked, const RECT* rect, DWORD flags) override;
    HRESULT UnlockRect() override;
    ComPtr<IDirect3DSurface9> raw;
    NineTexture* owner = nullptr; // the texture this is a level of; holds a reference
    UINT level = 0;
};

// The wrapper for a surface, new if the application holds none. Takes over the caller's reference to `raw`.
NineSurface* SurfaceFor(IDirect3DSurface9* raw, NineTexture* owner = nullptr, UINT level = 0)
{
    if (!raw) return nullptr;
    std::lock_guard<std::mutex> lock(g_wrapperLock);
    NineSurface* known = WrapperOf<NineSurface>(raw);
    if (known && known->TryAddRef())
    {
        raw->Release();
        return known;
    }
    NineSurface* made = new NineSurface(raw, owner, level);
    raw->Release();
    return made;
}

// Direct3D 9Ex has no managed pool, and a plain texture in video memory cannot
// be locked. Such a texture gets a twin in system memory: locks go to the twin
// and unlocking copies it across.
class NineTexture : public DX11Texture
{
public:
    NineTexture(NineDevice* device, IDirect3DTexture9* texture, DWORD usage, D3DPOOL pool);
    ~NineTexture() override
    {
        std::lock_guard<std::mutex> lock(g_wrapperLock);
        if (WrapperOf<DX11BaseTexture>(raw.Get()) == static_cast<DX11BaseTexture*>(this)) Forget(raw.Get());
    }
    HRESULT GetLevelDesc(UINT level, D3DSURFACE_DESC* desc) override { return desc ? raw->GetLevelDesc(level, desc) : D3DERR_INVALIDCALL; }
    HRESULT GetSurfaceLevel(UINT level, DX11Surface** surface) override
    {
        if (!surface) return D3DERR_INVALIDCALL;
        *surface = nullptr;
        IDirect3DSurface9* s = nullptr;
        const HRESULT hr = raw->GetSurfaceLevel(level, &s);
        if (SUCCEEDED(hr)) *surface = SurfaceFor(s, this, level);
        return hr;
    }
    HRESULT LockRect(UINT level, D3DLOCKED_RECT* locked, const RECT* rect, DWORD flags) override;
    HRESULT UnlockRect(UINT level) override;
    HRESULT ReadBack(UINT, std::vector<BYTE>&, UINT&) override { return E_NOTIMPL; }
    void GenerateMipSubLevels() override { raw->GenerateMipSubLevels(); }
    // The twin is the only copy a later lock could start from (a plain texture in
    // video memory cannot be read back), so it is kept, as the managed pool did.
    void DropCpuCopy() override {}
    NineDevice* nine;
    ComPtr<IDirect3DTexture9> raw;
    ComPtr<IDirect3DTexture9> twin;
    bool direct;        // locks go straight to the texture
    bool target;        // a render target: locked through a copy read back from the GPU
    bool readOnlyLock = false;
};

class NineVolumeTexture : public DX11VolumeTexture
{
public:
    ~NineVolumeTexture() override
    {
        std::lock_guard<std::mutex> lock(g_wrapperLock);
        if (WrapperOf<DX11BaseTexture>(raw.Get()) == static_cast<DX11BaseTexture*>(this)) Forget(raw.Get());
    }
    HRESULT LockBox(UINT level, D3DLOCKED_BOX* locked, const void* box, DWORD flags) override
    {
        return locked ? raw->LockBox(level, locked, static_cast<const D3DBOX*>(box), flags) : D3DERR_INVALIDCALL;
    }
    HRESULT UnlockBox(UINT level) override { return raw->UnlockBox(level); }
    void GenerateMipSubLevels() override { raw->GenerateMipSubLevels(); }
    void DropCpuCopy() override {}
    void SetUp(DX11Device* device, DWORD usage, D3DFORMAT format, UINT width, UINT height, UINT depth)
    {
        m_device = device;
        m_levels = raw->GetLevelCount();
        m_usage = usage;
        m_format = format;
        m_width = width;
        m_height = height;
        m_depth = depth;
    }
    ComPtr<IDirect3DVolumeTexture9> raw;
};

IDirect3DBaseTexture9* RawTexture(DX11BaseTexture* texture);

class NinePixelShader : public DX11PixelShader
{
public:
    ~NinePixelShader() override;
    NineDevice* nine = nullptr;
    ComPtr<IDirect3DPixelShader9> raw;
};
class NineVertexShader : public DX11VertexShader
{
public:
    ~NineVertexShader() override;
    NineDevice* nine = nullptr;
    ComPtr<IDirect3DVertexShader9> raw;
};
class NineDeclaration : public DX11VertexDeclaration
{
public:
    ComPtr<IDirect3DVertexDeclaration9> raw;
};
class NineStateBlock : public DX11StateBlock
{
public:
    HRESULT Capture() override { return raw->Capture(); }
    HRESULT Apply() override { return raw->Apply(); }
    ComPtr<IDirect3DStateBlock9> raw;
};
class NineQuery : public DX11Query
{
public:
    HRESULT Issue(DWORD flags) override { return raw->Issue(flags); }
    HRESULT GetData(void* data, DWORD size, DWORD flags) override { return raw->GetData(data, size, flags); }
    ComPtr<IDirect3DQuery9> raw;
};

class NineDevice : public DX11Device
{
public:
    ComPtr<IDirect3D9Ex> d3d;
    ComPtr<IDirect3DDevice9Ex> dev;
    UINT adapter = D3DADAPTER_DEFAULT;
    D3DPRESENT_PARAMETERS pp = {};
    // Shaders cannot carry a note, so the device keeps the list.
    std::mutex shaderLock;
    std::map<IUnknown*, DX11Unknown*> shaders;

    bool IsDirect3D9() const override { return true; }
    HWND Window() const override { return pp.hDeviceWindow; }

    // Frame
    HRESULT BeginScene() override { return dev->BeginScene(); }
    HRESULT EndScene() override { return dev->EndScene(); }
    HRESULT Present(const RECT* source, const RECT* dest, HWND overrideWindow, const void*) override
    {
        DX11DumpFrame(this);
        return dev->Present(source, dest, overrideWindow, nullptr);
    }
    HRESULT Reset(D3DPRESENT_PARAMETERS* parameters) override
    {
        if (!parameters) return D3DERR_INVALIDCALL;
        D3DDISPLAYMODEEX mode;
        const HRESULT hr = dev->ResetEx(parameters, FullscreenMode(*parameters, mode));
        if (SUCCEEDED(hr)) pp = *parameters;
        return hr;
    }
    HRESULT TestCooperativeLevel() override { return dev->TestCooperativeLevel(); }
    HRESULT GetDeviceCaps(D3DCAPS9* caps) override { return caps ? dev->GetDeviceCaps(caps) : D3DERR_INVALIDCALL; }
    HRESULT GetPresentParameters(D3DPRESENT_PARAMETERS* parameters) override
    {
        if (!parameters) return D3DERR_INVALIDCALL;
        *parameters = pp;
        return D3D_OK;
    }
    HRESULT GetAdapterIdentifier(D3DADAPTER_IDENTIFIER9* identifier) override
    {
        return identifier ? d3d->GetAdapterIdentifier(adapter, 0, identifier) : D3DERR_INVALIDCALL;
    }
    HRESULT GetAdapterDisplayMode(D3DDISPLAYMODE* mode) override { return mode ? d3d->GetAdapterDisplayMode(adapter, mode) : D3DERR_INVALIDCALL; }
    HMONITOR GetAdapterMonitor() override { return d3d->GetAdapterMonitor(adapter); }
    void Flush() override {}

    // State
    HRESULT SetRenderState(D3DRENDERSTATETYPE state, DWORD value) override { return dev->SetRenderState(state, value); }
    HRESULT GetRenderState(D3DRENDERSTATETYPE state, DWORD* value) override { return dev->GetRenderState(state, value); }
    HRESULT SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value) override { return dev->SetTextureStageState(stage, type, value); }
    HRESULT GetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD* value) override { return dev->GetTextureStageState(stage, type, value); }
    HRESULT SetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD value) override { return dev->SetSamplerState(sampler, type, value); }
    HRESULT GetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD* value) override { return dev->GetSamplerState(sampler, type, value); }
    HRESULT SetTexture(DWORD stage, DX11BaseTexture* texture) override { return dev->SetTexture(stage, RawTexture(texture)); }
    HRESULT GetTexture(DWORD stage, DX11BaseTexture** texture) override
    {
        if (!texture) return D3DERR_INVALIDCALL;
        *texture = nullptr;
        ComPtr<IDirect3DBaseTexture9> raw;
        const HRESULT hr = dev->GetTexture(stage, &raw);
        if (FAILED(hr) || !raw) return hr;
        std::lock_guard<std::mutex> lock(g_wrapperLock);
        DX11BaseTexture* known = WrapperOf<DX11BaseTexture>(raw.Get());
        if (known && known->TryAddRef()) *texture = known;
        return D3D_OK;
    }
    HRESULT SetFVF(DWORD fvf) override { return dev->SetFVF(fvf); }
    HRESULT SetVertexDeclaration(DX11VertexDeclaration* declaration) override
    {
        return dev->SetVertexDeclaration(declaration ? static_cast<NineDeclaration*>(declaration)->raw.Get() : nullptr);
    }
    HRESULT SetVertexShader(DX11VertexShader* shader) override
    {
        return dev->SetVertexShader(shader ? static_cast<NineVertexShader*>(shader)->raw.Get() : nullptr);
    }
    HRESULT GetVertexShader(DX11VertexShader** shader) override
    {
        if (!shader) return D3DERR_INVALIDCALL;
        ComPtr<IDirect3DVertexShader9> raw;
        const HRESULT hr = dev->GetVertexShader(&raw);
        *shader = static_cast<DX11VertexShader*>(static_cast<NineVertexShader*>(Known(raw.Get())));
        return hr;
    }
    HRESULT SetPixelShader(DX11PixelShader* shader) override
    {
        return dev->SetPixelShader(shader ? static_cast<NinePixelShader*>(shader)->raw.Get() : nullptr);
    }
    HRESULT GetPixelShader(DX11PixelShader** shader) override
    {
        if (!shader) return D3DERR_INVALIDCALL;
        ComPtr<IDirect3DPixelShader9> raw;
        const HRESULT hr = dev->GetPixelShader(&raw);
        *shader = static_cast<DX11PixelShader*>(static_cast<NinePixelShader*>(Known(raw.Get())));
        return hr;
    }
    HRESULT SetPixelShaderConstantF(UINT start, const float* data, UINT vectors) override { return dev->SetPixelShaderConstantF(start, data, vectors); }
    HRESULT GetPixelShaderConstantF(UINT start, float* data, UINT vectors) override { return dev->GetPixelShaderConstantF(start, data, vectors); }
    HRESULT SetVertexShaderConstantF(UINT start, const float* data, UINT vectors) override { return dev->SetVertexShaderConstantF(start, data, vectors); }
    HRESULT SetTransform(D3DTRANSFORMSTATETYPE state, const DX11Matrix* matrix) override
    {
        return matrix ? dev->SetTransform(state, reinterpret_cast<const D3DMATRIX*>(matrix)) : D3DERR_INVALIDCALL;
    }
    HRESULT GetTransform(D3DTRANSFORMSTATETYPE state, DX11Matrix* matrix) override
    {
        return matrix ? dev->GetTransform(state, reinterpret_cast<D3DMATRIX*>(matrix)) : D3DERR_INVALIDCALL;
    }
    HRESULT SetViewport(const D3DVIEWPORT9* viewport) override { return dev->SetViewport(viewport); }
    HRESULT GetViewport(D3DVIEWPORT9* viewport) override { return dev->GetViewport(viewport); }
    HRESULT SetScissorRect(const RECT* rect) override { return dev->SetScissorRect(rect); }
    HRESULT SetRenderTarget(DWORD index, DX11Surface* target) override
    {
        return dev->SetRenderTarget(index, target ? static_cast<NineSurface*>(target)->raw.Get() : nullptr);
    }
    HRESULT GetRenderTarget(DWORD index, DX11Surface** target) override
    {
        if (!target) return D3DERR_INVALIDCALL;
        *target = nullptr;
        IDirect3DSurface9* raw = nullptr;
        const HRESULT hr = dev->GetRenderTarget(index, &raw);
        if (SUCCEEDED(hr)) *target = SurfaceFor(raw);
        return hr;
    }
    HRESULT SetDepthStencilSurface(DX11Surface* surface) override
    {
        return dev->SetDepthStencilSurface(surface ? static_cast<NineSurface*>(surface)->raw.Get() : nullptr);
    }
    HRESULT GetDepthStencilSurface(DX11Surface** surface) override
    {
        if (!surface) return D3DERR_INVALIDCALL;
        *surface = nullptr;
        IDirect3DSurface9* raw = nullptr;
        const HRESULT hr = dev->GetDepthStencilSurface(&raw);
        if (SUCCEEDED(hr)) *surface = SurfaceFor(raw);
        return hr;
    }
    HRESULT GetBackBuffer(UINT chain, UINT buffer, int type, DX11Surface** surface) override
    {
        if (!surface) return D3DERR_INVALIDCALL;
        *surface = nullptr;
        IDirect3DSurface9* raw = nullptr;
        const HRESULT hr = dev->GetBackBuffer(chain, buffer, static_cast<D3DBACKBUFFER_TYPE>(type), &raw);
        if (SUCCEEDED(hr)) *surface = SurfaceFor(raw);
        return hr;
    }
    HRESULT CreateStateBlock(int type, DX11StateBlock** block) override
    {
        if (!block) return D3DERR_INVALIDCALL;
        *block = nullptr;
        ComPtr<IDirect3DStateBlock9> raw;
        const HRESULT hr = dev->CreateStateBlock(static_cast<D3DSTATEBLOCKTYPE>(type), &raw);
        if (FAILED(hr)) return hr;
        NineStateBlock* made = new NineStateBlock();
        made->raw = raw;
        *block = made;
        return D3D_OK;
    }
    HRESULT BeginStateBlock() override { return dev->BeginStateBlock(); }
    HRESULT EndStateBlock(DX11StateBlock** block) override
    {
        ComPtr<IDirect3DStateBlock9> raw;
        const HRESULT hr = dev->EndStateBlock(&raw);
        if (!block) return D3DERR_INVALIDCALL;
        *block = nullptr;
        if (FAILED(hr)) return hr;
        NineStateBlock* made = new NineStateBlock();
        made->raw = raw;
        *block = made;
        return D3D_OK;
    }
    // A constant's "offset" is its register number times sixteen here.
    void SetConstantBytes(bool vertex, UINT offset, const void* data, UINT bytes) override
    {
        if (!data || !bytes) return;
        float padded[16 * 4] = {};
        if (bytes > sizeof(padded)) bytes = sizeof(padded);
        memcpy(padded, data, bytes);
        const UINT vectors = (bytes + 15) / 16;
        if (vertex) dev->SetVertexShaderConstantF(offset / 16, padded, vectors);
        else dev->SetPixelShaderConstantF(offset / 16, padded, vectors);
    }

    // Drawing
    HRESULT Clear(DWORD count, const D3DRECT* rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil) override
    {
        return dev->Clear(count, rects, flags, color, z, stencil);
    }
    HRESULT DrawPrimitiveUP(D3DPRIMITIVETYPE type, UINT primitives, const void* vertices, UINT stride) override
    {
        return dev->DrawPrimitiveUP(type, primitives, vertices, stride);
    }
    HRESULT DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE type, UINT minVertex, UINT vertexCount, UINT primitives,
        const void* indices, D3DFORMAT indexFormat, const void* vertices, UINT stride) override
    {
        return dev->DrawIndexedPrimitiveUP(type, minVertex, vertexCount, primitives, indices, indexFormat, vertices, stride);
    }
    HRESULT StretchRect(DX11Surface* source, const RECT* sourceRect, DX11Surface* dest, const RECT* destRect, D3DTEXTUREFILTERTYPE filter) override
    {
        if (!source || !dest) return D3DERR_INVALIDCALL;
        return dev->StretchRect(static_cast<NineSurface*>(source)->raw.Get(), sourceRect, static_cast<NineSurface*>(dest)->raw.Get(), destRect, filter);
    }
    HRESULT GetRenderTargetData(DX11Surface* target, DX11Surface* dest) override
    {
        if (!target || !dest) return D3DERR_INVALIDCALL;
        return dev->GetRenderTargetData(static_cast<NineSurface*>(target)->raw.Get(), static_cast<NineSurface*>(dest)->raw.Get());
    }
    HRESULT UpdateTexture(DX11BaseTexture* source, DX11BaseTexture* dest) override
    {
        return dev->UpdateTexture(RawTexture(source), RawTexture(dest));
    }

    // Resources
    HRESULT CreateTexture(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, DX11Texture** texture, HANDLE* shared) override
    {
        if (!texture) return D3DERR_INVALIDCALL;
        *texture = nullptr;
        const D3DPOOL realPool = pool == D3DPOOL_MANAGED ? D3DPOOL_DEFAULT : pool;
        ComPtr<IDirect3DTexture9> raw;
        const HRESULT hr = dev->CreateTexture(width, height, levels, usage, format, realPool, &raw, shared);
        if (FAILED(hr)) return hr;
        *texture = new NineTexture(this, raw.Get(), usage, realPool);
        return D3D_OK;
    }
    HRESULT CreateVolumeTexture(UINT width, UINT height, UINT depth, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool,
        DX11VolumeTexture** texture, HANDLE* shared) override
    {
        if (!texture) return D3DERR_INVALIDCALL;
        *texture = nullptr;
        ComPtr<IDirect3DVolumeTexture9> raw;
        // No managed pool on Direct3D 9Ex. A managed volume texture is filled by
        // locking it, which the default pool allows only for a dynamic one.
        const bool managed = pool == D3DPOOL_MANAGED;
        const HRESULT hr = dev->CreateVolumeTexture(width, height, depth, levels, managed ? (usage | D3DUSAGE_DYNAMIC) : usage, format,
            managed ? D3DPOOL_DEFAULT : pool, &raw, shared);
        if (FAILED(hr)) return hr;
        NineVolumeTexture* made = new NineVolumeTexture();
        made->raw = raw;
        made->SetUp(this, usage, format, width, height, depth);
        {
            std::lock_guard<std::mutex> lock(g_wrapperLock);
            Remember(raw.Get(), static_cast<DX11BaseTexture*>(made));
        }
        *texture = made;
        return D3D_OK;
    }
    HRESULT CreateRenderTarget(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE samples, DWORD quality, BOOL lockable,
        DX11Surface** surface, HANDLE* shared) override
    {
        if (!surface) return D3DERR_INVALIDCALL;
        *surface = nullptr;
        IDirect3DSurface9* raw = nullptr;
        const HRESULT hr = dev->CreateRenderTarget(width, height, format, samples, quality, lockable, &raw, shared);
        if (SUCCEEDED(hr)) *surface = SurfaceFor(raw);
        return hr;
    }
    HRESULT CreateOffscreenPlainSurface(UINT width, UINT height, D3DFORMAT format, D3DPOOL pool, DX11Surface** surface, HANDLE* shared) override
    {
        if (!surface) return D3DERR_INVALIDCALL;
        *surface = nullptr;
        IDirect3DSurface9* raw = nullptr;
        const HRESULT hr = dev->CreateOffscreenPlainSurface(width, height, format, pool == D3DPOOL_MANAGED ? D3DPOOL_DEFAULT : pool, &raw, shared);
        if (SUCCEEDED(hr)) *surface = SurfaceFor(raw);
        return hr;
    }
    HRESULT CreateVertexDeclaration(const D3DVERTEXELEMENT9* elements, DX11VertexDeclaration** declaration) override
    {
        if (!declaration) return D3DERR_INVALIDCALL;
        *declaration = nullptr;
        ComPtr<IDirect3DVertexDeclaration9> raw;
        const HRESULT hr = dev->CreateVertexDeclaration(elements, &raw);
        if (FAILED(hr)) return hr;
        NineDeclaration* made = new NineDeclaration();
        made->raw = raw;
        *declaration = made;
        return D3D_OK;
    }
    HRESULT CreateVertexShader(const DWORD* code, DX11VertexShader** shader) override
    {
        if (!shader) return D3DERR_INVALIDCALL;
        *shader = nullptr;
        ComPtr<IDirect3DVertexShader9> raw;
        const HRESULT hr = dev->CreateVertexShader(code, &raw);
        if (FAILED(hr)) return hr;
        NineVertexShader* made = new NineVertexShader();
        made->nine = this;
        made->raw = raw;
        Note(raw.Get(), made);
        *shader = made;
        return D3D_OK;
    }
    HRESULT CreatePixelShader(const DWORD* code, DX11PixelShader** shader) override
    {
        if (!shader) return D3DERR_INVALIDCALL;
        *shader = nullptr;
        ComPtr<IDirect3DPixelShader9> raw;
        const HRESULT hr = dev->CreatePixelShader(code, &raw);
        if (FAILED(hr)) return hr;
        NinePixelShader* made = new NinePixelShader();
        made->nine = this;
        made->raw = raw;
        Note(raw.Get(), made);
        *shader = made;
        return D3D_OK;
    }
    HRESULT CreateQuery(int type, DX11Query** query) override
    {
        ComPtr<IDirect3DQuery9> raw;
        const HRESULT hr = dev->CreateQuery(static_cast<D3DQUERYTYPE>(type), query ? &raw : nullptr);
        if (!query || FAILED(hr)) return hr;
        NineQuery* made = new NineQuery();
        made->raw = raw;
        *query = made;
        return D3D_OK;
    }

    void Note(IUnknown* raw, DX11Unknown* wrapper)
    {
        std::lock_guard<std::mutex> lock(shaderLock);
        shaders[raw] = wrapper;
    }
    void Drop(IUnknown* raw)
    {
        std::lock_guard<std::mutex> lock(shaderLock);
        shaders.erase(raw);
    }
    // The wrapper of a shader the device reports as bound, with a reference added.
    DX11Unknown* Known(IUnknown* raw)
    {
        if (!raw) return nullptr;
        std::lock_guard<std::mutex> lock(shaderLock);
        auto found = shaders.find(raw);
        if (found == shaders.end()) return nullptr;
        return found->second->TryAddRef() ? found->second : nullptr; // not one that is being destroyed
    }
};

NinePixelShader::~NinePixelShader() { if (nine) nine->Drop(raw.Get()); }
NineVertexShader::~NineVertexShader() { if (nine) nine->Drop(raw.Get()); }

NineSurface::NineSurface(IDirect3DSurface9* surface, NineTexture* texture, UINT textureLevel) : raw(surface), owner(texture), level(textureLevel)
{
    if (owner) owner->AddRef();
    Remember(raw.Get(), this);
}
NineSurface::~NineSurface()
{
    {
        std::lock_guard<std::mutex> lock(g_wrapperLock);
        if (WrapperOf<NineSurface>(raw.Get()) == this) Forget(raw.Get()); // a newer wrapper may have taken the place
    }
    if (owner) owner->Release();
}
HRESULT NineSurface::LockRect(D3DLOCKED_RECT* locked, const RECT* rect, DWORD flags)
{
    if (!locked) return D3DERR_INVALIDCALL;
    return owner ? owner->LockRect(level, locked, rect, flags) : raw->LockRect(locked, rect, flags);
}
HRESULT NineSurface::UnlockRect() { return owner ? owner->UnlockRect(level) : raw->UnlockRect(); }

NineTexture::NineTexture(NineDevice* device, IDirect3DTexture9* texture, DWORD usage, D3DPOOL pool) : nine(device), raw(texture)
{
    D3DSURFACE_DESC desc = {};
    raw->GetLevelDesc(0, &desc);
    m_device = device;
    m_levels = raw->GetLevelCount();
    m_usage = usage;
    m_format = desc.Format;
    m_width = desc.Width;
    m_height = desc.Height;
    m_pool = pool;
    // Direct3D 9 refuses a lock on a render target, so that goes through the twin too.
    target = (usage & D3DUSAGE_RENDERTARGET) != 0;
    direct = !target && (pool != D3DPOOL_DEFAULT || (usage & D3DUSAGE_DYNAMIC) != 0);
    std::lock_guard<std::mutex> lock(g_wrapperLock);
    Remember(raw.Get(), static_cast<DX11BaseTexture*>(this));
}
HRESULT NineTexture::LockRect(UINT level, D3DLOCKED_RECT* locked, const RECT* rect, DWORD flags)
{
    if (!locked) return D3DERR_INVALIDCALL;
    if (direct) return raw->LockRect(level, locked, rect, flags);
    if (target && level != 0) return D3DERR_INVALIDCALL; // only the top level of a render target is read
    if (!twin)
    {
        const HRESULT hr = nine->dev->CreateTexture(m_width, m_height, (target || (m_usage & D3DUSAGE_AUTOGENMIPMAP)) ? 1 : m_levels, 0, m_format,
            D3DPOOL_SYSTEMMEM, &twin, nullptr);
        if (FAILED(hr)) return hr;
    }
    if (target && !(flags & D3DLOCK_DISCARD))
    {
        // What was drawn is only on the GPU: fetch it into the twin first.
        ComPtr<IDirect3DSurface9> from, to;
        HRESULT hr = raw->GetSurfaceLevel(0, &from);
        if (SUCCEEDED(hr)) hr = twin->GetSurfaceLevel(0, &to);
        if (SUCCEEDED(hr)) hr = nine->dev->GetRenderTargetData(from.Get(), to.Get());
        if (FAILED(hr)) return hr;
    }
    readOnlyLock = (flags & D3DLOCK_READONLY) != 0;
    return twin->LockRect(level, locked, rect, flags & D3DLOCK_READONLY);
}
HRESULT NineTexture::UnlockRect(UINT level)
{
    if (direct) return raw->UnlockRect(level);
    if (!twin) return D3DERR_INVALIDCALL;
    HRESULT hr = twin->UnlockRect(level);
    if (SUCCEEDED(hr) && !readOnlyLock)
    {
        if (target)
        {
            ComPtr<IDirect3DSurface9> from, to;
            hr = twin->GetSurfaceLevel(0, &from);
            if (SUCCEEDED(hr)) hr = raw->GetSurfaceLevel(0, &to);
            if (SUCCEEDED(hr)) hr = nine->dev->UpdateSurface(from.Get(), nullptr, to.Get(), nullptr);
        }
        else
        {
            twin->AddDirtyRect(nullptr);
            hr = nine->dev->UpdateTexture(twin.Get(), raw.Get());
        }
    }
    return hr;
}

IDirect3DBaseTexture9* RawTexture(DX11BaseTexture* texture)
{
    if (!texture) return nullptr;
    if (texture->IsVolume()) return static_cast<NineVolumeTexture*>(texture)->raw.Get();
    return static_cast<NineTexture*>(texture)->raw.Get();
}
} // namespace

// ---------------------------------------------------------------------------
// Device creation. `adapterOrdinal` counts display outputs the way the rest of
// the layer does; the Direct3D 9 adapter showing on the same monitor is used.
// ---------------------------------------------------------------------------
HRESULT DX9CreateDevice(HWND window, UINT width, UINT height, UINT adapterOrdinal, DX11Device** out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out = nullptr;
    ComPtr<IDirect3D9Ex> d3d;
    HRESULT hr = Direct3DCreate9Ex(D3D_SDK_VERSION, &d3d);
    if (FAILED(hr)) return hr;

    UINT adapter = D3DADAPTER_DEFAULT;
    const HMONITOR wanted = DX11GetAdapterMonitor(adapterOrdinal);
    for (UINT i = 0; wanted && i < d3d->GetAdapterCount(); i++)
        if (d3d->GetAdapterMonitor(i) == wanted) { adapter = i; break; }

    D3DPRESENT_PARAMETERS pp = {};
    pp.BackBufferCount = 1;
    pp.BackBufferFormat = D3DFMT_UNKNOWN;
    pp.BackBufferWidth = width;
    pp.BackBufferHeight = height;
    pp.SwapEffect = D3DSWAPEFFECT_COPY;
    pp.EnableAutoDepthStencil = FALSE;
    pp.AutoDepthStencilFormat = D3DFMT_D24S8;
    pp.Windowed = TRUE;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    pp.MultiSampleType = D3DMULTISAMPLE_NONE;
    pp.hDeviceWindow = window;

    D3DCAPS9 caps = {};
    hr = d3d->GetDeviceCaps(adapter, D3DDEVTYPE_HAL, &caps);
    if (FAILED(hr)) return hr;
    DX9SetPixelShader3(caps.PixelShaderVersion >= D3DPS_VERSION(3, 0));
    // Not a pure device: the program reads back textures, sampler states and
    // shaders (GetTexture and the like), which a pure device refuses, and "pure"
    // may not be combined with software vertex processing.
    DWORD behavior = D3DCREATE_MULTITHREADED;
    behavior |= caps.VertexProcessingCaps != 0 ? D3DCREATE_HARDWARE_VERTEXPROCESSING : D3DCREATE_SOFTWARE_VERTEXPROCESSING;
    ComPtr<IDirect3DDevice9Ex> dev;
    D3DDISPLAYMODEEX mode;
    hr = d3d->CreateDeviceEx(adapter, D3DDEVTYPE_HAL, window, behavior, &pp, FullscreenMode(pp, mode), &dev);
    if (FAILED(hr) && (behavior & D3DCREATE_HARDWARE_VERTEXPROCESSING))
    {
        // Some old cards report vertex processing and then refuse the device.
        behavior = (behavior & ~D3DCREATE_HARDWARE_VERTEXPROCESSING) | D3DCREATE_SOFTWARE_VERTEXPROCESSING;
        hr = d3d->CreateDeviceEx(adapter, D3DDEVTYPE_HAL, window, behavior, &pp, FullscreenMode(pp, mode), &dev);
    }
    if (FAILED(hr)) return hr;

    NineDevice* device = new NineDevice();
    device->d3d = d3d;
    device->dev = dev;
    device->adapter = adapter;
    device->pp = pp;
    *out = device;
    return D3D_OK;
}

// ---------------------------------------------------------------------------
// Constant table: the compiler leaves it in the bytecode as a "CTAB" comment.
// ---------------------------------------------------------------------------
// Legacy path: an image file loaded by D3DX. A colour key marks a sprite.
HRESULT DX9CreateTextureFromFile(DX11Device* device, LPCWSTR file, D3DCOLOR colorKey, D3DXIMAGE_INFO* info, DX11Texture** texture)
{
    NineDevice* nine = static_cast<NineDevice*>(device);
    UINT size[5] = {};
    IUnknown* made = nullptr;
    const HRESULT hr = DX9LegacyLoadTexture(nine->dev.Get(), file, colorKey != 0, colorKey, size, &made);
    if (FAILED(hr)) return hr;
    ComPtr<IDirect3DTexture9> raw;
    raw.Attach(static_cast<IDirect3DTexture9*>(made));
    if (info)
    {
        info->Width = size[0];
        info->Height = size[1];
        info->Depth = size[2];
        info->MipLevels = size[3];
        info->Format = static_cast<D3DFORMAT>(size[4]);
    }
    *texture = new NineTexture(nine, raw.Get(), 0, D3DPOOL_DEFAULT);
    return hr;
}

HRESULT DX9ReadConstantTable(const void* code, DX11ShaderInfo& info)
{
    if (!code) return D3DERR_INVALIDCALL;
    const DWORD* token = static_cast<const DWORD*>(code);
    const DWORD version = *token++;
    const DWORD kind = version >> 16;
    if (kind != 0xFFFE && kind != 0xFFFF) return D3DERR_INVALIDCALL; // not Direct3D 9 bytecode
    info = DX11ShaderInfo();
    info.vertex = kind == 0xFFFE;
    for (int guard = 0; guard < 4096 && *token != 0x0000FFFF; guard++)
    {
        if ((*token & 0xFFFF) != 0xFFFE) break; // the comments come first
        const DWORD words = (*token >> 16) & 0x7FFF;
        if (words >= 8 && token[1] == MAKEFOURCC('C', 'T', 'A', 'B'))
        {
            const BYTE* base = reinterpret_cast<const BYTE*>(token + 2);
            const DWORD bytes = (words - 1) * 4;
            struct Table { DWORD Size, Creator, Version, Constants, ConstantInfo, Flags, Target; };
            struct Constant { DWORD Name; WORD RegisterSet, RegisterIndex, RegisterCount, Reserved; DWORD TypeInfo, DefaultValue; };
            struct Type { WORD Class, Type, Rows, Columns, Elements, StructMembers; DWORD StructMemberInfo; };
            const Table* table = reinterpret_cast<const Table*>(base);
            if (table->ConstantInfo + static_cast<UINT64>(table->Constants) * sizeof(Constant) > bytes) return D3DERR_INVALIDCALL;
            const Constant* constants = reinterpret_cast<const Constant*>(base + table->ConstantInfo);
            for (DWORD i = 0; i < table->Constants; i++)
            {
                const Constant& c = constants[i];
                if (c.Name >= bytes || c.TypeInfo + sizeof(Type) > bytes) continue;
                const Type* type = reinterpret_cast<const Type*>(base + c.TypeInfo);
                DX11ShaderParam param;
                param.name = reinterpret_cast<const char*>(base + c.Name);
                param.set = static_cast<D3DXREGISTER_SET>(c.RegisterSet);
                param.cls = static_cast<D3DXPARAMETER_CLASS>(type->Class);
                param.offset = c.RegisterIndex * 16u;
                param.bytes = c.RegisterCount * 16u;
                param.rows = type->Rows;
                param.columns = type->Columns;
                param.elements = type->Elements;
                param.samplerSlot = param.textureSlot = c.RegisterIndex;
                info.params.push_back(param);
            }
            return D3D_OK;
        }
        token += words + 1;
    }
    return D3D_OK; // a shader without constants
}

// ---------------------------------------------------------------------------
// Reading a surface for a screenshot: 8-bit BGRA rows, top first.
// ---------------------------------------------------------------------------
HRESULT DX9ReadSurface(DX11Surface* surface, std::vector<BYTE>& pixels, UINT& width, UINT& height, UINT& pitch, bool& alpha)
{
    NineSurface* source = static_cast<NineSurface*>(surface);
    ComPtr<IDirect3DDevice9> dev;
    D3DSURFACE_DESC desc = {};
    HRESULT hr = source->raw->GetDevice(&dev);
    if (SUCCEEDED(hr)) hr = source->raw->GetDesc(&desc);
    if (FAILED(hr)) return hr;

    ComPtr<IDirect3DSurface9> readable = source->raw;
    if (desc.Format != D3DFMT_A8R8G8B8 && desc.Format != D3DFMT_X8R8G8B8)
    {
        // Let the GPU convert anything else first.
        ComPtr<IDirect3DSurface9> converted;
        hr = dev->CreateRenderTarget(desc.Width, desc.Height, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &converted, nullptr);
        if (SUCCEEDED(hr)) hr = dev->StretchRect(source->raw.Get(), nullptr, converted.Get(), nullptr, D3DTEXF_POINT);
        if (FAILED(hr)) return hr;
        readable = converted;
        desc.Format = D3DFMT_A8R8G8B8;
    }
    ComPtr<IDirect3DSurface9> memory;
    if (desc.Pool == D3DPOOL_SYSTEMMEM && readable == source->raw) memory = readable; // already readable as it is
    else
    {
        hr = dev->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &memory, nullptr);
        if (SUCCEEDED(hr)) hr = dev->GetRenderTargetData(readable.Get(), memory.Get());
    }
    D3DLOCKED_RECT locked = {};
    if (SUCCEEDED(hr)) hr = memory->LockRect(&locked, nullptr, D3DLOCK_READONLY);
    if (FAILED(hr)) return hr;
    width = desc.Width;
    height = desc.Height;
    pitch = desc.Width * 4;
    alpha = desc.Format == D3DFMT_A8R8G8B8;
    pixels.resize(static_cast<size_t>(pitch) * height);
    for (UINT y = 0; y < height; y++)
        memcpy(pixels.data() + static_cast<size_t>(y) * pitch, static_cast<const BYTE*>(locked.pBits) + static_cast<size_t>(y) * locked.Pitch, pitch);
    memory->UnlockRect();
    return D3D_OK;
}
