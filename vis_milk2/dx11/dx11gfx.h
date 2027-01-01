/*
  BeatDrop Direct3D 11 rendering layer.

  MilkDrop's renderer was written for the Direct3D 9 immediate pipeline:
  fixed-function texture stages, FVF vertices, per-stage sampler state and
  shader constants addressed by register. Direct3D 11 has none of these, so
  this layer keeps that drawing model as its public surface and implements it
  on a Direct3D 11 device: state objects are built and cached on demand, the
  fixed-function stages become generated HLSL, and shader constants live in
  constant buffers found through reflection.

  The same public surface also runs on a real Direct3D 9 device (see
  dx9backend.cpp and DX11SetRenderer); there the calls are simply passed on.

  Nothing here uses the D3DX9 libraries. The D3D-prefixed state
  names below are this layer's own vocabulary; their values are kept equal to
  the historical ones because some of them are stored in configuration files.
*/
#pragma once

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include "dx11math.h"

// ---------------------------------------------------------------------------
// State vocabulary
//
// Render states, formats, vertex formats and the plain structures come from
// the Windows SDK's d3d9types.h and d3d9caps.h. Those two headers only define
// constants and structures; nothing in them calls into Direct3D 9. Sharing
// them also keeps this header compatible with Media Foundation and DirectShow
// headers, which include them as well.
// ---------------------------------------------------------------------------
#include <d3d9types.h>
#include <d3d9caps.h>

#ifndef D3D_OK
#define D3D_OK S_OK
#endif
#define DX11GFX_HRESULT(code) MAKE_HRESULT(1, 0x876, code)
#ifndef D3DERR_INVALIDCALL
#define D3DERR_NOTFOUND             DX11GFX_HRESULT(2150)
#define D3DERR_DEVICELOST           DX11GFX_HRESULT(2152)
#define D3DERR_DEVICENOTRESET       DX11GFX_HRESULT(2153)
#define D3DERR_NOTAVAILABLE         DX11GFX_HRESULT(2154)
#define D3DERR_OUTOFVIDEOMEMORY     DX11GFX_HRESULT(380)
#define D3DERR_INVALIDCALL          DX11GFX_HRESULT(2156)
#endif
#ifndef D3DADAPTER_DEFAULT
#define D3DADAPTER_DEFAULT 0
#endif
#ifndef D3DX_DEFAULT
#define D3DX_DEFAULT          ((UINT)-1)
#define D3DX_DEFAULT_NONPOW2  ((UINT)-2)
#endif
enum { DX11GFX_RS_COUNT = 256, DX11GFX_TSS_COUNT = 33, DX11GFX_SAMP_COUNT = 16 };

// ---------------------------------------------------------------------------
// Objects
// ---------------------------------------------------------------------------
class DX11Device;
class DX11Texture;
class DX11Surface;

// Minimal intrusive reference counting with the familiar AddRef/Release pair.
class DX11Unknown
{
public:
    ULONG AddRef() { return static_cast<ULONG>(InterlockedIncrement(&m_refs)); }
    // For a cache that keeps a pointer without a reference: adds one unless the
    // count has already reached zero, which means the object is being destroyed
    // on another thread and must not be handed out again.
    bool TryAddRef()
    {
        for (LONG refs = m_refs; refs > 0; refs = m_refs)
            if (InterlockedCompareExchange(&m_refs, refs + 1, refs) == refs) return true;
        return false;
    }
    ULONG Release()
    {
        const LONG refs = InterlockedDecrement(&m_refs);
        if (refs == 0) delete this;
        return static_cast<ULONG>(refs);
    }
protected:
    DX11Unknown() = default;
    virtual ~DX11Unknown() = default;
    DX11Unknown(const DX11Unknown&) = delete;
    DX11Unknown& operator=(const DX11Unknown&) = delete;
private:
    volatile LONG m_refs = 1;
};

typedef ID3DBlob DX11Blob; // GetBufferPointer / GetBufferSize

