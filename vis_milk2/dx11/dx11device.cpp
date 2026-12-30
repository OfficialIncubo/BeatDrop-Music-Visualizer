/*
  BeatDrop Direct3D 11 rendering layer: device, state and drawing.
*/
#include "dx11impl.h"
#include <d3d10.h>
#include <float.h>
#include <stdarg.h>
#include <stdio.h>
#include <string>

using Microsoft::WRL::ComPtr;

void DX11Log(const char* format, ...)
{
    char text[1024];
    va_list args;
    va_start(args, format);
    _vsnprintf_s(text, _TRUNCATE, format, args);
    va_end(args);
    OutputDebugStringA("[dx11] ");
    OutputDebugStringA(text);
    OutputDebugStringA("\n");
    // For troubleshooting: BEATDROP_DX11_LOG names a file that receives the same lines.
    static wchar_t file[MAX_PATH] = L"?";
    if (file[0] == L'?' && !GetEnvironmentVariableW(L"BEATDROP_DX11_LOG", file, MAX_PATH)) file[0] = 0;
    if (file[0])
    {
        FILE* out = nullptr;
        if (_wfopen_s(&out, file, L"a") == 0 && out)
        {
            fprintf(out, "%s\n", text);
            fclose(out);
        }
    }
}

// ---------------------------------------------------------------------------
// Adapters. An "adapter ordinal" is one display output, as it always was for
// the settings that store it.
// ---------------------------------------------------------------------------
namespace
{
    struct OutputEntry { ComPtr<IDXGIAdapter1> adapter; ComPtr<IDXGIOutput> output; };

    // True when Direct3D 11 and a DXGI with CreateDXGIFactory1 can be loaded.
    bool DX11RuntimePresent()
    {
        static const bool present = [] {
            wchar_t folder[MAX_PATH] = {};
            const UINT length = GetSystemDirectoryW(folder, _countof(folder));
            if (!length || length >= _countof(folder)) return false;
            const std::wstring base = std::wstring(folder) + L"\\";
            const HMODULE d3d = LoadLibraryW((base + L"d3d11.dll").c_str());
            const HMODULE dxgi = LoadLibraryW((base + L"dxgi.dll").c_str());
            return d3d && dxgi && GetProcAddress(d3d, "D3D11CreateDevice") && GetProcAddress(dxgi, "CreateDXGIFactory1");
        }();
        return present;
    }

}
bool DX11GraphicsRuntimePresent() { return DX11RuntimePresent(); }
namespace
{
    void EnumerateOutputs(std::vector<OutputEntry>& list)
    {
        if (!DX11RuntimePresent()) return;
        ComPtr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return;
        ComPtr<IDXGIAdapter1> adapter;
        for (UINT a = 0; factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; a++)
        {
            ComPtr<IDXGIOutput> output;
            for (UINT o = 0; adapter->EnumOutputs(o, &output) != DXGI_ERROR_NOT_FOUND; o++)
            {
                list.push_back({ adapter, output });
                output.Reset();
            }
            adapter.Reset();
        }
    }

    HRESULT DescribeOutput(const OutputEntry& entry, D3DADAPTER_IDENTIFIER9* identifier)
    {
        if (!identifier) return D3DERR_INVALIDCALL;
        memset(identifier, 0, sizeof(*identifier));
        DXGI_ADAPTER_DESC1 adapter = {};
        DXGI_OUTPUT_DESC output = {};
        if (entry.adapter) entry.adapter->GetDesc1(&adapter);
        if (entry.output) entry.output->GetDesc(&output);
        WideCharToMultiByte(CP_ACP, 0, adapter.Description, -1, identifier->Description, MAX_DEVICE_IDENTIFIER_STRING - 1, nullptr, nullptr);
        WideCharToMultiByte(CP_ACP, 0, output.DeviceName, -1, identifier->DeviceName, sizeof(identifier->DeviceName) - 1, nullptr, nullptr);
        strcpy_s(identifier->Driver, DX11UsingDirect3D9() ? "Direct3D 9" : "Direct3D 11");
        identifier->VendorId = adapter.VendorId;
        identifier->DeviceId = adapter.DeviceId;
        identifier->SubSysId = adapter.SubSysId;
        identifier->Revision = adapter.Revision;
        // A stable identity for this output: the adapter's LUID plus the output's name.
        memcpy(&identifier->DeviceIdentifier, &adapter.AdapterLuid, sizeof(adapter.AdapterLuid));
        DWORD hash = 2166136261u;
        for (const WCHAR* c = output.DeviceName; *c; c++) hash = (hash ^ *c) * 16777619u;
        memcpy(reinterpret_cast<BYTE*>(&identifier->DeviceIdentifier) + sizeof(adapter.AdapterLuid), &hash, sizeof(hash));
        return D3D_OK;
    }

    HRESULT OutputMode(IDXGIOutput* output, D3DDISPLAYMODE* mode)
    {
        if (!mode) return D3DERR_INVALIDCALL;
        memset(mode, 0, sizeof(*mode));
        mode->Format = D3DFMT_X8R8G8B8;
        DXGI_OUTPUT_DESC desc = {};
        DEVMODEW dev = {};
        dev.dmSize = sizeof(dev);
        if (output && SUCCEEDED(output->GetDesc(&desc)) && EnumDisplaySettingsW(desc.DeviceName, ENUM_CURRENT_SETTINGS, &dev))
        {
            mode->Width = dev.dmPelsWidth;
            mode->Height = dev.dmPelsHeight;
            mode->RefreshRate = dev.dmDisplayFrequency;
            return D3D_OK;
        }
        mode->Width = GetSystemMetrics(SM_CXSCREEN);
        mode->Height = GetSystemMetrics(SM_CYSCREEN);
        mode->RefreshRate = 60;
        return D3D_OK;
    }
}

UINT DX11GetAdapterCount()
{
    std::vector<OutputEntry> list;
    EnumerateOutputs(list);
    return static_cast<UINT>(list.size());
}
HRESULT DX11GetAdapterIdentifier(UINT adapter, D3DADAPTER_IDENTIFIER9* identifier)
{
    std::vector<OutputEntry> list;
    EnumerateOutputs(list);
    return adapter < list.size() ? DescribeOutput(list[adapter], identifier) : D3DERR_INVALIDCALL;
}
HRESULT DX11GetAdapterDisplayMode(UINT adapter, D3DDISPLAYMODE* mode)
{
    std::vector<OutputEntry> list;
    EnumerateOutputs(list);
    return adapter < list.size() ? OutputMode(list[adapter].output.Get(), mode) : D3DERR_INVALIDCALL;
}
HMONITOR DX11GetAdapterMonitor(UINT adapter)
{
    std::vector<OutputEntry> list;
    EnumerateOutputs(list);
    DXGI_OUTPUT_DESC desc = {};
    if (adapter < list.size() && SUCCEEDED(list[adapter].output->GetDesc(&desc))) return desc.Monitor;
    return nullptr;
}

// ---------------------------------------------------------------------------
// Creation
// ---------------------------------------------------------------------------
static const char kBlitShaders[] =
    "cbuffer B : register(b0) { float4 pr; float4 ur; float4 col; };\n"
    "struct O { float4 p : SV_Position; float2 uv : TEXCOORD0; };\n"
    "O VS(uint id : SV_VertexID) { float2 c = float2(id & 1, id >> 1); O o;\n"
    "  o.p = float4(lerp(pr.xy, pr.zw, c), 0, 1); o.uv = lerp(ur.xy, ur.zw, c); return o; }\n"
    "Texture2D t : register(t0); SamplerState s : register(s0);\n"
    "float4 PST(O i) : SV_Target { return t.Sample(s, i.uv); }\n"
    "float4 PSC(O i) : SV_Target { return col; }\n";

HRESULT DX9CreateDevice(HWND window, UINT width, UINT height, UINT adapterOrdinal, DX11Device** out); // dx9backend.cpp

