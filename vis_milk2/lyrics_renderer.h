#pragma once

#include "dx11/dx11gfx.h"

#include <string>
class HdrPresenter;

// A self-contained, post-composite lyrics overlay.  It deliberately owns its
// texture and font so lyrics never overwrite or inherit the song-title/custom
// message renderer's state.
class BeatDropLyricsRenderer
{
public:
    BeatDropLyricsRenderer() = default;
    ~BeatDropLyricsRenderer();

    BeatDropLyricsRenderer(const BeatDropLyricsRenderer&) = delete;
    BeatDropLyricsRenderer& operator=(const BeatDropLyricsRenderer&) = delete;

    void SetLine(const std::wstring& line, float now);
    void Clear(float now) { SetLine(std::wstring(), now); }
    // The lyrics overlay has its own font settings so it never inherits the
    // song-title renderer's texture or typography.
    void SetFont(const wchar_t* face, bool bold, bool italic, int size,
        bool antiAliased, int red, int green, int blue);
    void Render(DX11Device* device, int width, int height, float now,
        HdrPresenter* hdr = nullptr);

    // Called while the D3D device is being torn down.  Text is retained and
    // rendered again lazily after a resize, fullscreen switch, or device reset.
    void OnDeviceLost();
    void Reset();

private:
    bool EnsureResources(DX11Device* device);
    bool RenderTextToTexture(DX11Device* device, DX11Texture* texture,
        const std::wstring& text);
    void DrawTexture(DX11Device* device, DX11Texture* texture,
        int width, int height, float alpha, float scale, HdrPresenter* hdr) const;
    static float Clamp01(float value);

    DX11Texture* m_currentTexture = nullptr;
    DX11Texture* m_outgoingTexture = nullptr;
    DX11Font* m_font = nullptr;
    int m_textureWidth = 0;
    int m_textureHeight = 0;
    std::wstring m_currentLine;
    std::wstring m_outgoingLine;
    bool m_currentDirty = false;
    bool m_outgoingDirty = false;
    float m_transitionStart = -1.0f;
    std::wstring m_fontFace = L"Times New Roman";
    bool m_fontBold = false;
    bool m_fontItalic = true;
    bool m_fontAntiAliased = true;
    int m_fontSize = 48;
    int m_fontColorR = 180;
    int m_fontColorG = 0;
    int m_fontColorB = 255;
};