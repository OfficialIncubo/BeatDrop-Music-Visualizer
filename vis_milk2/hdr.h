#pragma once
#include "dx11/dx11gfx.h"
#include <memory>
#include <string>
struct HdrSettings {
    float paperWhite = 0; // nits; 0 follows Windows
    float peak = 0;       // nits; 0 follows the display
    float highlights = 1;
    float compression = 1;
    float titleBrightness = 1.5f; // linear RGB multiplier
    float lyricsBrightness = 1.5f;
};
// Optional DXGI presenter. No modern graphics DLL is imported at process startup.
class HdrPresenter {
public:
    HdrPresenter();
    ~HdrPresenter();
    void Reset();
    void RequestSdr();
    void FinishSdrTransition();
    bool Prepare(DX11Device* source, HWND window, std::wstring& reason);
    bool BeginFrame(DX11Device* source);
    bool EndFrame(DX11Device* source);
    // True when presented or skipped because the GPU is still writing the frame.
    // False requests SDR fallback and supplies an error message.
    bool Present(DX11Device* source, std::wstring& reason);
    bool Active() const;
    bool BeginLegacyComposite(DX11Device* source);
    bool EndLegacyComposite(DX11Device* source, bool expandHighlights = true);
    bool ExpandPresetHighlights(DX11Device* source); // inside scene, before overlays
    bool CaptureExports(DX11Device* source, bool hdrScreenshot); // inside the scene, after overlays
    float PaperWhiteNits() const;
    bool GetHdrExport(DX11Surface** surface) const; // caller releases
    bool GetRecordingExport(DX11Surface** surface) const;
    bool GetSdrExport(DX11Surface** surface) const; // caller releases
    bool BeginSpoutExport(DX11Device* source);
    bool EndSpoutExport(DX11Device* source);
    bool GetSpoutExport(DX11Surface** surface) const; // caller releases
    HdrSettings settings;
    // Display text only; refuses feedback/title burn-in render targets.
    bool BindTextShader(DX11Device* source, bool brighten = true,
        bool screenSpaceVertices = true);
private:
    struct Impl;
    std::unique_ptr<Impl> p;
};

// Draw-based format conversion; valid between scene boundaries.
bool CopyHdrTexture9(DX11Device* device, DX11Texture* texture,
    DX11Surface* destination, DX11PixelShader* copyShader = nullptr,
    bool sceneOpen = false);
