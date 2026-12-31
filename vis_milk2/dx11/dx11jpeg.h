#pragma once
// A JPEG decoder that gives the same pixels as the Direct3D 9 path.
//
// The legacy path loads pictures with D3DX, whose JPEG reader is the old libjpeg with its
// fast integer inverse DCT. Windows' own decoder uses the accurate one, so the same file
// comes out a few levels different, and a preset that uses a JPEG as a displacement map
// then draws a visibly different picture. This decoder follows libjpeg step for step.
#include <cstddef>
#include <cstdint>
#include <vector>

// Decodes a JPEG held in memory into 0xFFRRGGBB pixels, top row first.
// Returns false for anything it does not handle; the caller then uses another decoder.
bool DX11DecodeJpeg(const uint8_t* data, size_t size, std::vector<uint32_t>& pixels, unsigned& width, unsigned& height);