HRESULT DX11Device::Create(HWND window, UINT width, UINT height, UINT adapterOrdinal, DX11Device** out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out = nullptr;
    if (DX11UsingDirect3D9()) return DX9CreateDevice(window, width, height, adapterOrdinal, out);

    // d3d11.dll and dxgi.dll are delay-loaded; without them (Windows Vista before
    // its platform update) the caller falls back to the Direct3D 9 renderer.
    // Nothing can be drawn here without the shader compiler either.
    if (!DX11RuntimePresent() || !DX11CompilerPresent()) return D3DERR_NOTAVAILABLE;

    std::vector<OutputEntry> outputs;
    EnumerateOutputs(outputs);
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<IDXGIOutput> output;
    if (adapterOrdinal < outputs.size())
    {
        adapter = outputs[adapterOrdinal].adapter;
        output = outputs[adapterOrdinal].output;
    }

    static const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(adapter.Get(), adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, _countof(levels), D3D11_SDK_VERSION, &device, &level, &context);
    if (FAILED(hr) && adapter)
    {
        adapter.Reset();
        output.Reset();
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            levels, _countof(levels), D3D11_SDK_VERSION, &device, &level, &context);
    }
    if (FAILED(hr)) return hr;

    // Recording and video decoding touch the context from their own threads.
    ComPtr<ID3D10Multithread> threading;
    if (SUCCEEDED(context.As(&threading))) threading->SetMultithreadProtected(TRUE);

    DX11Device* self = new DX11Device();
    DX11DeviceImpl* impl = self->m_impl = new DX11DeviceImpl();
    impl->owner = self;
    impl->device = device;
    impl->context = context;
    impl->level = level;
    DX11SetFeatureLevel(level);
    if (!adapter)
    {
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IDXGIAdapter> base;
        if (SUCCEEDED(device.As(&dxgi)) && SUCCEEDED(dxgi->GetAdapter(&base))) base.As(&adapter);
        if (adapter) adapter->EnumOutputs(0, &output);
    }
    impl->adapter = adapter;
    impl->output = output;

    RECT client = {};
    GetClientRect(window, &client);
    impl->pp.BackBufferWidth = width ? width : max(1L, client.right);
    impl->pp.BackBufferHeight = height ? height : max(1L, client.bottom);
    impl->pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    impl->pp.BackBufferCount = 1;
    impl->pp.SwapEffect = D3DSWAPEFFECT_COPY;
    impl->pp.hDeviceWindow = window;
    impl->pp.Windowed = TRUE;
    impl->pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;

    D3D11_DEPTH_STENCIL_DESC depth = {};
    depth.DepthFunc = D3D11_COMPARISON_ALWAYS;
    hr = device->CreateDepthStencilState(&depth, &impl->noDepth);

    ComPtr<ID3DBlob> vs, pst, psc;
    const std::string blit(kBlitShaders);
    if (SUCCEEDED(hr)) hr = DX11CompileInternal(blit, "VS", "vs_4_0", &vs);
    if (SUCCEEDED(hr)) hr = DX11CompileInternal(blit, "PST", "ps_4_0", &pst);
    if (SUCCEEDED(hr)) hr = DX11CompileInternal(blit, "PSC", "ps_4_0", &psc);
    if (SUCCEEDED(hr)) hr = device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &impl->blitVS);
    if (SUCCEEDED(hr)) hr = device->CreatePixelShader(pst->GetBufferPointer(), pst->GetBufferSize(), nullptr, &impl->blitTexturePS);
    if (SUCCEEDED(hr)) hr = device->CreatePixelShader(psc->GetBufferPointer(), psc->GetBufferSize(), nullptr, &impl->blitColorPS);

    D3D11_BUFFER_DESC constants = { 48, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    if (SUCCEEDED(hr)) hr = device->CreateBuffer(&constants, nullptr, &impl->blitConstants);
    constants.ByteWidth = 112;
    if (SUCCEEDED(hr)) hr = device->CreateBuffer(&constants, nullptr, &impl->generatedConstants);

    D3D11_BLEND_DESC blend = {};
    blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (SUCCEEDED(hr)) hr = device->CreateBlendState(&blend, &impl->blitBlend);
    D3D11_RASTERIZER_DESC raster = {};
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    if (SUCCEEDED(hr)) hr = device->CreateRasterizerState(&raster, &impl->blitRaster);
    D3D11_SAMPLER_DESC sampler = {};
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.MaxAnisotropy = 1;
    sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    if (SUCCEEDED(hr)) hr = device->CreateSamplerState(&sampler, &impl->blitPoint);
    sampler.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    if (SUCCEEDED(hr)) hr = device->CreateSamplerState(&sampler, &impl->blitLinear);

    if (SUCCEEDED(hr)) hr = impl->CreateBackBuffer(impl->pp.BackBufferWidth, impl->pp.BackBufferHeight);
    if (FAILED(hr))
    {
        self->Release();
        return hr;
    }
    impl->SetDefaults();
    *out = self;
    return D3D_OK;
}

DX11Device::~DX11Device()
{
    if (!m_impl) return;
    m_impl->ReleaseState(m_impl->state);
    m_impl->ReleaseGenerated();
    if (m_impl->target) m_impl->target->Release();
    if (m_impl->backSurface) m_impl->backSurface->Release();
    if (m_impl->backBuffer) m_impl->backBuffer->Release();
    m_impl->ReleaseSwapChain();
    if (m_impl->context) { m_impl->context->ClearState(); m_impl->context->Flush(); }
    delete m_impl;
}

ID3D11Device* DX11Device::D3D() const { return m_impl ? m_impl->device.Get() : nullptr; }
ID3D11DeviceContext* DX11Device::Context() const { return m_impl ? m_impl->context.Get() : nullptr; }
IDXGISwapChain* DX11Device::SwapChain() const { return m_impl ? m_impl->chain.Get() : nullptr; }
HWND DX11Device::Window() const { return m_impl->pp.hDeviceWindow; }
DX11Texture* DX11Device::BackBufferTexture() const { return m_impl ? m_impl->backBuffer : nullptr; }

HRESULT DX11DeviceImpl::CreateBackBuffer(UINT width, UINT height)
{
    if (target) { target->Release(); target = nullptr; }
    if (backSurface) { backSurface->Release(); backSurface = nullptr; }
    if (backBuffer) { backBuffer->Release(); backBuffer = nullptr; }
    HRESULT hr = owner->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &backBuffer, nullptr);
    if (SUCCEEDED(hr)) hr = backBuffer->GetSurfaceLevel(0, &backSurface);
    if (FAILED(hr)) return hr;
    target = backSurface;
    target->AddRef();
    const float black[4] = { 0, 0, 0, 1 };
    context->ClearRenderTargetView(backBuffer->TargetView(), black);
    return D3D_OK;
}

void DX11DeviceImpl::RetainState(DX11DeviceState& s)
{
    for (auto*& t : s.tex) if (t) t->AddRef();
    if (s.decl) s.decl->AddRef();
    if (s.vs) s.vs->AddRef();
    if (s.ps) s.ps->AddRef();
}
void DX11DeviceImpl::ReleaseState(DX11DeviceState& s)
{
    for (auto*& t : s.tex) if (t) { t->Release(); t = nullptr; }
    if (s.decl) { s.decl->Release(); s.decl = nullptr; }
    if (s.vs) { s.vs->Release(); s.vs = nullptr; }
    if (s.ps) { s.ps->Release(); s.ps = nullptr; }
}