class DX11BaseTexture : public DX11Unknown
{
public:
    ID3D11ShaderResourceView* View() const { return m_view.Get(); }
    ID3D11Resource* Resource() const { return m_resource.Get(); }
    DX11Device* Device() const { return m_device; }
    DWORD GetLevelCount() const { return m_levels; }
    virtual bool IsVolume() const { return false; }
    virtual void GenerateMipSubLevels();
    virtual void DropCpuCopy() { m_shadow.clear(); } // locks read the texture back when they need to
protected:
    friend class DX11Device;
    friend struct DX11DeviceImpl;
    DX11Device* m_device = nullptr; // not owned; the device outlives its resources
    Microsoft::WRL::ComPtr<ID3D11Resource> m_resource;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_view;
    UINT m_levels = 1;
    DWORD m_usage = 0;
    D3DFORMAT m_format = D3DFMT_UNKNOWN;
    DXGI_FORMAT m_dxgiFormat = DXGI_FORMAT_UNKNOWN;
    bool m_autoMips = false;   // the mip chain is derived from level 0
    bool m_mipsDirty = false;  // level 0 changed since the chain was built
    std::vector<std::vector<BYTE>> m_shadow; // CPU copies of locked levels
    bool m_hasContent = false;  // the GPU copy holds something a lock must preserve
};

class DX11Texture : public DX11BaseTexture
{
public:
    virtual HRESULT GetLevelDesc(UINT level, D3DSURFACE_DESC* desc);
    virtual HRESULT GetSurfaceLevel(UINT level, DX11Surface** surface);
    virtual HRESULT LockRect(UINT level, D3DLOCKED_RECT* locked, const RECT* rect, DWORD flags);
    virtual HRESULT UnlockRect(UINT level);
    ID3D11Texture2D* Texture2D() const { return static_cast<ID3D11Texture2D*>(m_resource.Get()); }
    ID3D11RenderTargetView* TargetView() const { return m_target.Get(); }
    UINT Width() const { return m_width; }
    UINT Height() const { return m_height; }
    D3DFORMAT Format() const { return m_format; }
    DXGI_FORMAT DxgiFormat() const { return m_dxgiFormat; }
    D3DPOOL Pool() const { return m_pool; }
    virtual HRESULT ReadBack(UINT level, std::vector<BYTE>& pixels, UINT& pitch);
protected:
    friend class DX11Device;
    friend struct DX11DeviceImpl;
    friend class DX11Surface;
    ~DX11Texture() override;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_target;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_staging; // CPU-readable copy for reading back
    UINT m_width = 0, m_height = 0;
    D3DPOOL m_pool = D3DPOOL_DEFAULT;
    bool m_mapped = false;      // the lock in progress maps a staging texture
    bool m_lockReadOnly = false;
    DX11Surface* m_surface = nullptr; // cached level-0 surface, not owning
};

class DX11VolumeTexture : public DX11BaseTexture
{
public:
    virtual HRESULT LockBox(UINT level, D3DLOCKED_BOX* locked, const void* box, DWORD flags);
    virtual HRESULT UnlockBox(UINT level);
    bool IsVolume() const override { return true; }
protected:
    friend class DX11Device;
    friend struct DX11DeviceImpl;
    UINT m_width = 0, m_height = 0, m_depth = 0;
};

// A surface is level 0 of a texture. Render targets, the back buffer and
// system-memory read-back surfaces are all textures underneath.
class DX11Surface : public DX11Unknown
{
public:
    virtual HRESULT GetDesc(D3DSURFACE_DESC* desc);
    virtual HRESULT LockRect(D3DLOCKED_RECT* locked, const RECT* rect, DWORD flags);
    virtual HRESULT UnlockRect();
    DX11Texture* Texture() const { return m_texture; }
protected:
    friend class DX11Device;
    friend struct DX11DeviceImpl;
    friend class DX11Texture;
    ~DX11Surface() override;
    DX11Texture* m_texture = nullptr; // owning reference
};

