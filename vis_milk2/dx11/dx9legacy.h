#pragma once
// The legacy Direct3D 9 path: the D3DX helpers the original BeatDrop used, kept
// in their own source file because the D3DX headers cannot be mixed with the
// names the rest of the drawing layer defines.
#include <windows.h>
#include <unknwn.h>

// True when d3dx9_43.dll and the legacy shader compiler d3dx9_31.dll are loaded
// (from Windows or from BeatDrop Resources\dlls). Checked once.
bool DX9LegacyAvailable();

// D3DXCompileShader with the flags as the original passed them. `background`
// uses the second copy of the legacy compiler, so that precaching does not hold
// up the window thread. The two results are ID3DXBuffer objects; read them with
// the two functions below and release them.
HRESULT DX9LegacyCompile(const char* text, UINT length, const void* defines, void* include, const char* function,
    const char* profile, DWORD flags, bool background, IUnknown** code, IUnknown** errors);

// D3DXCreateTextureFromFileExW with the arguments the original used: a full mip
// chain, the file's own format, default filtering. `sprite` is the sprite
// manager's variant (power-of-two size, colour key); otherwise the image keeps
// its size. `texture` receives an IDirect3DTexture9; size[] the image's width,
// height, depth, mip levels and D3DFORMAT.
struct IDirect3DDevice9;
HRESULT DX9LegacyLoadTexture(IDirect3DDevice9* device, const wchar_t* file, bool sprite, DWORD colorKey, UINT size[5], IUnknown** texture);

// The contents of an ID3DXBuffer.
const void* DX9LegacyBufferData(IUnknown* buffer);
UINT DX9LegacyBufferSize(IUnknown* buffer);