void DX11DeviceImpl::SetDefaults()
{
    ReleaseState(state);
    DX11DeviceState& s = state;
    memset(s.rs, 0, sizeof(s.rs));
    memset(s.tss, 0, sizeof(s.tss));
    memset(s.samp, 0, sizeof(s.samp));
    memset(s.psConst, 0, sizeof(s.psConst));
    memset(s.vsConst, 0, sizeof(s.vsConst));
    s.fvf = 0;
    s.rs[D3DRS_FILLMODE] = D3DFILL_SOLID;
    s.rs[D3DRS_SHADEMODE] = D3DSHADE_GOURAUD;
    s.rs[D3DRS_ZWRITEENABLE] = TRUE;
    s.rs[D3DRS_SRCBLEND] = D3DBLEND_ONE;
    s.rs[D3DRS_DESTBLEND] = D3DBLEND_ZERO;
    s.rs[D3DRS_CULLMODE] = D3DCULL_CCW;
    s.rs[D3DRS_ZFUNC] = D3DCMP_LESSEQUAL;
    s.rs[D3DRS_ALPHAFUNC] = D3DCMP_ALWAYS;
    s.rs[D3DRS_TEXTUREFACTOR] = 0xFFFFFFFF;
    s.rs[D3DRS_CLIPPING] = TRUE;
    s.rs[D3DRS_LIGHTING] = TRUE;
    s.rs[D3DRS_COLORVERTEX] = TRUE;
    s.rs[D3DRS_LOCALVIEWER] = TRUE;
    const float one = 1.0f;
    memcpy(&s.rs[D3DRS_POINTSIZE], &one, sizeof(one));
    s.rs[D3DRS_COLORWRITEENABLE] = 0xF;
    s.rs[D3DRS_BLENDOP] = D3DBLENDOP_ADD;
    s.rs[D3DRS_SRCBLENDALPHA] = D3DBLEND_ONE;
    s.rs[D3DRS_DESTBLENDALPHA] = D3DBLEND_ZERO;
    s.rs[D3DRS_BLENDOPALPHA] = D3DBLENDOP_ADD;
    for (UINT i = 0; i < DX11_TSS_STAGES; i++)
    {
        s.tss[i][D3DTSS_COLOROP] = i ? D3DTOP_DISABLE : D3DTOP_MODULATE;
        s.tss[i][D3DTSS_ALPHAOP] = i ? D3DTOP_DISABLE : D3DTOP_SELECTARG1;
        s.tss[i][D3DTSS_COLORARG1] = s.tss[i][D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
        s.tss[i][D3DTSS_COLORARG2] = s.tss[i][D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
        s.tss[i][D3DTSS_TEXCOORDINDEX] = i;
    }
    for (UINT i = 0; i < DX11_STAGES; i++)
    {
        s.samp[i][D3DSAMP_ADDRESSU] = s.samp[i][D3DSAMP_ADDRESSV] = s.samp[i][D3DSAMP_ADDRESSW] = D3DTADDRESS_WRAP;
        s.samp[i][D3DSAMP_MAGFILTER] = s.samp[i][D3DSAMP_MINFILTER] = D3DTEXF_POINT;
        s.samp[i][D3DSAMP_MIPFILTER] = D3DTEXF_NONE;
        s.samp[i][D3DSAMP_MAXANISOTROPY] = 1;
    }
    DX11MatrixIdentity(&s.world);
    DX11MatrixIdentity(&s.view);
    DX11MatrixIdentity(&s.proj);
    const UINT width = target ? target->Texture()->Width() : pp.BackBufferWidth;
    const UINT height = target ? target->Texture()->Height() : pp.BackBufferHeight;
    s.viewport = { 0, 0, width, height, 0.0f, 1.0f };
    SetRect(&s.scissor, 0, 0, width, height);
    psConstVersion++;
    vsConstVersion++;
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------
HRESULT DX11Device::BeginScene() { return D3D_OK; }
HRESULT DX11Device::EndScene() { return D3D_OK; }
void DX11Device::Flush() { DX11Lock lock(m_impl); m_impl->context->Flush(); }

void DX11DeviceImpl::ReleaseSwapChain()
{
    chainView.Reset();
    chain.Reset();
    chainWindow = nullptr;
    chainWidth = chainHeight = 0;
}

HRESULT DX11DeviceImpl::EnsureSwapChain()
{
    const HWND window = pp.hDeviceWindow;
    RECT client = {};
    if (!window || !GetClientRect(window, &client) || client.right <= 0 || client.bottom <= 0) return S_FALSE;
    const UINT width = client.right, height = client.bottom;
    if (chain && chainWindow == window && chainWidth == width && chainHeight == height && chainView) return S_OK;

    HRESULT hr = S_OK;
    if (chain && chainWindow == window)
    {
        chainView.Reset();
        context->OMSetRenderTargets(0, nullptr, nullptr);
        hr = chain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
        if (FAILED(hr)) ReleaseSwapChain();
    }
    if (!chain)
    {
        ComPtr<IDXGIFactory1> factory;
        hr = adapter ? adapter->GetParent(IID_PPV_ARGS(&factory)) : E_FAIL;
        if (FAILED(hr)) return hr;
        ComPtr<IDXGIFactory2> factory2;
        hr = E_FAIL;
        if (SUCCEEDED(factory.As(&factory2)))
        {
            DXGI_SWAP_CHAIN_DESC1 desc = {};
            desc.Width = width;
            desc.Height = height;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = 2;
            desc.Scaling = DXGI_SCALING_STRETCH;
            desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
            static const DXGI_SWAP_EFFECT effects[] = { static_cast<DXGI_SWAP_EFFECT>(4) /* FLIP_DISCARD */, DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL };
            for (DXGI_SWAP_EFFECT effect : effects)
            {
                desc.SwapEffect = effect;
                ComPtr<IDXGISwapChain1> chain1;
                hr = factory2->CreateSwapChainForHwnd(device.Get(), window, &desc, nullptr, nullptr, &chain1);
                if (SUCCEEDED(hr)) { chain1.As(&chain); break; }
            }
        }
        if (FAILED(hr) || !chain)
        {
            DXGI_SWAP_CHAIN_DESC desc = {};
            desc.BufferDesc.Width = width;
            desc.BufferDesc.Height = height;
            desc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = 1;
            desc.OutputWindow = window;
            desc.Windowed = TRUE;
            desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            hr = factory->CreateSwapChain(device.Get(), &desc, &chain);
        }
        if (FAILED(hr)) { DX11Log("swap chain creation failed 0x%08X", hr); return hr; }
        factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
        chainWindow = window;
    }
    ComPtr<ID3D11Texture2D> buffer;
    hr = chain->GetBuffer(0, IID_PPV_ARGS(&buffer));
    if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(buffer.Get(), nullptr, &chainView);
    if (FAILED(hr)) return hr;
    chainWidth = width;
    chainHeight = height;
    return S_OK;
}

HRESULT DX11DeviceImpl::Blit(ID3D11ShaderResourceView* source, UINT sourceWidth, UINT sourceHeight, const RECT* sourceRect,
    ID3D11RenderTargetView* dest, UINT destWidth, UINT destHeight, const RECT* destRect, bool linear, const float* color)
{
    if (!dest || !destWidth || !destHeight || (!source && !color)) return D3DERR_INVALIDCALL;
    RECT sr = { 0, 0, static_cast<LONG>(sourceWidth), static_cast<LONG>(sourceHeight) };
    RECT dr = { 0, 0, static_cast<LONG>(destWidth), static_cast<LONG>(destHeight) };
    if (sourceRect) sr = *sourceRect;
    if (destRect) dr = *destRect;
    float constants[12] = {};
    constants[0] = dr.left * 2.0f / destWidth - 1.0f;
    constants[1] = 1.0f - dr.top * 2.0f / destHeight;
    constants[2] = dr.right * 2.0f / destWidth - 1.0f;
    constants[3] = 1.0f - dr.bottom * 2.0f / destHeight;
    if (source)
    {
        constants[4] = static_cast<float>(sr.left) / sourceWidth;
        constants[5] = static_cast<float>(sr.top) / sourceHeight;
        constants[6] = static_cast<float>(sr.right) / sourceWidth;
        constants[7] = static_cast<float>(sr.bottom) / sourceHeight;
    }
    if (color) memcpy(&constants[8], color, 4 * sizeof(float));
    context->UpdateSubresource(blitConstants.Get(), 0, nullptr, constants, 0, 0);

    ID3D11ShaderResourceView* none[DX11_STAGES] = {};
    context->PSSetShaderResources(0, DX11_STAGES, none);
    context->OMSetRenderTargets(1, &dest, nullptr);
    const float factor[4] = { 1, 1, 1, 1 };
    context->OMSetBlendState(blitBlend.Get(), factor, 0xFFFFFFFF);
    context->OMSetDepthStencilState(noDepth.Get(), 0);
    context->RSSetState(blitRaster.Get());
    const D3D11_VIEWPORT viewport = { 0, 0, static_cast<float>(destWidth), static_cast<float>(destHeight), 0, 1 };
    context->RSSetViewports(1, &viewport);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    context->VSSetShader(blitVS.Get(), nullptr, 0);
    context->GSSetShader(nullptr, nullptr, 0);
    context->PSSetShader(source ? blitTexturePS.Get() : blitColorPS.Get(), nullptr, 0);
    ID3D11Buffer* buffer = blitConstants.Get();
    context->VSSetConstantBuffers(0, 1, &buffer);
    context->PSSetConstantBuffers(0, 1, &buffer);
    if (source)
    {
        context->PSSetShaderResources(0, 1, &source);
        ID3D11SamplerState* sampler = linear ? blitLinear.Get() : blitPoint.Get();
        context->PSSetSamplers(0, 1, &sampler);
    }
    context->Draw(4, 0);
    context->PSSetShaderResources(0, 1, none);
    return D3D_OK;
}

// For troubleshooting: BEATDROP_DX11_DUMP names a folder that receives the
// finished frame as a PNG every 120 frames.
void DX11DumpFrame(DX11Device* device)
{
    static wchar_t folder[MAX_PATH] = L"?";
    static UINT frame = 0;
    if (folder[0] == L'?' && !GetEnvironmentVariableW(L"BEATDROP_DX11_DUMP", folder, MAX_PATH)) folder[0] = 0;
    if (!folder[0] || ++frame % 120 != 0) return;
    DX11Surface* back = nullptr;
    if (FAILED(device->GetBackBuffer(0, 0, 0, &back)) || !back) return;
    wchar_t file[MAX_PATH + 32];
    swprintf_s(file, L"%s\\frame-%06u.png", folder, frame);
    DX11SaveSurfaceToFileW(file, D3DXIFF_PNG, back);
    back->Release();
}

HRESULT DX11Device::Present(const RECT* source, const RECT* dest, HWND, const void*)
{
    DX11Lock lock(m_impl);
    DX11DeviceImpl* p = m_impl;
    HRESULT hr = p->EnsureSwapChain();
    if (hr == S_FALSE) return D3D_OK; // nothing to show while the window has no area
    if (FAILED(hr)) return hr;
    const UINT width = p->backBuffer->Width(), height = p->backBuffer->Height();
    DX11DumpFrame(this);
    if (dest)
    {
        const float black[4] = { 0, 0, 0, 1 };
        p->context->ClearRenderTargetView(p->chainView.Get(), black);
    }
    const LONG sw = source ? source->right - source->left : static_cast<LONG>(width);
    const LONG sh = source ? source->bottom - source->top : static_cast<LONG>(height);
    const LONG dw = dest ? dest->right - dest->left : static_cast<LONG>(p->chainWidth);
    const LONG dh = dest ? dest->bottom - dest->top : static_cast<LONG>(p->chainHeight);
    p->Blit(p->backBuffer->View(), width, height, source, p->chainView.Get(), p->chainWidth, p->chainHeight, dest,
        sw != dw || sh != dh, nullptr);
    p->context->OMSetRenderTargets(0, nullptr, nullptr);
    UINT interval = 1;
    switch (p->pp.PresentationInterval)
    {
    case D3DPRESENT_INTERVAL_IMMEDIATE: interval = 0; break;
    case D3DPRESENT_INTERVAL_TWO: interval = 2; break;
    case D3DPRESENT_INTERVAL_THREE: interval = 3; break;
    case D3DPRESENT_INTERVAL_FOUR: interval = 4; break;
    }
    hr = p->chain->Present(interval, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) return D3DERR_DEVICELOST;
    return FAILED(hr) ? hr : D3D_OK;
}

HRESULT DX11Device::Reset(D3DPRESENT_PARAMETERS* parameters)
{
    if (!parameters) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    DX11DeviceImpl* p = m_impl;
    const HWND window = parameters->hDeviceWindow ? parameters->hDeviceWindow : p->pp.hDeviceWindow;
    RECT client = {};
    GetClientRect(window, &client);
    if (!parameters->BackBufferWidth) parameters->BackBufferWidth = max(1L, client.right);
    if (!parameters->BackBufferHeight) parameters->BackBufferHeight = max(1L, client.bottom);
    parameters->BackBufferFormat = D3DFMT_X8R8G8B8;
    parameters->hDeviceWindow = window;

    p->context->OMSetRenderTargets(0, nullptr, nullptr);
    ID3D11ShaderResourceView* none[DX11_STAGES] = {};
    p->context->PSSetShaderResources(0, DX11_STAGES, none);
    if (window != p->chainWindow) p->ReleaseSwapChain();
    p->pp = *parameters;
    const HRESULT hr = p->CreateBackBuffer(parameters->BackBufferWidth, parameters->BackBufferHeight);
    if (FAILED(hr)) return hr;
    p->SetDefaults();
    return D3D_OK;
}

HRESULT DX11Device::TestCooperativeLevel()
{
    return m_impl->device->GetDeviceRemovedReason() == S_OK ? D3D_OK : D3DERR_DEVICELOST;
}

HRESULT DX11Device::GetDeviceCaps(D3DCAPS9* caps)
{
    if (!caps) return D3DERR_INVALIDCALL;
    memset(caps, 0, sizeof(*caps));
    const bool eleven = m_impl->level >= D3D_FEATURE_LEVEL_11_0;
    caps->RasterCaps = D3DPRASTERCAPS_ANISOTROPY | D3DPRASTERCAPS_DITHER;
    caps->ShadeCaps = D3DPSHADECAPS_COLORGOURAUDRGB;
    caps->SrcBlendCaps = caps->DestBlendCaps = 0x1FFF;
    caps->TextureFilterCaps = D3DPTFILTERCAPS_MINFANISOTROPIC | D3DPTFILTERCAPS_MAGFANISOTROPIC;
    caps->MaxTextureWidth = caps->MaxTextureHeight = eleven ? 16384 : 8192;
    caps->MaxVolumeExtent = 2048;
    caps->MaxAnisotropy = 16;
    caps->MaxPrimitiveCount = 0x00FFFFFF;
    caps->MaxVertexIndex = 0x00FFFFFF;
    caps->MaxStreams = 1;
    caps->MaxTextureBlendStages = 8;
    caps->MaxPointSize = 256.0f;
    caps->ShadeCaps |= D3DPSHADECAPS_ALPHAGOURAUDBLEND;
    caps->VertexProcessingCaps = 1;
    caps->VertexShaderVersion = D3DVS_VERSION(3, 0);
    caps->PixelShaderVersion = D3DPS_VERSION(3, 0);
    caps->MaxSimultaneousTextures = 8;
    caps->NumSimultaneousRTs = 1;
    return D3D_OK;
}

HRESULT DX11Device::GetPresentParameters(D3DPRESENT_PARAMETERS* parameters)
{
    if (!parameters) return D3DERR_INVALIDCALL;
    *parameters = m_impl->pp;
    return D3D_OK;
}
HRESULT DX11Device::GetAdapterIdentifier(D3DADAPTER_IDENTIFIER9* identifier)
{
    return DescribeOutput({ m_impl->adapter, m_impl->output }, identifier);
}
HRESULT DX11Device::GetAdapterDisplayMode(D3DDISPLAYMODE* mode) { return OutputMode(m_impl->output.Get(), mode); }
HMONITOR DX11Device::GetAdapterMonitor()
{
    DXGI_OUTPUT_DESC desc = {};
    return m_impl->output && SUCCEEDED(m_impl->output->GetDesc(&desc)) ? desc.Monitor : nullptr;
}

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------
HRESULT DX11Device::SetRenderState(D3DRENDERSTATETYPE state, DWORD value)
{
    if (static_cast<UINT>(state) >= DX11GFX_RS_COUNT) return D3D_OK; // states with no Direct3D 11 meaning
    DX11Lock lock(m_impl);
    if (m_impl->recording) { m_impl->recorded.push_back({ 0, static_cast<WORD>(state), 0, value }); return D3D_OK; }
    m_impl->state.rs[state] = value;
    return D3D_OK;
}
HRESULT DX11Device::GetRenderState(D3DRENDERSTATETYPE state, DWORD* value)
{
    if (!value || static_cast<UINT>(state) >= DX11GFX_RS_COUNT) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    *value = m_impl->state.rs[state];
    return D3D_OK;
}
HRESULT DX11Device::SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value)
{
    if (stage >= DX11_TSS_STAGES || static_cast<UINT>(type) >= DX11GFX_TSS_COUNT) return D3D_OK;
    DX11Lock lock(m_impl);
    if (m_impl->recording) { m_impl->recorded.push_back({ 1, static_cast<WORD>(stage), static_cast<WORD>(type), value }); return D3D_OK; }
    m_impl->state.tss[stage][type] = value;
    return D3D_OK;
}
HRESULT DX11Device::GetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD* value)
{
    if (!value || stage >= DX11_TSS_STAGES || static_cast<UINT>(type) >= DX11GFX_TSS_COUNT) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    *value = m_impl->state.tss[stage][type];
    return D3D_OK;
}
HRESULT DX11Device::SetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD value)
{
    if (sampler >= DX11_STAGES || static_cast<UINT>(type) >= DX11GFX_SAMP_COUNT) return D3D_OK;
    DX11Lock lock(m_impl);
    if (m_impl->recording) { m_impl->recorded.push_back({ 2, static_cast<WORD>(sampler), static_cast<WORD>(type), value }); return D3D_OK; }
    m_impl->state.samp[sampler][type] = value;
    return D3D_OK;
}
HRESULT DX11Device::GetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD* value)
{
    if (!value || sampler >= DX11_STAGES || static_cast<UINT>(type) >= DX11GFX_SAMP_COUNT) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    *value = m_impl->state.samp[sampler][type];
    return D3D_OK;
}
HRESULT DX11Device::SetTexture(DWORD stage, DX11BaseTexture* texture)
{
    if (stage >= DX11_STAGES) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    DX11BaseTexture*& slot = m_impl->state.tex[stage];
    if (slot == texture) return D3D_OK;
    if (texture) texture->AddRef();
    if (slot) slot->Release();
    slot = texture;
    return D3D_OK;
}
HRESULT DX11Device::GetTexture(DWORD stage, DX11BaseTexture** texture)
{
    if (!texture || stage >= DX11_STAGES) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    *texture = m_impl->state.tex[stage];
    if (*texture) (*texture)->AddRef();
    return D3D_OK;
}
HRESULT DX11Device::SetFVF(DWORD fvf)
{
    DX11Lock lock(m_impl);
    if (m_impl->state.decl) { m_impl->state.decl->Release(); m_impl->state.decl = nullptr; }
    m_impl->state.fvf = fvf;
    return D3D_OK;
}
HRESULT DX11Device::SetVertexDeclaration(DX11VertexDeclaration* declaration)
{
    DX11Lock lock(m_impl);
    if (declaration) declaration->AddRef();
    if (m_impl->state.decl) m_impl->state.decl->Release();
    m_impl->state.decl = declaration;
    if (declaration) m_impl->state.fvf = 0;
    return D3D_OK;
}
HRESULT DX11Device::SetVertexShader(DX11VertexShader* shader)
{
    DX11Lock lock(m_impl);
    if (shader) shader->AddRef();
    if (m_impl->state.vs) m_impl->state.vs->Release();
    m_impl->state.vs = shader;
    return D3D_OK;
}
HRESULT DX11Device::GetVertexShader(DX11VertexShader** shader)
{
    if (!shader) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    *shader = m_impl->state.vs;
    if (*shader) (*shader)->AddRef();
    return D3D_OK;
}
HRESULT DX11Device::SetPixelShader(DX11PixelShader* shader)
{
    DX11Lock lock(m_impl);
    if (shader) shader->AddRef();
    if (m_impl->state.ps) m_impl->state.ps->Release();
    m_impl->state.ps = shader;
    return D3D_OK;
}
HRESULT DX11Device::GetPixelShader(DX11PixelShader** shader)
{
    if (!shader) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    *shader = m_impl->state.ps;
    if (*shader) (*shader)->AddRef();
    return D3D_OK;
}