// Shader constants and samplers, as found by reflection.
typedef const struct DX11ShaderParam* D3DXHANDLE;
enum D3DXREGISTER_SET { D3DXRS_BOOL, D3DXRS_INT4, D3DXRS_FLOAT4, D3DXRS_SAMPLER };
enum D3DXPARAMETER_CLASS { D3DXPC_SCALAR, D3DXPC_VECTOR, D3DXPC_MATRIX_ROWS, D3DXPC_MATRIX_COLUMNS, D3DXPC_OBJECT, D3DXPC_STRUCT };
struct D3DXCONSTANT_DESC
{
    LPCSTR Name; D3DXREGISTER_SET RegisterSet; UINT RegisterIndex; UINT RegisterCount;
    D3DXPARAMETER_CLASS Class; UINT Rows, Columns, Elements, Bytes;
};
struct D3DXCONSTANTTABLE_DESC { LPCSTR Creator; DWORD Version; UINT Constants; };
struct DX11ShaderParam
{
    std::string name;
    D3DXREGISTER_SET set = D3DXRS_FLOAT4;
    D3DXPARAMETER_CLASS cls = D3DXPC_VECTOR;
    UINT offset = 0, bytes = 0;      // constants: position in the constant buffer
    UINT rows = 1, columns = 4, elements = 1;
    UINT samplerSlot = 0, textureSlot = 0; // samplers
};
struct DX11ShaderInfo // shared by a shader and its constant table
{
    bool vertex = false;
    UINT bufferBytes = 0;
    std::vector<DX11ShaderParam> params;
    struct Link { std::string semantic; UINT index; UINT reg; BYTE mask; bool system; };
    std::vector<Link> inputs, outputs;
};

class DX11ConstantTable : public DX11Unknown
{
public:
    HRESULT GetDesc(D3DXCONSTANTTABLE_DESC* desc);
    D3DXHANDLE GetConstant(D3DXHANDLE parent, UINT index);
    D3DXHANDLE GetConstantByName(D3DXHANDLE parent, LPCSTR name);
    HRESULT GetConstantDesc(D3DXHANDLE constant, D3DXCONSTANT_DESC* desc, UINT* count);
    HRESULT SetVector(DX11Device* device, D3DXHANDLE constant, const DX11Vector4* value);
    HRESULT SetMatrix(DX11Device* device, D3DXHANDLE constant, const DX11Matrix* value);
    HRESULT SetFloat(DX11Device* device, D3DXHANDLE constant, float value);
    const DX11ShaderInfo& Info() const { return m_info; }
private:
    friend HRESULT DX11GetShaderConstantTable(const void* code, DX11ConstantTable** table);
    DX11ShaderInfo m_info;
};

class DX11PixelShader : public DX11Unknown
{
public:
    ID3D11PixelShader* Shader() const { return m_shader.Get(); }
    const DX11ShaderInfo& Info() const { return m_info; }
private:
    friend class DX11Device;
    friend struct DX11DeviceImpl;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_shader;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_constants;
    DX11ShaderInfo m_info;
    UINT m_linkId = 0; // identifies the input signature for generated vertex shaders
    UINT64 m_constVersion = 0;
    bool m_fixedFunction = false;
};

class DX11VertexShader : public DX11Unknown
{
public:
    ID3D11VertexShader* Shader() const { return m_shader.Get(); }
    const DX11ShaderInfo& Info() const { return m_info; }
private:
    friend class DX11Device;
    friend struct DX11DeviceImpl;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> m_shader;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_constants;
    Microsoft::WRL::ComPtr<ID3DBlob> m_code; // input layouts are validated against it
    DX11ShaderInfo m_info;
    UINT m_id = 0;
    UINT64 m_constVersion = 0;
};

class DX11VertexDeclaration : public DX11Unknown
{
private:
    friend class DX11Device;
    friend struct DX11DeviceImpl;
    std::vector<D3DVERTEXELEMENT9> m_elements;
    UINT m_id = 0;
};

struct DX11DeviceState;
class DX11StateBlock : public DX11Unknown
{
public:
    virtual HRESULT Capture();
    virtual HRESULT Apply();
    struct Entry { BYTE kind; WORD a, b; DWORD value; };
private:
    friend class DX11Device;
    friend struct DX11DeviceImpl;
protected:
    ~DX11StateBlock() override;
    DX11Device* m_device = nullptr;
    DX11DeviceState* m_state = nullptr;   // a whole-device block
    std::vector<Entry> m_entries;          // a recorded block: only these states
    bool m_recorded = false;
};

class DX11Query : public DX11Unknown
{
public:
    virtual HRESULT Issue(DWORD flags);
    virtual HRESULT GetData(void* data, DWORD size, DWORD flags); // S_OK when the GPU has caught up
private:
    friend class DX11Device;
    friend struct DX11DeviceImpl;
    DX11Device* m_device = nullptr;
    Microsoft::WRL::ComPtr<ID3D11Query> m_query;
};

