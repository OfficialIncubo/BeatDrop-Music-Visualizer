#ifndef BEATDROP_WEBCAM_H
#define BEATDROP_WEBCAM_H

#include "dx11/dx11gfx.h"
#include <memory>
#include <string>
#include <vector>

// Capture belongs to the plugin, independently of its replaceable D3D device.
class BeatDropWebcam
{
public:
    enum Mode { Off, Deep, DeepBurn, Top };
    static constexpr float DefaultBurnOpacity = 0.05f;
    static constexpr float DefaultDeepOpacity = 1.0f;
    static constexpr float DefaultTopOpacity = 0.5f;

    BeatDropWebcam();
    ~BeatDropWebcam();
    BeatDropWebcam(const BeatDropWebcam&) = delete;
    BeatDropWebcam& operator=(const BeatDropWebcam&) = delete;

    const wchar_t* Cycle(DX11Device* device = nullptr);
    const wchar_t* NextCamera();
    struct Device { std::wstring id, name; };
    static HRESULT ListDevices(std::vector<Device>& devices);
    const wchar_t* SelectCamera(const std::wstring& id, bool notify = true);
    const wchar_t* SetMode(Mode mode, DX11Device* device = nullptr);
    const std::wstring& SelectedDevice() const { return m_selectedDevice; }
    unsigned long long CameraSelection() const { return m_cameraSelection; }

    void Stop();
    // Called on the render thread. Reports a capture failure only once.
    void Update(DX11Device* device, std::wstring& error, std::wstring* notice = nullptr);
    void ReleaseDeviceResources();
    Mode GetMode() const { return m_mode; }
    void Draw(DX11Device* device, int width, int height, bool behind, float opacity = DefaultDeepOpacity);
    void DrawBurn(DX11Device* device, int width, int height, float opacity, double elapsedSeconds = 0.0);
    // Separate camera-only warp targets keep Deep out of persistent feedback.
    bool PrepareDeepInput(DX11Device* device, DX11Texture* reference, float opacity = DefaultDeepOpacity);
    DX11Texture* GetDeepInput() const { return m_deepInput; }
    DX11Texture* GetDeepOutput() const { return m_deepOutput; }
    DX11Texture* GetDeepBaseline() const { return m_deepBaseline; }
    void BlendDeepScene(DX11Device* device, DX11Texture* scene);

private:
    struct Capture;
    bool StartCapture(DX11Device* device = nullptr, bool selectionOnly = false, bool notify = true);
    void ReleaseDeepResources();
    static bool DrawTexture(DX11Device* device, DX11Texture* texture,
        int width, int height, bool behind, bool crop, float opacity = 1.0f, bool subtract = false);
    std::unique_ptr<Capture> m_capture;
    Mode m_mode = Off;
    DX11Texture* m_texture = nullptr;
    DX11Texture* m_deepInput = nullptr;
    DX11Texture* m_deepOutput = nullptr;
    DX11Texture* m_deepBaseline = nullptr;
    std::wstring m_selectedDevice;
    unsigned long long m_cameraSelection = 0;
    unsigned long long m_selectionRevision = 0;
    unsigned long long m_uploadedFrame = 0;
    double m_captureIntervalSeconds = 0.0;
    int m_width = 0;
    int m_height = 0;
    std::vector<unsigned char> m_pixels;
};

#endif