void DX11Device::SetConstantBytes(bool vertex, UINT offset, const void* data, UINT bytes)
{
    if (!data || offset >= DX11_CONST_BYTES) return;
    if (bytes > DX11_CONST_BYTES - offset) bytes = DX11_CONST_BYTES - offset;
    DX11Lock lock(m_impl);
    BYTE* memory = vertex ? m_impl->state.vsConst : m_impl->state.psConst;
    if (memcmp(memory + offset, data, bytes) == 0) return;
    memcpy(memory + offset, data, bytes);
    (vertex ? m_impl->vsConstVersion : m_impl->psConstVersion)++;
}
HRESULT DX11Device::SetPixelShaderConstantF(UINT start, const float* data, UINT vectors)
{
    SetConstantBytes(false, start * 16, data, vectors * 16);
    return D3D_OK;
}
HRESULT DX11Device::GetPixelShaderConstantF(UINT start, float* data, UINT vectors)
{
    if (!data || (start + vectors) * 16 > DX11_CONST_BYTES) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    memcpy(data, m_impl->state.psConst + start * 16, vectors * 16);
    return D3D_OK;
}
HRESULT DX11Device::SetVertexShaderConstantF(UINT start, const float* data, UINT vectors)
{
    SetConstantBytes(true, start * 16, data, vectors * 16);
    return D3D_OK;
}