// A GDI font. Text is shaped and rasterised by Windows and uploaded as an
// alpha mask (see unicode_text.h); the device draws it as one textured quad.
struct D3DXFONT_DESCW
{
    INT Height; UINT Width; UINT Weight; UINT MipLevels; BOOL Italic;
    BYTE CharSet, OutputPrecision, Quality, PitchAndFamily; WCHAR FaceName[LF_FACESIZE];
};
class DX11Font : public DX11Unknown
{
public:
    HDC GetDC() const { return m_dc; }
    HRESULT GetDevice(DX11Device** device);
    HRESULT GetDescW(D3DXFONT_DESCW* desc);
    INT DrawTextW(void* sprite, LPCWSTR text, INT count, RECT* rect, DWORD format, D3DCOLOR color);
    INT DrawTextA(void* sprite, LPCSTR text, INT count, RECT* rect, DWORD format, D3DCOLOR color);
    // "DrawText" is a Windows macro for one of the two above.
private:
    friend HRESULT DX11CreateFontIndirectW(DX11Device*, const D3DXFONT_DESCW*, DX11Font**);
    ~DX11Font() override;
    DX11Device* m_device = nullptr;
    D3DXFONT_DESCW m_desc = {};
    HDC m_dc = nullptr;
    HFONT m_font = nullptr;
    HGDIOBJ m_oldFont = nullptr;
};

// ---------------------------------------------------------------------------
// The device
// ---------------------------------------------------------------------------
struct DX11DeviceImpl;
class DX11Device : public DX11Unknown
{
public:
    // adapter: DXGI adapter ordinal. The back buffer is an off-screen texture
    // of the given size; Present() copies it to the window's swap chain.
    // Creates the backend chosen with DX11SetRenderer.
    static HRESULT Create(HWND window, UINT width, UINT height, UINT adapter, DX11Device** device);

    ID3D11Device* D3D() const;
    ID3D11DeviceContext* Context() const;
    IDXGISwapChain* SwapChain() const;
    virtual HWND Window() const;
    // Runs before the back buffer is copied to the window; lets an HDR presenter take the frame.
    DX11Texture* BackBufferTexture() const;

    // Frame
    virtual HRESULT BeginScene();
    virtual HRESULT EndScene();
    virtual HRESULT Present(const RECT* source, const RECT* dest, HWND overrideWindow, const void* dirty);
    virtual HRESULT Reset(D3DPRESENT_PARAMETERS* parameters);
    virtual HRESULT TestCooperativeLevel();
    virtual HRESULT GetDeviceCaps(D3DCAPS9* caps);
    virtual HRESULT GetPresentParameters(D3DPRESENT_PARAMETERS* parameters);
    virtual HRESULT GetAdapterIdentifier(D3DADAPTER_IDENTIFIER9* identifier);
    virtual HRESULT GetAdapterDisplayMode(D3DDISPLAYMODE* mode);
    virtual HMONITOR GetAdapterMonitor();
    virtual void Flush();

