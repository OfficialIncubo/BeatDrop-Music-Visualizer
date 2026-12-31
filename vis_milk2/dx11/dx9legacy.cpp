// The legacy Direct3D 9 path: calls into D3DX. See dx9legacy.h.
#include <d3d9.h>
#include <d3dx9.h>
#include "dx9legacy.h"
#include "../portable_dll_loader.h"

bool DX9LegacyAvailable()
{
    static const bool available = BeatDropPortableDll::PreloadD3DX9();
    return available;
}

HRESULT DX9LegacyCompile(const char* text, UINT length, const void* defines, void* include, const char* function,
    const char* profile, DWORD flags, bool background, IUnknown** code, IUnknown** errors)
{
    if (!code || !errors) return D3DERR_INVALIDCALL;
    *code = nullptr;
    *errors = nullptr;
    if (!DX9LegacyAvailable()) return D3DERR_NOTAVAILABLE;

    // d3dx9_31.dll allows one compilation at a time per loaded module. A long
    // precache compilation therefore runs in a second copy of it, called directly.
    auto compiler = &D3DXCompileShader;
    if (background && (flags & D3DXSHADER_USE_LEGACY_D3DX9_31_DLL))
    {
        static const auto second = reinterpret_cast<decltype(&D3DXCompileShader)>(
            [] {
                const HMODULE library = BeatDropPortableDll::LoadBackgroundShaderCompiler();
                return library ? GetProcAddress(library, "D3DXCompileShader") : nullptr;
            }());
        if (second)
        {
            compiler = second;
            flags &= ~D3DXSHADER_USE_LEGACY_D3DX9_31_DLL;
        }
    }
    return compiler(text, length, static_cast<const D3DXMACRO*>(defines), static_cast<LPD3DXINCLUDE>(include), function, profile, flags,
        reinterpret_cast<LPD3DXBUFFER*>(code), reinterpret_cast<LPD3DXBUFFER*>(errors), nullptr);
}

HRESULT DX9LegacyLoadTexture(IDirect3DDevice9* device, const wchar_t* file, bool sprite, DWORD colorKey, UINT size[5], IUnknown** texture)
{
    if (!device || !file || !texture) return D3DERR_INVALIDCALL;
    *texture = nullptr;
    if (!DX9LegacyAvailable()) return D3DERR_NOTAVAILABLE;
    D3DXIMAGE_INFO info = {};
    IDirect3DTexture9* made = nullptr;
    const UINT extent = sprite ? D3DX_DEFAULT : D3DX_DEFAULT_NONPOW2;
    const HRESULT hr = D3DXCreateTextureFromFileExW(device, file, extent, extent,
        D3DX_DEFAULT,   // a full mip chain
        0, D3DFMT_UNKNOWN, D3DPOOL_DEFAULT,
        D3DX_DEFAULT, D3DX_DEFAULT, // image and mip filters
        colorKey, &info, nullptr, &made);
    if (FAILED(hr)) return hr;
    if (size)
    {
        size[0] = info.Width;
        size[1] = info.Height;
        size[2] = info.Depth;
        size[3] = info.MipLevels;
        size[4] = static_cast<UINT>(info.Format);
    }
    *texture = made;
    return hr;
}

const void* DX9LegacyBufferData(IUnknown* buffer) { return buffer ? static_cast<ID3DXBuffer*>(buffer)->GetBufferPointer() : nullptr; }
UINT DX9LegacyBufferSize(IUnknown* buffer) { return buffer ? static_cast<ID3DXBuffer*>(buffer)->GetBufferSize() : 0; }