HRESULT DX11Device::SetTransform(D3DTRANSFORMSTATETYPE state, const DX11Matrix* matrix)
{
    if (!matrix) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    switch (state)
    {
    case D3DTS_WORLD: m_impl->state.world = *matrix; break;
    case D3DTS_VIEW: m_impl->state.view = *matrix; break;
    case D3DTS_PROJECTION: m_impl->state.proj = *matrix; break;
    default: break;
    }
    return D3D_OK;
}
HRESULT DX11Device::GetTransform(D3DTRANSFORMSTATETYPE state, DX11Matrix* matrix)
{
    if (!matrix) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    switch (state)
    {
    case D3DTS_WORLD: *matrix = m_impl->state.world; break;
    case D3DTS_VIEW: *matrix = m_impl->state.view; break;
    case D3DTS_PROJECTION: *matrix = m_impl->state.proj; break;
    default: DX11MatrixIdentity(matrix); break;
    }
    return D3D_OK;
}
HRESULT DX11Device::SetViewport(const D3DVIEWPORT9* viewport)
{
    if (!viewport) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    m_impl->state.viewport = *viewport;
    return D3D_OK;
}
HRESULT DX11Device::GetViewport(D3DVIEWPORT9* viewport)
{
    if (!viewport) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    *viewport = m_impl->state.viewport;
    return D3D_OK;
}
HRESULT DX11Device::SetScissorRect(const RECT* rect)
{
    if (!rect) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    m_impl->state.scissor = *rect;
    return D3D_OK;
}

HRESULT DX11Device::SetRenderTarget(DWORD index, DX11Surface* surface)
{
    if (index != 0) return surface ? D3DERR_INVALIDCALL : D3D_OK;
    if (!surface || !surface->Texture() || !surface->Texture()->TargetView()) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    surface->AddRef();
    if (m_impl->target) m_impl->target->Release();
    m_impl->target = surface;
    // As in Direct3D 9, a new target resets the viewport and scissor to cover it.
    const UINT width = surface->Texture()->Width(), height = surface->Texture()->Height();
    m_impl->state.viewport = { 0, 0, width, height, 0.0f, 1.0f };
    SetRect(&m_impl->state.scissor, 0, 0, width, height);
    return D3D_OK;
}
HRESULT DX11Device::GetRenderTarget(DWORD index, DX11Surface** surface)
{
    if (!surface) return D3DERR_INVALIDCALL;
    *surface = nullptr;
    if (index != 0) return D3DERR_NOTFOUND;
    DX11Lock lock(m_impl);
    *surface = m_impl->target;
    if (*surface) (*surface)->AddRef();
    return D3D_OK;
}
// The renderer never had a depth buffer; these exist for completeness.
HRESULT DX11Device::SetDepthStencilSurface(DX11Surface*) { return D3D_OK; }
HRESULT DX11Device::GetDepthStencilSurface(DX11Surface** surface)
{
    if (surface) *surface = nullptr;
    return D3DERR_NOTFOUND;
}
HRESULT DX11Device::GetBackBuffer(UINT, UINT, int, DX11Surface** surface)
{
    if (!surface) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    *surface = m_impl->backSurface;
    if (*surface) (*surface)->AddRef();
    return *surface ? D3D_OK : D3DERR_INVALIDCALL;
}

HRESULT DX11Device::CreateStateBlock(int, DX11StateBlock** block)
{
    if (!block) return D3DERR_INVALIDCALL;
    DX11StateBlock* b = new DX11StateBlock();
    b->m_device = this;
    b->m_state = new DX11DeviceState();
    memset(b->m_state->tex, 0, sizeof(b->m_state->tex));
    b->m_state->decl = nullptr;
    b->m_state->vs = nullptr;
    b->m_state->ps = nullptr;
    b->Capture();
    *block = b;
    return D3D_OK;
}
HRESULT DX11Device::BeginStateBlock()
{
    DX11Lock lock(m_impl);
    if (m_impl->recording) return D3DERR_INVALIDCALL;
    m_impl->recording = true;
    m_impl->recorded.clear();
    return D3D_OK;
}
HRESULT DX11Device::EndStateBlock(DX11StateBlock** block)
{
    DX11Lock lock(m_impl);
    if (!m_impl->recording) return D3DERR_INVALIDCALL;
    m_impl->recording = false;
    if (!block) return D3DERR_INVALIDCALL;
    DX11StateBlock* b = new DX11StateBlock();
    b->m_device = this;
    b->m_recorded = true;
    b->m_entries = m_impl->recorded;
    m_impl->recorded.clear();
    *block = b;
    return D3D_OK;
}
static DWORD* RecordedSlot(DX11DeviceState& state, const DX11StateBlock::Entry& e)
{
    switch (e.kind)
    {
    case 0: return e.a < DX11GFX_RS_COUNT ? &state.rs[e.a] : nullptr;
    case 1: return (e.a < DX11_TSS_STAGES && e.b < DX11GFX_TSS_COUNT) ? &state.tss[e.a][e.b] : nullptr;
    case 2: return (e.a < DX11_STAGES && e.b < DX11GFX_SAMP_COUNT) ? &state.samp[e.a][e.b] : nullptr;
    }
    return nullptr;
}
DX11StateBlock::~DX11StateBlock()
{
    if (m_state)
    {
        m_device->Impl()->ReleaseState(*m_state);
        delete m_state;
    }
}
HRESULT DX11StateBlock::Capture()
{
    DX11DeviceImpl* p = m_device->Impl();
    DX11Lock lock(p);
    if (m_recorded)
    {
        for (Entry& e : m_entries) if (DWORD* slot = RecordedSlot(p->state, e)) e.value = *slot;
        return D3D_OK;
    }
    p->ReleaseState(*m_state);
    *m_state = p->state;
    p->RetainState(*m_state);
    return D3D_OK;
}
HRESULT DX11StateBlock::Apply()
{
    DX11DeviceImpl* p = m_device->Impl();
    DX11Lock lock(p);
    if (m_recorded)
    {
        for (const Entry& e : m_entries) if (DWORD* slot = RecordedSlot(p->state, e)) *slot = e.value;
        return D3D_OK;
    }
    p->RetainState(*m_state);       // the references the device will hold
    p->ReleaseState(p->state);
    p->state = *m_state;
    p->psConstVersion++;
    p->vsConstVersion++;
    return D3D_OK;
}