    // State
    virtual HRESULT SetRenderState(D3DRENDERSTATETYPE state, DWORD value);
    virtual HRESULT GetRenderState(D3DRENDERSTATETYPE state, DWORD* value);
    virtual HRESULT SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value);
    virtual HRESULT GetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD* value);
    virtual HRESULT SetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD value);
    virtual HRESULT GetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD* value);
    virtual HRESULT SetTexture(DWORD stage, DX11BaseTexture* texture);
    virtual HRESULT GetTexture(DWORD stage, DX11BaseTexture** texture);
    virtual HRESULT SetFVF(DWORD fvf);
    virtual HRESULT SetVertexDeclaration(DX11VertexDeclaration* declaration);
    virtual HRESULT SetVertexShader(DX11VertexShader* shader);
    virtual HRESULT GetVertexShader(DX11VertexShader** shader);
    virtual HRESULT SetPixelShader(DX11PixelShader* shader);
    virtual HRESULT GetPixelShader(DX11PixelShader** shader);
    virtual HRESULT SetPixelShaderConstantF(UINT start, const float* data, UINT vectors);
    virtual HRESULT GetPixelShaderConstantF(UINT start, float* data, UINT vectors);
    virtual HRESULT SetVertexShaderConstantF(UINT start, const float* data, UINT vectors);
    virtual HRESULT SetTransform(D3DTRANSFORMSTATETYPE state, const DX11Matrix* matrix);
    virtual HRESULT GetTransform(D3DTRANSFORMSTATETYPE state, DX11Matrix* matrix);
    virtual HRESULT SetViewport(const D3DVIEWPORT9* viewport);
    virtual HRESULT GetViewport(D3DVIEWPORT9* viewport);
    virtual HRESULT SetScissorRect(const RECT* rect);
    virtual HRESULT SetRenderTarget(DWORD index, DX11Surface* target);
    virtual HRESULT GetRenderTarget(DWORD index, DX11Surface** target);
    virtual HRESULT SetDepthStencilSurface(DX11Surface* surface);
    virtual HRESULT GetDepthStencilSurface(DX11Surface** surface);
    virtual HRESULT GetBackBuffer(UINT chain, UINT buffer, int type, DX11Surface** surface);
    virtual HRESULT CreateStateBlock(int type, DX11StateBlock** block);
    // Between these two calls, state changes are recorded instead of applied;
    // the resulting block captures and restores just those states. Only render
    // states, texture stage states and sampler states are recorded: textures,
    // shaders, streams and the rest are applied at once and are not part of
    // the block.
    virtual HRESULT BeginStateBlock();
    virtual HRESULT EndStateBlock(DX11StateBlock** block);
    virtual void SetConstantBytes(bool vertex, UINT offset, const void* data, UINT bytes);

    // Drawing
    virtual HRESULT Clear(DWORD count, const D3DRECT* rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil);
    virtual HRESULT DrawPrimitiveUP(D3DPRIMITIVETYPE type, UINT primitives, const void* vertices, UINT stride);
    virtual HRESULT DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE type, UINT minVertex, UINT vertexCount, UINT primitives,
        const void* indices, D3DFORMAT indexFormat, const void* vertices, UINT stride);
    virtual HRESULT StretchRect(DX11Surface* source, const RECT* sourceRect, DX11Surface* dest, const RECT* destRect, D3DTEXTUREFILTERTYPE filter);
    virtual HRESULT GetRenderTargetData(DX11Surface* target, DX11Surface* dest);
    virtual HRESULT UpdateTexture(DX11BaseTexture* source, DX11BaseTexture* dest);

    // Resources
    virtual HRESULT CreateTexture(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, DX11Texture** texture, HANDLE* shared);
    virtual HRESULT CreateVolumeTexture(UINT width, UINT height, UINT depth, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, DX11VolumeTexture** texture, HANDLE* shared);
    virtual HRESULT CreateRenderTarget(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE, DWORD, BOOL, DX11Surface** surface, HANDLE*);
    virtual HRESULT CreateOffscreenPlainSurface(UINT width, UINT height, D3DFORMAT format, D3DPOOL pool, DX11Surface** surface, HANDLE*);
    virtual HRESULT CreateVertexDeclaration(const D3DVERTEXELEMENT9* elements, DX11VertexDeclaration** declaration);
    // Bytecode is a DXBC container, which carries its own size.
    virtual HRESULT CreateVertexShader(const DWORD* code, DX11VertexShader** shader);
    virtual HRESULT CreatePixelShader(const DWORD* code, DX11PixelShader** shader);
    virtual HRESULT CreateQuery(int type, DX11Query** query);

    DX11DeviceImpl* Impl() const { return m_impl; }
    // True for the Direct3D 9 backend (see dx9backend.cpp).
    virtual bool IsDirect3D9() const { return false; }
protected:
    DX11Device() = default;
    ~DX11Device() override;
    DX11DeviceImpl* m_impl = nullptr; // the Direct3D 11 backend's state; null in the Direct3D 9 backend
};

// ---------------------------------------------------------------------------
// Renderer choice. The same drawing calls run on Direct3D 11 (the default) or
// on Direct3D 9. Choose before the first device is created; every device and
// every shader compiled afterwards belongs to that renderer.
// ---------------------------------------------------------------------------
enum { DX11_RENDERER_D3D11 = 11, DX11_RENDERER_D3D9 = 9 };
void DX11SetRenderer(int renderer);
int DX11GetRenderer();
inline bool DX11UsingDirect3D9() { return DX11GetRenderer() == DX11_RENDERER_D3D9; }
// d3dcompiler_47.dll is delay-loaded: true when Windows or the package has it.
// Checked before every call into it, since a missing one would otherwise end
// the program at the first compile.
bool DX11CompilerPresent();
// True when d3d11.dll and a dxgi.dll with CreateDXGIFactory1 can be loaded.
bool DX11GraphicsRuntimePresent();
// "dx11shader3" or "dx9shader3": compiled shaders of one renderer mean nothing to the other.
const char* DX11ShaderCacheExtension();

