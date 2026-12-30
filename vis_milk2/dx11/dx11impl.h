/*
  BeatDrop Direct3D 11 rendering layer: internals shared by its source files.
*/
#pragma once
#include "dx11gfx.h"
#include <dxgi1_2.h>
#include <map>
#include <mutex>
#include <string>
#include <vector>

enum
{
    DX11_STAGES = 16,           // texture / sampler slots
    DX11_TSS_STAGES = 8,        // fixed-function stages that hold state
    DX11_FF_STAGES = 4,         // fixed-function stages that are generated
    DX11_CONST_BYTES = 16384    // shader constant memory per shader type
};

// Everything a state block captures.
struct DX11DeviceState
{
    DWORD rs[DX11GFX_RS_COUNT];
    DWORD tss[DX11_TSS_STAGES][DX11GFX_TSS_COUNT];
    DWORD samp[DX11_STAGES][DX11GFX_SAMP_COUNT];
    DX11BaseTexture* tex[DX11_STAGES];
    DWORD fvf;
    DX11VertexDeclaration* decl;
    DX11VertexShader* vs;
    DX11PixelShader* ps;
    DX11Matrix world, view, proj;
    D3DVIEWPORT9 viewport;
    RECT scissor;
    BYTE psConst[DX11_CONST_BYTES];
    BYTE vsConst[DX11_CONST_BYTES];
};

// A vertex format, from an FVF code or a vertex declaration.
struct DX11Layout
{
    struct Element { const char* semantic; UINT index; DXGI_FORMAT format; UINT offset; };
    std::vector<Element> elements;
    UINT id = 0;
    bool rhw = false;      // position is already in screen space
    bool diffuse = false;
    UINT texMask = 0;      // bit n: has TEXCOORDn
};

struct DX11GeneratedVS
{
    Microsoft::WRL::ComPtr<ID3D11VertexShader> shader;
    Microsoft::WRL::ComPtr<ID3DBlob> code;
    UINT id = 0;
};

struct DX11DeviceImpl
{
    DX11Device* owner = nullptr;
    std::recursive_mutex lock;

    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    Microsoft::WRL::ComPtr<IDXGIOutput> output;
    Microsoft::WRL::ComPtr<IDXGISwapChain> chain;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> chainView;
    UINT chainWidth = 0, chainHeight = 0;
    HWND chainWindow = nullptr;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;

    D3DPRESENT_PARAMETERS pp = {};
    DX11Texture* backBuffer = nullptr;
    DX11Surface* backSurface = nullptr;
    DX11Surface* target = nullptr; // current render target, owning reference

    DX11DeviceState state = {};
    UINT64 psConstVersion = 1, vsConstVersion = 1;
    UINT nextId = 1;
    bool recording = false; // between BeginStateBlock and EndStateBlock
    std::vector<DX11StateBlock::Entry> recorded;

    // State objects, by packed key
    std::map<std::string, Microsoft::WRL::ComPtr<ID3D11BlendState>> blendStates;
    std::map<UINT, Microsoft::WRL::ComPtr<ID3D11RasterizerState>> rasterStates;
    std::map<std::string, Microsoft::WRL::ComPtr<ID3D11SamplerState>> samplerStates;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> noDepth;

    // Vertex formats and generated shaders
    std::map<DWORD, DX11Layout> fvfLayouts;
    std::map<UINT, DX11Layout> declLayouts;
    std::map<UINT64, Microsoft::WRL::ComPtr<ID3D11InputLayout>> inputLayouts;
    std::map<std::string, DX11GeneratedVS> generatedVS;
    std::map<std::string, DX11PixelShader*> generatedPS;
    std::map<UINT64, bool> checkedLinks;
    Microsoft::WRL::ComPtr<ID3D11Buffer> generatedConstants;

    // Immediate-mode geometry
    Microsoft::WRL::ComPtr<ID3D11Buffer> vertexBuffer, indexBuffer;
    UINT vertexBytes = 0, vertexPos = 0, indexBytes = 0, indexPos = 0;
    std::vector<BYTE> scratch;

    // Internal copies (present, stretch, clear)
    Microsoft::WRL::ComPtr<ID3D11VertexShader> blitVS;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> blitTexturePS, blitColorPS;
    Microsoft::WRL::ComPtr<ID3D11Buffer> blitConstants;
    Microsoft::WRL::ComPtr<ID3D11BlendState> blitBlend;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> blitRaster;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> blitPoint, blitLinear;

    // dx11device.cpp
    void SetDefaults();
    void RetainState(DX11DeviceState& s);
    void ReleaseState(DX11DeviceState& s);
    HRESULT CreateBackBuffer(UINT width, UINT height);
    HRESULT EnsureSwapChain();
    void ReleaseSwapChain();
    HRESULT Blit(ID3D11ShaderResourceView* source, UINT sourceWidth, UINT sourceHeight, const RECT* sourceRect,
        ID3D11RenderTargetView* dest, UINT destWidth, UINT destHeight, const RECT* destRect, bool linear, const float* color);
    HRESULT PrepareDraw(D3DPRIMITIVETYPE type, bool& expandPoints);
    HRESULT UploadVertices(const void* data, UINT bytes, UINT stride, UINT& firstVertex);
    HRESULT UploadIndices(const void* data, UINT bytes, UINT indexSize, UINT& firstIndex);

    // dx11shader.cpp
    const DX11Layout* CurrentLayout();
    DX11PixelShader* FixedFunctionPixelShader(const DX11VertexShader* vertexShader, bool flat);
    DX11GeneratedVS* GeneratedVertexShader(const DX11Layout& layout, const DX11PixelShader* pixelShader, bool flat, bool expandPoints);
    ID3D11InputLayout* InputLayout(const DX11Layout& layout, UINT shaderId, ID3DBlob* code);
    bool LinkCompatible(const DX11VertexShader* vertexShader, const DX11PixelShader* pixelShader);
    void ReleaseGenerated();
};

struct DX11Lock
{
    explicit DX11Lock(DX11DeviceImpl* impl) : guard(impl->lock) {}
    std::lock_guard<std::recursive_mutex> guard;
};

// dx11shader.cpp
void DX9SetPixelShader3(bool supported);
HRESULT DX11Reflect(const void* code, SIZE_T bytes, DX11ShaderInfo& info);
SIZE_T DX11BytecodeSize(const void* code); // 0 if this is not Direct3D 10+ bytecode
HRESULT DX11CompileInternal(const std::string& source, const char* entry, const char* target, ID3DBlob** code);
void DX11SetFeatureLevel(D3D_FEATURE_LEVEL level);
void DX11Log(const char* format, ...);

// dx11texture.cpp
UINT DX11FormatBytes(DXGI_FORMAT format);
