/*
  BeatDrop Direct3D 11 rendering layer: fonts.

  A font is a GDI font. Windows shapes and rasterises each string, the result
  is uploaded as an alpha mask and drawn as one quad (see unicode_text.h).
*/
#include "dx11gfx.h"
#include "../unicode_text.h"
#include <string>

HRESULT DX11CreateFontIndirectW(DX11Device* device, const D3DXFONT_DESCW* desc, DX11Font** font)
{
    if (!device || !desc || !font) return D3DERR_INVALIDCALL;
    *font = nullptr;
    DX11Font* result = new DX11Font();
    result->m_device = device;
    result->m_desc = *desc;
    result->m_dc = CreateCompatibleDC(nullptr);
    result->m_font = CreateFontW(desc->Height, desc->Width, 0, 0, desc->Weight, desc->Italic, FALSE, FALSE, desc->CharSet,
        desc->OutputPrecision, CLIP_DEFAULT_PRECIS, desc->Quality, desc->PitchAndFamily, desc->FaceName);
    if (!result->m_dc || !result->m_font)
    {
        result->Release();
        return D3DERR_INVALIDCALL;
    }
    result->m_oldFont = SelectObject(result->m_dc, result->m_font);
    SetMapMode(result->m_dc, MM_TEXT);
    *font = result;
    return D3D_OK;
}

HRESULT DX11CreateFontW(DX11Device* device, INT height, UINT width, UINT weight, UINT mipLevels, BOOL italic, DWORD charSet,
    DWORD precision, DWORD quality, DWORD pitchAndFamily, LPCWSTR face, DX11Font** font)
{
    D3DXFONT_DESCW desc = {};
    desc.Height = height;
    desc.Width = width;
    desc.Weight = weight;
    desc.MipLevels = mipLevels;
    desc.Italic = italic;
    desc.CharSet = static_cast<BYTE>(charSet);
    desc.OutputPrecision = static_cast<BYTE>(precision);
    desc.Quality = static_cast<BYTE>(quality);
    desc.PitchAndFamily = static_cast<BYTE>(pitchAndFamily);
    if (face) wcsncpy_s(desc.FaceName, face, _TRUNCATE);
    return DX11CreateFontIndirectW(device, &desc, font);
}

DX11Font::~DX11Font()
{
    if (m_dc && m_oldFont) SelectObject(m_dc, m_oldFont);
    if (m_font) DeleteObject(m_font);
    if (m_dc) DeleteDC(m_dc);
}

HRESULT DX11Font::GetDevice(DX11Device** device)
{
    if (!device) return D3DERR_INVALIDCALL;
    *device = m_device;
    if (m_device) m_device->AddRef();
    return m_device ? D3D_OK : D3DERR_INVALIDCALL;
}

HRESULT DX11Font::GetDescW(D3DXFONT_DESCW* desc)
{
    if (!desc) return D3DERR_INVALIDCALL;
    *desc = m_desc;
    return D3D_OK;
}

INT DX11Font::DrawTextW(void*, LPCWSTR text, INT count, RECT* rect, DWORD format, D3DCOLOR color)
{
    return BeatDropText::Draw(this, text, count, rect, format, color, false);
}

INT DX11Font::DrawTextA(void*, LPCSTR text, INT count, RECT* rect, DWORD format, D3DCOLOR color)
{
    if (!text || count == 0) return 0;
    const int length = count < 0 ? static_cast<int>(strlen(text)) : count;
    if (length == 0) return 0;
    std::wstring wide(MultiByteToWideChar(CP_ACP, 0, text, length, nullptr, 0), L'\0');
    if (wide.empty()) return 0;
    MultiByteToWideChar(CP_ACP, 0, text, length, &wide[0], static_cast<int>(wide.size()));
    return DrawTextW(nullptr, wide.c_str(), static_cast<int>(wide.size()), rect, format, color);
}