// ---------------------------------------------------------------------------
// Helpers that used to come from D3DX
// ---------------------------------------------------------------------------
struct D3DXMACRO { LPCSTR Name; LPCSTR Definition; };
struct D3DXIMAGE_INFO { UINT Width, Height, Depth, MipLevels; D3DFORMAT Format; };
enum { D3DXIFF_PNG = 3 };
#define D3DXSHADER_DEBUG            (1 << 0)
#define D3DXSHADER_SKIPOPTIMIZATION (1 << 2)
// Legacy Direct3D 9 path only: compile with d3dx9_31.dll, the compiler MilkDrop
// presets were written against. Ignored where D3DX is not in use.
#define D3DXSHADER_USE_LEGACY_D3DX9_31_DLL (1 << 16)
// Legacy Direct3D 9 path only: this compile runs on a background thread, so it
// uses the second copy of the legacy compiler. Not a D3DX flag.
#define DX11SHADER_BACKGROUND (1u << 30)
// Legacy Direct3D 9 path only: the caller chooses the compiler itself, so a
// compile that fails without the legacy flag is not tried again with it.
#define DX11SHADER_NO_LEGACY_RETRY (1u << 29)
// Legacy Direct3D 9 path only: compile this one shader with d3dcompiler_47.dll
// for the Direct3D 9 device, as the Direct3D 11 path's compiler does, because
// the D3DX compiler failed on it. The next shader goes to D3DX again.
#define DX11SHADER_FAILOVER (1u << 28)
// True when the Direct3D 9 renderer is chosen and the D3DX helpers are loaded:
// shaders then go through D3DX exactly as in the original program.
bool DX9LegacyActive();

// Largest shader model the device runs: "ps_5_0" style targets come from this.
const char* DX11ShaderTarget(bool vertex);
// Compiles Direct3D 9 era HLSL for Direct3D 11 (backwards-compatibility mode).
// The profile only selects vertex or pixel; the target always follows the device.
HRESULT DX11CompileShader(LPCSTR text, UINT length, const D3DXMACRO* defines, void* include,
    LPCSTR function, LPCSTR profile, DWORD flags, DX11Blob** code, DX11Blob** errors, DX11ConstantTable** table);
HRESULT DX11GetShaderConstantTable(const void* code, DX11ConstantTable** table);
HRESULT DX11CreateBuffer(UINT bytes, DX11Blob** buffer);

HRESULT DX11CreateTexture(DX11Device* device, UINT width, UINT height, UINT levels, DWORD usage,
    D3DFORMAT format, D3DPOOL pool, DX11Texture** texture);
// Loads BMP, JPEG, PNG, GIF, TIFF, DDS and TGA through WIC (TGA has its own reader).
// colorKey: an ARGB colour to make transparent, or 0.
HRESULT DX11CreateTextureFromFileW(DX11Device* device, LPCWSTR file, D3DCOLOR colorKey,
    D3DXIMAGE_INFO* info, DX11Texture** texture);
HRESULT DX11SaveSurfaceToFileW(LPCWSTR file, int format, DX11Surface* surface);

HRESULT DX11CreateFontW(DX11Device* device, INT height, UINT width, UINT weight, UINT mipLevels, BOOL italic,
    DWORD charSet, DWORD precision, DWORD quality, DWORD pitchAndFamily, LPCWSTR face, DX11Font** font);
HRESULT DX11CreateFontIndirectW(DX11Device* device, const D3DXFONT_DESCW* desc, DX11Font** font);

// Display adapters, for the settings that list them.
UINT DX11GetAdapterCount();
HRESULT DX11GetAdapterIdentifier(UINT adapter, D3DADAPTER_IDENTIFIER9* identifier);
HRESULT DX11GetAdapterDisplayMode(UINT adapter, D3DDISPLAYMODE* mode);
HMONITOR DX11GetAdapterMonitor(UINT adapter);

DXGI_FORMAT DX11FormatFromD3D(D3DFORMAT format);
