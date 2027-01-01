#pragma once
#include "dx11/dx11gfx.h"

// Write the recording export's packed Rec.2020 PQ pixels as an Ultra HDR JPEG.
HRESULT SaveHdrScreenshotJpeg(DX11Device* device, DX11Surface* source, float paperWhite, const wchar_t* path);
