#pragma once
#include <d3d9.h>

// Write the recording export's packed Rec.2020 PQ pixels as an Ultra HDR JPEG.
HRESULT SaveHdrScreenshotJpeg(IDirect3DDevice9* device, IDirect3DSurface9* source, float paperWhite, const wchar_t* path);