HRESULT DX11Device::CreateQuery(int type, DX11Query** query)
{
    if (type != D3DQUERYTYPE_EVENT) return D3DERR_NOTAVAILABLE;
    if (!query) return D3D_OK; // asking whether the query type is supported
    const D3D11_QUERY_DESC desc = { D3D11_QUERY_EVENT, 0 };
    ComPtr<ID3D11Query> q;
    const HRESULT hr = m_impl->device->CreateQuery(&desc, &q);
    if (FAILED(hr)) return hr;
    DX11Query* result = new DX11Query();
    result->m_device = this;
    result->m_query = q;
    *query = result;
    return D3D_OK;
}
HRESULT DX11Query::Issue(DWORD)
{
    DX11Lock lock(m_device->Impl());
    m_device->Context()->End(m_query.Get());
    return D3D_OK;
}
HRESULT DX11Query::GetData(void* data, DWORD size, DWORD flags)
{
    DX11Lock lock(m_device->Impl());
    BOOL done = FALSE;
    const HRESULT hr = m_device->Context()->GetData(m_query.Get(), &done, sizeof(done),
        (flags & D3DGETDATA_FLUSH) ? 0 : D3D11_ASYNC_GETDATA_DONOTFLUSH);
    if (FAILED(hr)) return D3DERR_DEVICELOST;
    if (hr == S_OK && data && size >= sizeof(BOOL)) *static_cast<BOOL*>(data) = done;
    return hr;
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------
namespace
{
    D3D11_BLEND AlphaFactor(DWORD colorFactor)
    {
        switch (colorFactor)
        {
        case D3DBLEND_SRCCOLOR: return D3D11_BLEND_SRC_ALPHA;
        case D3DBLEND_INVSRCCOLOR: return D3D11_BLEND_INV_SRC_ALPHA;
        case D3DBLEND_DESTCOLOR: return D3D11_BLEND_DEST_ALPHA;
        case D3DBLEND_INVDESTCOLOR: return D3D11_BLEND_INV_DEST_ALPHA;
        }
        return static_cast<D3D11_BLEND>(colorFactor);
    }
    DWORD ValidBlend(DWORD factor, DWORD fallback) { return factor >= D3DBLEND_ZERO && factor <= D3DBLEND_SRCALPHASAT ? factor : fallback; }
    DWORD ValidOp(DWORD op) { return op >= D3DBLENDOP_ADD && op <= D3DBLENDOP_MAX ? op : D3DBLENDOP_ADD; }
    D3D11_TEXTURE_ADDRESS_MODE Address(DWORD mode)
    {
        return mode >= D3DTADDRESS_WRAP && mode <= D3DTADDRESS_BORDER ? static_cast<D3D11_TEXTURE_ADDRESS_MODE>(mode) : D3D11_TEXTURE_ADDRESS_WRAP;
    }

    ID3D11BlendState* BlendState(DX11DeviceImpl* p)
    {
        const DWORD* rs = p->state.rs;
        BYTE key[9] = {};
        key[0] = rs[D3DRS_ALPHABLENDENABLE] ? 1 : 0;
        key[8] = static_cast<BYTE>(rs[D3DRS_COLORWRITEENABLE] & 0xF);
        if (key[0])
        {
            key[1] = static_cast<BYTE>(ValidBlend(rs[D3DRS_SRCBLEND], D3DBLEND_ONE));
            key[2] = static_cast<BYTE>(ValidBlend(rs[D3DRS_DESTBLEND], D3DBLEND_ZERO));
            key[3] = static_cast<BYTE>(ValidOp(rs[D3DRS_BLENDOP]));
            if (rs[D3DRS_SEPARATEALPHABLENDENABLE])
            {
                key[4] = static_cast<BYTE>(ValidBlend(rs[D3DRS_SRCBLENDALPHA], D3DBLEND_ONE));
                key[5] = static_cast<BYTE>(ValidBlend(rs[D3DRS_DESTBLENDALPHA], D3DBLEND_ZERO));
                key[6] = static_cast<BYTE>(ValidOp(rs[D3DRS_BLENDOPALPHA]));
            }
            else
            {
                key[4] = static_cast<BYTE>(AlphaFactor(key[1]));
                key[5] = static_cast<BYTE>(AlphaFactor(key[2]));
                key[6] = key[3];
            }
        }
        const std::string k(reinterpret_cast<const char*>(key), sizeof(key));
        auto found = p->blendStates.find(k);
        if (found != p->blendStates.end()) return found->second.Get();
        D3D11_BLEND_DESC desc = {};
        D3D11_RENDER_TARGET_BLEND_DESC& rt = desc.RenderTarget[0];
        rt.BlendEnable = key[0];
        rt.SrcBlend = key[0] ? static_cast<D3D11_BLEND>(key[1]) : D3D11_BLEND_ONE;
        rt.DestBlend = key[0] ? static_cast<D3D11_BLEND>(key[2]) : D3D11_BLEND_ZERO;
        rt.BlendOp = key[0] ? static_cast<D3D11_BLEND_OP>(key[3]) : D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha = key[0] ? static_cast<D3D11_BLEND>(key[4]) : D3D11_BLEND_ONE;
        rt.DestBlendAlpha = key[0] ? static_cast<D3D11_BLEND>(key[5]) : D3D11_BLEND_ZERO;
        rt.BlendOpAlpha = key[0] ? static_cast<D3D11_BLEND_OP>(key[6]) : D3D11_BLEND_OP_ADD;
        // D3DCOLORWRITEENABLE and D3D11_COLOR_WRITE_ENABLE use the same bits.
        rt.RenderTargetWriteMask = key[8];
        ComPtr<ID3D11BlendState> created;
        if (FAILED(p->device->CreateBlendState(&desc, &created))) return p->blitBlend.Get();
        p->blendStates[k] = created;
        return created.Get();
    }

    ID3D11RasterizerState* RasterState(DX11DeviceImpl* p, bool screenSpace, bool points)
    {
        const DWORD* rs = p->state.rs;
        const UINT fill = rs[D3DRS_FILLMODE] == D3DFILL_SOLID ? 0 : 1;
        // Points have no facing in Direct3D 9, so the quads that stand in for large ones are never culled.
        const UINT cull = points ? 0 : rs[D3DRS_CULLMODE] == D3DCULL_CW ? 1 : rs[D3DRS_CULLMODE] == D3DCULL_CCW ? 2 : 0;
        const UINT scissor = rs[D3DRS_SCISSORTESTENABLE] ? 1 : 0;
        const UINT key = fill | (cull << 1) | (scissor << 3) | ((screenSpace ? 1u : 0u) << 4);
        auto found = p->rasterStates.find(key);
        if (found != p->rasterStates.end()) return found->second.Get();
        D3D11_RASTERIZER_DESC desc = {};
        desc.FillMode = fill ? D3D11_FILL_WIREFRAME : D3D11_FILL_SOLID;
        // Clockwise triangles face the viewer, as in Direct3D 9.
        desc.CullMode = cull == 1 ? D3D11_CULL_FRONT : cull == 2 ? D3D11_CULL_BACK : D3D11_CULL_NONE;
        desc.ScissorEnable = scissor;
        desc.DepthClipEnable = !screenSpace; // pre-transformed vertices were never clipped
        ComPtr<ID3D11RasterizerState> created;
        if (FAILED(p->device->CreateRasterizerState(&desc, &created))) return p->blitRaster.Get();
        p->rasterStates[key] = created;
        return created.Get();
    }

    ID3D11SamplerState* SamplerState(DX11DeviceImpl* p, UINT stage)
    {
        const DWORD* s = p->state.samp[stage];
        const BYTE key[7] = {
            static_cast<BYTE>(Address(s[D3DSAMP_ADDRESSU])), static_cast<BYTE>(Address(s[D3DSAMP_ADDRESSV])),
            static_cast<BYTE>(Address(s[D3DSAMP_ADDRESSW])), static_cast<BYTE>(min(s[D3DSAMP_MAGFILTER], 3ul)),
            static_cast<BYTE>(min(s[D3DSAMP_MINFILTER], 3ul)), static_cast<BYTE>(min(s[D3DSAMP_MIPFILTER], 3ul)),
            static_cast<BYTE>(max(1ul, min(s[D3DSAMP_MAXANISOTROPY], 16ul))) };
        const std::string k(reinterpret_cast<const char*>(key), sizeof(key));
        auto found = p->samplerStates.find(k);
        if (found != p->samplerStates.end()) return found->second.Get();
        D3D11_SAMPLER_DESC desc = {};
        desc.AddressU = static_cast<D3D11_TEXTURE_ADDRESS_MODE>(key[0]);
        desc.AddressV = static_cast<D3D11_TEXTURE_ADDRESS_MODE>(key[1]);
        desc.AddressW = static_cast<D3D11_TEXTURE_ADDRESS_MODE>(key[2]);
        desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
        desc.MaxAnisotropy = 1;
        if (key[3] == D3DTEXF_ANISOTROPIC || key[4] == D3DTEXF_ANISOTROPIC)
        {
            desc.Filter = D3D11_FILTER_ANISOTROPIC;
            desc.MaxAnisotropy = key[6];
        }
        else
        {
            UINT filter = 0;
            if (key[4] >= D3DTEXF_LINEAR) filter |= 0x10; // minification
            if (key[3] >= D3DTEXF_LINEAR) filter |= 0x04; // magnification
            if (key[5] >= D3DTEXF_LINEAR) filter |= 0x01; // between mip levels
            desc.Filter = static_cast<D3D11_FILTER>(filter);
        }
        desc.MaxLOD = key[5] == D3DTEXF_NONE ? 0.0f : FLT_MAX;
        ComPtr<ID3D11SamplerState> created;
        if (FAILED(p->device->CreateSamplerState(&desc, &created))) return p->blitPoint.Get();
        p->samplerStates[k] = created;
        return created.Get();
    }
}

HRESULT DX11DeviceImpl::PrepareDraw(D3DPRIMITIVETYPE type, bool& expandPoints)
{
    DX11DeviceState& s = state;
    const DX11Layout* layout = CurrentLayout();
    if (!layout || !target) return D3DERR_INVALIDCALL;
    DX11Texture* targetTexture = target->Texture();

    const bool flat = !s.vs && !s.ps && s.rs[D3DRS_SHADEMODE] == D3DSHADE_FLAT;
    DX11PixelShader* ps = s.ps ? s.ps : FixedFunctionPixelShader(s.vs, flat);
    if (!ps) return D3DERR_INVALIDCALL;
    const bool fixedPixels = !s.ps;

    float pointSize = 1.0f;
    memcpy(&pointSize, &s.rs[D3DRS_POINTSIZE], sizeof(pointSize));
    expandPoints = type == D3DPT_POINTLIST && !s.vs && pointSize > 1.5f;

    ID3D11VertexShader* vertexShader = nullptr;
    ID3DBlob* vertexCode = nullptr;
    UINT vertexId = 0;
    if (s.vs)
    {
        vertexShader = s.vs->m_shader.Get();
        vertexCode = s.vs->m_code.Get();
        vertexId = s.vs->m_id;
        LinkCompatible(s.vs, ps);
    }
    else
    {
        DX11GeneratedVS* generated = GeneratedVertexShader(*layout, ps, flat, expandPoints);
        if (!generated) return D3DERR_INVALIDCALL;
        vertexShader = generated->shader.Get();
        vertexCode = generated->code.Get();
        vertexId = generated->id;
    }
    ID3D11InputLayout* inputLayout = InputLayout(*layout, vertexId, vertexCode);
    if (!inputLayout) return D3DERR_INVALIDCALL;

    // Output first: binding a target unbinds it wherever it is still set as a texture.
    ID3D11RenderTargetView* view = targetTexture->TargetView();
    context->OMSetRenderTargets(1, &view, nullptr);
    const float factor[4] = { 1, 1, 1, 1 };
    context->OMSetBlendState(BlendState(this), factor, 0xFFFFFFFF);
    context->OMSetDepthStencilState(noDepth.Get(), 0);
    if (targetTexture->m_autoMips) targetTexture->m_mipsDirty = true;

    context->RSSetState(RasterState(this, layout->rhw, expandPoints));
    // Direct3D 9 put pixel centres on whole numbers, Direct3D 11 on halves.
    // Shifting the viewport half a pixel keeps every texel offset the renderer
    // and the presets compute exactly where it was.
    const D3D11_VIEWPORT viewport = { s.viewport.X + 0.5f, s.viewport.Y + 0.5f, static_cast<float>(s.viewport.Width),
        static_cast<float>(s.viewport.Height), s.viewport.MinZ, s.viewport.MaxZ };
    context->RSSetViewports(1, &viewport);
    if (s.rs[D3DRS_SCISSORTESTENABLE])
    {
        const D3D11_RECT scissor = { s.scissor.left, s.scissor.top, s.scissor.right, s.scissor.bottom };
        context->RSSetScissorRects(1, &scissor);
    }

    context->IASetInputLayout(inputLayout);
    context->VSSetShader(vertexShader, nullptr, 0);
    context->GSSetShader(nullptr, nullptr, 0);
    context->PSSetShader(ps->m_shader.Get(), nullptr, 0);

    // Constants
    if (s.vs)
    {
        ID3D11Buffer* buffer = s.vs->m_constants.Get();
        if (buffer && s.vs->m_constVersion != vsConstVersion)
        {
            context->UpdateSubresource(buffer, 0, nullptr, s.vsConst, 0, 0);
            s.vs->m_constVersion = vsConstVersion;
        }
        context->VSSetConstantBuffers(0, 1, &buffer);
    }
    else
    {
        struct { DX11Matrix transform; float viewport[4]; float point[4]; } constants;
        constants.transform = s.world * s.view * s.proj;
        constants.viewport[0] = static_cast<float>(s.viewport.X);
        constants.viewport[1] = static_cast<float>(s.viewport.Y);
        constants.viewport[2] = s.viewport.Width ? 1.0f / s.viewport.Width : 1.0f;
        constants.viewport[3] = s.viewport.Height ? 1.0f / s.viewport.Height : 1.0f;
        constants.point[0] = pointSize * constants.viewport[2];
        constants.point[1] = pointSize * constants.viewport[3];
        constants.point[2] = constants.point[3] = 0;
        context->UpdateSubresource(generatedConstants.Get(), 0, nullptr, &constants, 0, 0);
        ID3D11Buffer* buffer = generatedConstants.Get();
        context->VSSetConstantBuffers(0, 1, &buffer);
    }
    {
        ID3D11Buffer* buffer = ps->m_constants.Get();
        if (buffer && ps->m_constVersion != psConstVersion)
        {
            context->UpdateSubresource(buffer, 0, nullptr, s.psConst, 0, 0);
            ps->m_constVersion = psConstVersion;
        }
        context->PSSetConstantBuffers(0, 1, &buffer);
    }

    // Textures and samplers
    ID3D11ShaderResourceView* views[DX11_STAGES] = {};
    ID3D11SamplerState* samplers[DX11_STAGES] = {};
    auto bind = [&](UINT stage, UINT textureSlot, UINT samplerSlot)
    {
        if (stage >= DX11_STAGES || textureSlot >= DX11_STAGES || samplerSlot >= DX11_STAGES) return;
        DX11BaseTexture* texture = s.tex[stage];
        if (texture && texture->m_resource.Get() != targetTexture->m_resource.Get() && texture->m_view)
        {
            if (texture->m_autoMips && texture->m_mipsDirty) texture->GenerateMipSubLevels();
            views[textureSlot] = texture->m_view.Get();
        }
        samplers[samplerSlot] = SamplerState(this, stage);
    };
    if (fixedPixels)
    {
        for (UINT i = 0; i < DX11_FF_STAGES; i++) bind(i, i, i);
    }
    else
    {
        for (const DX11ShaderParam& param : ps->m_info.params)
            if (param.set == D3DXRS_SAMPLER) bind(param.samplerSlot, param.textureSlot, param.samplerSlot);
    }
    context->PSSetShaderResources(0, DX11_STAGES, views);
    context->PSSetSamplers(0, DX11_STAGES, samplers);
    return D3D_OK;
}

HRESULT DX11DeviceImpl::UploadVertices(const void* data, UINT bytes, UINT stride, UINT& offset)
{
    if (!vertexBuffer || bytes > vertexBytes)
    {
        vertexBytes = max(bytes * 2, 1u << 20);
        const D3D11_BUFFER_DESC desc = { vertexBytes, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
        vertexBuffer.Reset();
        const HRESULT hr = device->CreateBuffer(&desc, nullptr, &vertexBuffer);
        if (FAILED(hr)) { vertexBytes = 0; return hr; }
        vertexPos = vertexBytes; // forces a discard below
    }
    const bool discard = vertexPos + bytes > vertexBytes;
    if (discard) vertexPos = 0;
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    const HRESULT hr = context->Map(vertexBuffer.Get(), 0, discard ? D3D11_MAP_WRITE_DISCARD : D3D11_MAP_WRITE_NO_OVERWRITE, 0, &mapped);
    if (FAILED(hr)) return hr;
    memcpy(static_cast<BYTE*>(mapped.pData) + vertexPos, data, bytes);
    context->Unmap(vertexBuffer.Get(), 0);
    offset = vertexPos;
    vertexPos += (bytes + 15) & ~15u;
    ID3D11Buffer* buffer = vertexBuffer.Get();
    context->IASetVertexBuffers(0, 1, &buffer, &stride, &offset);
    return D3D_OK;
}

HRESULT DX11DeviceImpl::UploadIndices(const void* data, UINT bytes, UINT indexSize, UINT& firstIndex)
{
    if (!indexBuffer || bytes > indexBytes)
    {
        indexBytes = max(bytes * 2, 1u << 18);
        const D3D11_BUFFER_DESC desc = { indexBytes, D3D11_USAGE_DYNAMIC, D3D11_BIND_INDEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
        indexBuffer.Reset();
        const HRESULT hr = device->CreateBuffer(&desc, nullptr, &indexBuffer);
        if (FAILED(hr)) { indexBytes = 0; return hr; }
        indexPos = indexBytes;
    }
    const bool discard = indexPos + bytes > indexBytes;
    if (discard) indexPos = 0;
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    const HRESULT hr = context->Map(indexBuffer.Get(), 0, discard ? D3D11_MAP_WRITE_DISCARD : D3D11_MAP_WRITE_NO_OVERWRITE, 0, &mapped);
    if (FAILED(hr)) return hr;
    memcpy(static_cast<BYTE*>(mapped.pData) + indexPos, data, bytes);
    context->Unmap(indexBuffer.Get(), 0);
    firstIndex = indexPos / indexSize;
    indexPos += (bytes + 3) & ~3u;
    context->IASetIndexBuffer(indexBuffer.Get(), indexSize == 2 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT, 0);
    return D3D_OK;
}

HRESULT DX11Device::Clear(DWORD count, const D3DRECT* rects, DWORD flags, D3DCOLOR color, float, DWORD)
{
    if (!(flags & D3DCLEAR_TARGET)) return D3D_OK;
    DX11Lock lock(m_impl);
    DX11DeviceImpl* p = m_impl;
    if (!p->target) return D3DERR_INVALIDCALL;
    DX11Texture* texture = p->target->Texture();
    const float rgba[4] = { ((color >> 16) & 0xFF) / 255.0f, ((color >> 8) & 0xFF) / 255.0f, (color & 0xFF) / 255.0f, (color >> 24) / 255.0f };
    const D3DVIEWPORT9& vp = p->state.viewport;
    const bool whole = vp.X == 0 && vp.Y == 0 && vp.Width >= texture->Width() && vp.Height >= texture->Height();
    if (texture->m_autoMips) texture->m_mipsDirty = true;
    if (whole && (!count || !rects))
    {
        p->context->ClearRenderTargetView(texture->TargetView(), rgba);
        return D3D_OK;
    }
    // Clears are confined to the viewport, and to the given rectangles inside it.
    const RECT view = { static_cast<LONG>(vp.X), static_cast<LONG>(vp.Y), static_cast<LONG>(vp.X + vp.Width), static_cast<LONG>(vp.Y + vp.Height) };
    const UINT n = (count && rects) ? count : 1;
    for (UINT i = 0; i < n; i++)
    {
        RECT area = view;
        if (count && rects)
        {
            const RECT given = { rects[i].x1, rects[i].y1, rects[i].x2, rects[i].y2 };
            if (!IntersectRect(&area, &view, &given)) continue;
        }
        p->Blit(nullptr, 0, 0, nullptr, texture->TargetView(), texture->Width(), texture->Height(), &area, false, rgba);
    }
    return D3D_OK;
}

static UINT VertexCount(D3DPRIMITIVETYPE type, UINT primitives)
{
    switch (type)
    {
    case D3DPT_POINTLIST: return primitives;
    case D3DPT_LINELIST: return primitives * 2;
    case D3DPT_LINESTRIP: return primitives + 1;
    case D3DPT_TRIANGLELIST: return primitives * 3;
    case D3DPT_TRIANGLESTRIP:
    case D3DPT_TRIANGLEFAN: return primitives + 2;
    }
    return 0;
}
static D3D11_PRIMITIVE_TOPOLOGY Topology(D3DPRIMITIVETYPE type, bool expandPoints)
{
    switch (type)
    {
    case D3DPT_POINTLIST: return expandPoints ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST : D3D11_PRIMITIVE_TOPOLOGY_POINTLIST;
    case D3DPT_LINELIST: return D3D11_PRIMITIVE_TOPOLOGY_LINELIST;
    case D3DPT_LINESTRIP: return D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP;
    case D3DPT_TRIANGLESTRIP: return D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
    default: return D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    }
}

HRESULT DX11Device::DrawPrimitiveUP(D3DPRIMITIVETYPE type, UINT primitives, const void* vertices, UINT stride)
{
    if (!vertices || !stride || !primitives) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    DX11DeviceImpl* p = m_impl;
    bool expandPoints = false;
    const HRESULT prepared = p->PrepareDraw(type, expandPoints);
    if (FAILED(prepared)) return prepared;

    UINT count = VertexCount(type, primitives);
    const BYTE* source = static_cast<const BYTE*>(vertices);
    if (type == D3DPT_TRIANGLEFAN)
    {
        // Direct3D 11 has no fans. The hub goes last so that flat shading still
        // takes its colour from the same vertex as before.
        p->scratch.resize(static_cast<size_t>(primitives) * 3 * stride);
        BYTE* out = p->scratch.data();
        for (UINT i = 0; i < primitives; i++)
        {
            memcpy(out, source + static_cast<size_t>(i + 1) * stride, stride); out += stride;
            memcpy(out, source + static_cast<size_t>(i + 2) * stride, stride); out += stride;
            memcpy(out, source, stride); out += stride;
        }
        source = p->scratch.data();
        count = primitives * 3;
    }
    else if (expandPoints)
    {
        // Large points become two triangles; the vertex shader moves the corners apart.
        p->scratch.resize(static_cast<size_t>(primitives) * 6 * stride);
        BYTE* out = p->scratch.data();
        for (UINT i = 0; i < primitives; i++)
            for (UINT corner = 0; corner < 6; corner++, out += stride)
                memcpy(out, source + static_cast<size_t>(i) * stride, stride);
        source = p->scratch.data();
        count = primitives * 6;
    }
    UINT offset = 0;
    const HRESULT hr = p->UploadVertices(source, count * stride, stride, offset);
    if (FAILED(hr)) return hr;
    p->context->IASetPrimitiveTopology(Topology(type, expandPoints));
    p->context->Draw(count, 0);
    return D3D_OK;
}

HRESULT DX11Device::DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE type, UINT minVertex, UINT vertexCount, UINT primitives,
    const void* indices, D3DFORMAT indexFormat, const void* vertices, UINT stride)
{
    if (!vertices || !indices || !stride || !primitives) return D3DERR_INVALIDCALL;
    if (type == D3DPT_TRIANGLEFAN || type == D3DPT_POINTLIST) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    DX11DeviceImpl* p = m_impl;
    bool expandPoints = false;
    const HRESULT prepared = p->PrepareDraw(type, expandPoints);
    if (FAILED(prepared)) return prepared;
    const UINT indexSize = indexFormat == D3DFMT_INDEX16 ? 2 : 4;
    const UINT indexCount = VertexCount(type, primitives);
    UINT offset = 0, firstIndex = 0;
    HRESULT hr = p->UploadVertices(vertices, (minVertex + vertexCount) * stride, stride, offset);
    if (SUCCEEDED(hr)) hr = p->UploadIndices(indices, indexCount * indexSize, indexSize, firstIndex);
    if (FAILED(hr)) return hr;
    p->context->IASetPrimitiveTopology(Topology(type, false));
    p->context->DrawIndexed(indexCount, firstIndex, 0);
    return D3D_OK;
}

HRESULT DX11Device::StretchRect(DX11Surface* source, const RECT* sourceRect, DX11Surface* dest, const RECT* destRect, D3DTEXTUREFILTERTYPE filter)
{
    if (!source || !dest || !source->Texture() || !dest->Texture()) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    DX11Texture* from = source->Texture();
    DX11Texture* to = dest->Texture();
    if (from == to) return D3DERR_INVALIDCALL;
    RECT sr = { 0, 0, static_cast<LONG>(from->Width()), static_cast<LONG>(from->Height()) };
    RECT dr = { 0, 0, static_cast<LONG>(to->Width()), static_cast<LONG>(to->Height()) };
    if (sourceRect) sr = *sourceRect;
    if (destRect) dr = *destRect;
    const bool sameSize = sr.right - sr.left == dr.right - dr.left && sr.bottom - sr.top == dr.bottom - dr.top;
    if (to->m_autoMips) to->m_mipsDirty = true;
    to->m_shadow.clear();
    to->m_hasContent = true; // a later lock must read this back, not start from nothing
    if (sameSize && from->DxgiFormat() == to->DxgiFormat())
    {
        ID3D11ShaderResourceView* none[DX11_STAGES] = {};
        m_impl->context->PSSetShaderResources(0, DX11_STAGES, none);
        const D3D11_BOX box = { static_cast<UINT>(sr.left), static_cast<UINT>(sr.top), 0, static_cast<UINT>(sr.right), static_cast<UINT>(sr.bottom), 1 };
        m_impl->context->CopySubresourceRegion(to->Resource(), 0, dr.left, dr.top, 0, from->Resource(), 0, &box);
        return D3D_OK;
    }
    if (!from->View() || !to->TargetView()) return D3DERR_INVALIDCALL;
    return m_impl->Blit(from->View(), from->Width(), from->Height(), &sr, to->TargetView(), to->Width(), to->Height(), &dr,
        filter >= D3DTEXF_LINEAR, nullptr);
}

HRESULT DX11Device::GetRenderTargetData(DX11Surface* target, DX11Surface* dest)
{
    if (!target || !dest || !target->Texture() || !dest->Texture()) return D3DERR_INVALIDCALL;
    DX11Texture* from = target->Texture();
    DX11Texture* to = dest->Texture();
    if (from->Width() != to->Width() || from->Height() != to->Height() || from->DxgiFormat() != to->DxgiFormat()) return D3DERR_INVALIDCALL;
    DX11Lock lock(m_impl);
    to->m_shadow.clear();
    to->m_hasContent = true;
    m_impl->context->CopySubresourceRegion(to->Resource(), 0, 0, 0, 0, from->Resource(), 0, nullptr);
    return D3D_OK;
}
