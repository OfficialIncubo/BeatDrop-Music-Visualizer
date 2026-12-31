/*
  LICENSE
  -------
Copyright 2005-2013 Nullsoft, Inc.
All rights reserved.

Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

  * Redistributions of source code must retain the above copyright notice,
    this list of conditions and the following disclaimer.

  * Redistributions in binary form must reproduce the above copyright notice,
    this list of conditions and the following disclaimer in the documentation
    and/or other materials provided with the distribution.

  * Neither the name of Nullsoft nor the names of its contributors may be used to
    endorse or promote products derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR
IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND
FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER
IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT
OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*/

#ifndef __NULLSOFT_DX9_EXAMPLE_PLUGIN_H__
#define __NULLSOFT_DX9_EXAMPLE_PLUGIN_H__ 1

// =========================================================
// SPOUT
#include "..\spoutDX9\SpoutDX9.h" // SpoutDX9 support class
#include <io.h> // for file existence check
#include <atomic>
// =========================================================

#include "pluginshell.h"
#include "md_defines.h"
#include "menu.h"
#include "support.h"
#include "texmgr.h"
#include "state.h"
#include "discord_presence.h"
#include "lyrics_editor.h"
#include "lyrics_manager.h"
#include "lyrics_renderer.h"
#include "webcam.h"
#include "hdr.h"
#include <array>
#include <vector>
#include <memory>
#include <random>
#include <mutex>
#include <future>
#include <memory>
#include "unicode_text.h"
#include "../ns-eel2-shim/ns-eel.h" //Use projectM-eval library. Thanks, Kai Blaschke (CodAv)!

//#include <core/sdk/IPlaybackService.h>

extern "C" int (*warand)(void);

extern std::random_device rd;
extern std::mt19937_64 gen;
extern int HardcutMode;

typedef enum { TEX_DISK, TEX_VS, TEX_FFT, TEX_WAVE, TEX_BLUR0, TEX_BLUR1, TEX_BLUR2, TEX_BLUR3, TEX_BLUR4, TEX_BLUR5, TEX_BLUR6, TEX_BLUR_LAST, TEX_TRANSITION_OLD, TEX_TRANSITION_NEW } tex_code;
typedef enum { UI_REGULAR, UI_MENU, UI_LOAD, UI_LOAD_DEL, UI_LOAD_RENAME, UI_SAVEAS, UI_SAVE_OVERWRITE, UI_EDIT_MENU_STRING, UI_CHANGEDIR, UI_IMPORT_WAVE, UI_EXPORT_WAVE, UI_IMPORT_SHAPE, UI_EXPORT_SHAPE, UI_UPGRADE_PIXEL_SHADER, UI_MASHUP } ui_mode;
struct td_vertinfo {
    float rad, ang;
    float a, c; // blend weight = clamp(a * progress + c, 0, 1)
    float warpDecay[3]; // legacy warp RGB multipliers, independent of vertex alpha
};
typedef char* CHARPTR;
LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
class MediaTexture;

#define MY_FFT_SAMPLES 512     // for old [pre-vms] milkdrop sound analysis
#define MY_FFT_WINDOW MY_FFT_SAMPLES*2
#define MY_FFT_SHADER_SAMPLES 1024
#define MY_FFT_SHADER_WINDOW MY_FFT_SHADER_SAMPLES*2

bool GetCaptureMicFlag();
NSEEL_CODEHANDLE CompileEelWithSoundFallback(NSEEL_VMCTX vm, char* code);

typedef struct
{
	float   imm[3];			// bass, mids, treble (absolute)
	float	imm_rel[3];		// bass, mids, treble (relative to song; 1=avg, 0.9~below, 1.1~above)
	float	avg[3];			// bass, mids, treble (absolute)
	float	avg_rel[3];		// bass, mids, treble (relative to song; 1=avg, 0.9~below, 1.1~above)
	float	long_avg[3];	// bass, mids, treble (absolute)
    float   fWave[2][576];
    float   fSpecLeft[MY_FFT_SAMPLES];
	float   fSpecRight[MY_FFT_SAMPLES];
} td_mysounddata;

typedef struct
{
	int 	bActive;
	int 	bFilterBadChars;	// if true, it will filter out any characters that don't belong in a filename, plus the & symbol (because it doesn't display properly with DrawText)
	int 	bDisplayAsCode;		// if true, semicolons will be followed by a newline, for display
	int		nMaxLen;			// can't be more than 511
	int		nCursorPos;
	int		nSelAnchorPos;		// -1 if no selection made
	int 	bOvertypeMode;
	wchar_t	szText[MAX_SHADER_TEXT_LEN];
	wchar_t	szPrompt[512];
	wchar_t	szToolTip[1024];
	char	szClipboard[MAX_SHADER_EDIT_SCRATCH_LEN];
	wchar_t	szClipboardW[MAX_SHADER_EDIT_SCRATCH_LEN];
} td_waitstr;

typedef struct
{
	int 	bBold;
	int 	bItal;
	wchar_t	szFace[128];
	int		nColorR;    // 0..255
	int		nColorG;    // 0..255
	int		nColorB;    // 0..255
}
td_custom_msg_font;

enum
{
	MD2_PS_NONE = 0,
	MD2_PS_2_0 = 2,
	MD2_PS_2_X = 3,
	MD2_PS_3_0 = 4,
	MD2_PS_4_0 = 5, // not supported by milkdrop
};

typedef struct
{
	int		nFont;
	float	fSize;	// 0..100
	float	x;
	float	y;
	float	randx;
	float   randy;
	float	growth;
	float	fTime;	// total time to display the message, in seconds
	float	fFade;	// % (0..1) of the time that is spent fading in

	// overrides
	int     bOverrideBold;
	int     bOverrideItal;
	int     bOverrideFace;
	int     bOverrideColorR;
	int     bOverrideColorG;
	int     bOverrideColorB;
	int		nColorR;    // 0..255
	int		nColorG;    // 0..255
	int		nColorB;    // 0..255
	int  	nRandR;
	int     nRandG;
	int  	nRandB;
	int     bBold;
	int     bItal;
	wchar_t szFace[128];

	wchar_t	szText[256];
}
td_custom_msg;

typedef struct
{
	int 	bRedrawSuperText;	// true if it needs redraw
	int 	bIsSongTitle;		// false for custom message, true for song title
	int 	bSongTitleTwoLines;	// true when artist and title are rendered separately
	//char	szText[256];
	wchar_t	szTextW[256];
	wchar_t	szTextLine2W[256];
	wchar_t	nFontFace[128];
	int 	bBold;
	int 	bItal;
	float	fX;
	float   fY;
	float	fFontSize;			// [0..100] for custom messages, [0..4] for song titles
	float   fGrowth;			// applies to custom messages only
	int		nFontSizeUsed;		// height IN PIXELS
	float	fStartTime;
	float	fDuration;
	float	fFadeTime;			// applies to custom messages only; song title fade times are handled specially
	int  	nColorR;
	int     nColorG;
	int  	nColorB;
}
td_supertext;

struct TexInfo
{
    wchar_t        texname[256] = {};   // ~filename, but without path or extension!
    LPDIRECT3DBASETEXTURE9 texptr = nullptr;
    MediaTexture*      pMedia = nullptr;
    int                w = 0,h = 0,d = 0;
    //D3DXHANDLE         texsize_param;
    bool               bEvictable = false;
    int                 nAge = 0;   // only valid if bEvictable is true
    int                 nSizeInBytes = 0;    // only valid if bEvictable is true
};

typedef struct
{
    std::wstring    texname;  // just for ref
    D3DXHANDLE texsize_param;
    int        w,h;
} TexSizeParamInfo;

typedef struct
{
    LPDIRECT3DBASETEXTURE9 texptr;
    bool               bBilinear;
    bool               bWrap;
} SamplerInfo;

typedef struct
{
    std::wstring   msg;
    bool      bBold;  // true == red bkg; false == black bkg
    float     birthTime;
    float     expireTime;
    int       category;
} ErrorMsg;

typedef std::vector<ErrorMsg> ErrorMsgList;
class CShaderParams;
typedef std::vector<CShaderParams*> CShaderParamsList;

class CShaderParams
{
public:
    // float4 handles:
    D3DXHANDLE rand_frame ;
    D3DXHANDLE rand_preset;
    D3DXHANDLE const_handles[24];
    D3DXHANDLE q_const_handles[(NUM_Q_VAR+3)/4];
    D3DXHANDLE rot_mat[24];

    typedef std::vector<TexSizeParamInfo> TexSizeParamInfoList;
    TexSizeParamInfoList texsize_params;

    // sampler stages for various PS texture bindings:
    //int texbind_vs;
    //int texbind_disk[32];
    //int texbind_voronoi;
    //...
    SamplerInfo   m_texture_bindings[16];  // an entry for each sampler slot.  These are ALIASES - DO NOT DELETE.
    tex_code      m_texcode[16];  // if ==TEX_VS, forget the pointer - texture bound @ that stage is the double-buffered VS.

    void Clear();
    void CacheParams(LPD3DXCONSTANTTABLE pCT, bool bHardErrors, std::string* transitionError = nullptr);
    void OnTextureEvict(LPDIRECT3DBASETEXTURE9 texptr);
    void OnTextureReplace(LPDIRECT3DBASETEXTURE9 oldTexPtr, LPDIRECT3DBASETEXTURE9 newTexPtr);
    CShaderParams();
    ~CShaderParams();
};

class VShaderInfo
{
public:
    IDirect3DVertexShader9* ptr;
    LPD3DXCONSTANTTABLE     CT;
    CShaderParams           params;
    VShaderInfo()  { ptr=NULL; CT=NULL; params.Clear(); }
    ~VShaderInfo() { Clear(); }
    void Clear();
};

class PShaderInfo
{
public:
    IDirect3DPixelShader9*  ptr;
    LPD3DXCONSTANTTABLE     CT;
    CShaderParams           params;
    PShaderInfo()  { ptr=NULL; CT=NULL; params.Clear(); }
    ~PShaderInfo() { Clear(); }
    void Clear();
    void TakeFrom(PShaderInfo& source);
};

typedef struct
{
    VShaderInfo vs;
    PShaderInfo ps;
} ShaderPairInfo;

typedef struct
{
    PShaderInfo warp;
    PShaderInfo comp;
} PShaderSet;

typedef struct
{
    VShaderInfo warp;
    VShaderInfo comp;
} VShaderSet;

typedef struct
{
    std::wstring  szFilename;    // without path
    float    fRatingThis;
    float    fRatingCum;
} PresetInfo;
typedef std::vector<PresetInfo> PresetList;


class CPlugin : public CPluginShell
{
public:

    HdrPresenter m_hdr;
    void SaveHdrSettings();
    void SendSpoutFrame(bool hdrFrame);
    bool m_bHdr = false; // intentionally session-only until validated
    void ToggleHdr(bool notify = true)
    {
        m_bHdr = !m_bHdr;
        if (!m_bHdr) m_hdr.RequestSdr();
        if (notify) {
            std::wstring status = m_bHdr ? L"HDR enabled" : L"HDR disabled";
            AddNotif(status.data());
        }
    }
    BeatDropWebcam m_webcam;
    void SetWebcamMode(BeatDropWebcam::Mode mode, bool notify = true)
    {
        std::wstring status = m_webcam.SetMode(mode, GetDevice());
        if (notify && !status.empty()) AddNotif(status.data());
    }
    float m_fWebcamBurnOpacity = BeatDropWebcam::DefaultBurnOpacity;
    float m_fWebcamDeepOpacity = BeatDropWebcam::DefaultDeepOpacity;
    float m_fWebcamTopOpacity = BeatDropWebcam::DefaultTopOpacity;

    //====[ 1. members added to create this specific example plugin: ]================================================

	// =========================================================
	// SPOUT variables
    spoutDX9 spoutsender;	// A spout DX9 sender object
	char WinampSenderName[256]; // The sender name
	bool bInitialized; // did it work ?
	bool OpenSender(unsigned int width, unsigned int height);
    void SetAMDFlag();
    bool CheckDX9DLL();
    bool CheckForDirectX9c();
    void ShowMissingDirectXMessage();
    void ToggleAlwaysOnTop(HWND hwnd);
    void SaveWindowSizeAndPosition(HWND hwnd);
	bool bSpoutChanged; // set to write config on exit
	bool bSpoutOut; // Spout output on or off
    bool bEnablePresetStartup;
    bool bAutoLockPresetWhenNoMusic;
    //bool StartupPresetLoaded = false;
	unsigned int g_Width;
	unsigned int g_Height;
	HWND g_hwnd;
	HDC g_hdc;
    bool m_bDesktopMode = false;
    bool m_bUpdatingDesktopPlacement = false;
    bool TranspaMode = false;
    int OpacityControl = 100;                // Current window opacity in percent.
    RECT m_desktop_lastRect = { 0 };
    LONG_PTR m_desktop_lastStyle = 0;
    LONG_PTR m_desktop_lastStyleEx = 0;
    enum class DesktopMonitorMode { Primary, Stretch, Selected };
    struct DesktopMonitor
    {
        std::wstring id;
        std::wstring label;
        RECT bounds;
        bool primary;
    };

    static std::vector<DesktopMonitor> ListDesktopMonitors();
    void SetDesktopMonitor(HWND hwnd, DesktopMonitorMode mode, const std::wstring& monitorId = {});
    DesktopMonitorMode GetDesktopMonitorMode() const { return m_desktopMonitorMode; }
    const std::wstring& GetDesktopMonitorId() const { return m_desktopMonitorId; }

private:
    DesktopMonitorMode m_desktopMonitorMode = DesktopMonitorMode::Stretch;
    std::wstring m_desktopMonitorId;
    std::vector<std::wstring> m_desktopStretchMonitors;
    RECT DesktopMonitorBounds();

public:
    bool RefreshDesktopMode(HWND hwnd);
    void ToggleDesktopMode(HWND hwnd);
	wchar_t	m_szSavedSongTitle[512]; // for saving song tile with Spout on or off
	// =========================================================

	IDirect3DPixelShader9* m_pSpriteColorKeyPS = nullptr;
	bool m_bSpriteColorKeyPSFailed = false; // don't retry compiling every frame after a failure
	IDirect3DPixelShader9* EnsureSpriteColorKeyPS();
	void ReleaseSpriteColorKeyPS();
	
	/// CONFIG PANEL SETTINGS THAT WE'VE ADDED (TAB #2)
        bool		m_bFirstRun;
        float		m_fBlendTimeAuto;		// blend time when preset auto-switches
        float		m_fBlendTimeUser;		// blend time when user loads a new preset
        float		m_fTimeBetweenPresets;		// <- this is in addition to m_fBlendTimeAuto
        float		m_fTimeBetweenPresetsRand;	// <- this is in addition to m_fTimeBetweenPresets
        bool        m_bSequentialPresetOrder;
        bool		m_bHardCutsDisabled;
        float		m_fHardCutLoudnessThresh;
        float		m_fHardCutHalflife;
        float		m_fHardCutThresh;
        //int			m_nWidth;
        //int			m_nHeight;
        //int			m_nDispBits;
        int         m_nCanvasStretch;   // 0=Auto, 100=None, 125 = 1.25X, 133, 150, 167, 200, 300, 400 (4X).
        int			m_nTexSizeX;			// -1 = exact match to screen; -2 = nearest power of 2.
        int			m_nTexSizeY;
        bool        m_bEnableTexSizeSnapping = 1;   // Enable 16x16 block snapping - 0 or 1. Enabled by default.
        bool        m_bAnisotropicFiltering = 0;        // Enable anisotropic filtering - 0 or 1. Disabled by default.
        int         m_nMaxAnisotropy = 8;           // Maximum anisotropy - MUST be the power of 2 (2, 4, 8, 16, 32...). Default is 8.
        float       m_fAspectX;
        float       m_fAspectY;
        float       m_fInvAspectX;
        float       m_fInvAspectY;
		int         m_nTexBitsPerCh;
        int			m_nGridX;
        int			m_nGridY;

        int         m_nWindowPosX = 50;
        int         m_nWindowPosY = 50;
        int         m_nWindowWidth = 854;
        int         m_nWindowHeight = 480;
        
        // Preset mouse interaction controls
        float       m_mouseX;
        float       m_mouseY;
        float       m_lastMouseX;
        float       m_lastMouseY;
        bool        m_mouseDown;
        int         m_mouseClicked;
        
        // Revived preset keyboard interaction controls
        bool        m_CtrlLeft = 0, m_CtrlRight = 0, m_CtrlDown = 0, m_CtrlUp = 0;

        // System time variables for init, per-frame and shaders.
        float       m_year, m_month, m_day, m_weekday, m_hour, m_minute, m_second, m_milliseconds, m_totalSeconds;
        
        bool		m_bShowPressF1ForHelp;
        //char		m_szMonitorName[256];
        bool		m_bShowMenuToolTips;
        int			m_n16BitGamma;
        bool		m_bAutoGamma;
        //int		m_nFpsLimit;
        //int			m_cLeftEye3DColor[3];
        //int			m_cRightEye3DColor[3];
        bool		m_bEnableRating;
        //bool        m_bInstaScan;
        bool		m_bSongTitleAnims;
        float		m_fSongTitleAnimDuration;
        float		m_fTimeBetweenRandomSongTitles;
        float		m_fTimeBetweenRandomCustomMsgs;
        int			m_nSongTitlesSpawned;
        int			m_nCustMsgsSpawned;
        bool        m_bAlwaysOnTop = false;
        bool        m_bFullscreenOnStartup = false;
        bool        m_bFullscreenStretchOnStartup = false;
        bool        m_bBorderlessOnStartup = false;
        bool        m_bShowCursorOnFullscreenOrStretch = false;
        bool        m_bEnablePresetStartup;
        bool        m_bAutoLockPresetWhenNoMusic;
        bool        m_bEnableSongTitlePoll;
        bool        m_bEnableSongTitlePollExplicit;
        bool        m_bScreenDependentRenderMode;
        bool        m_bShaderCaching = true;
        bool        m_bShaderPrecachingAtStartup = true;
        bool        m_bNeedsShaderReprecacheAtStartup = true;
        bool        m_bClearShaderCacheAtExit = false;
        bool        m_bOneTimeClearShaderCache = false;
        bool        m_bCheckForDirectXAtStartup = true;
        float       m_nAudioSensitivity = 1;
        int         m_nTransitionBlendPattern = -1; // -1 for random, different values for any one chosen transition

        enum class TransitionMode { Normal, Custom, Hybrid };
        struct TransitionBytecode
        {
            std::vector<DWORD> instructions;
            std::string error;
        };
        struct TransitionProgram
        {
            BeatDropText::ComPtr<IDirect3DPixelShader9> shader;
            BeatDropText::ComPtr<ID3DXConstantTable> constants;
            CShaderParams params;
            std::wstring filename;
        };
        struct CustomTransition
        {
            std::wstring filename, name, author, license;
            FILETIME modified = {};
            ULONGLONG size = 0;
            std::string source;
            std::future<TransitionBytecode> compilation;
            std::shared_ptr<TransitionProgram> program;
            bool failed = false;
        };

        TransitionMode m_transitionMode = TransitionMode::Normal;
        std::wstring m_customTransitionFile;
        bool m_transitionCatalogScanned = false;
        HANDLE m_transitionWatchDirectory = INVALID_HANDLE_VALUE;
        OVERLAPPED m_transitionWatchRequest = {};
        bool m_transitionWatchPending = false;
        alignas(DWORD) BYTE m_transitionWatchBuffer[8192] = {};
        std::vector<std::shared_ptr<CustomTransition>> m_retiredTransitions;
        std::vector<std::shared_ptr<CustomTransition>> m_customTransitions;
        std::shared_ptr<CustomTransition> m_loadingTransition;
        std::shared_ptr<TransitionProgram> m_pendingTransition, m_activeTransition;
        BeatDropText::ComPtr<IDirect3DTexture9> m_transitionOld, m_transitionNew;
        BeatDropText::ComPtr<IDirect3DStateBlock9> m_transitionDrawState;
        bool m_transitionFeedbackReady = false;
        bool m_renderingTransitionOutgoing = false;
        IDirect3DTexture9* m_transitionFeedback[2] = {};
        std::vector<MYVERTEX> m_transitionWarpMesh;
        int m_transitionBlurUsed = 0;
        float m_transitionPresetStart = 0.0f, m_transitionPresetEnd = 0.0f;
        float m_transitionWave[2][576] = {};
        bool m_transitionFallback = false;
        float m_transitionStart = 0.0f, m_transitionDuration = 0.0f;
        float m_transitionElapsed = 0.0f, m_transitionDelta = 0.0f;
        int m_transitionLastFrame = -1, m_transitionFrame = 0;
        D3DXVECTOR4 m_transitionRandStatic, m_transitionRandFrame;
        std::mt19937_64 m_transitionRandom{GetTickCount()};

        void RefreshCustomTransitions(bool notify = true);
        bool QueueTransitionWatch();
        void CloseTransitionWatch();
        void ScanCustomTransitions(const std::wstring& directory, const std::vector<std::wstring>& changed,
            bool rescanAll, bool notify);
        std::wstring CustomTransitionLabel(const CustomTransition& entry) const;
        bool CycleCustomTransition();
        std::shared_ptr<CustomTransition> ChooseRandomCustomTransition();
        void PrepareCustomTransition();
        bool FinishPreparingCustomTransition();
        static TransitionBytecode CompileCustomTransition(std::string source, bool shaderModel3, std::string shaderInclude);
        void ReportCustomTransitionError(const std::wstring& filename, const std::string& diagnostic, bool notify = true);
        void PrepareTransitionFeedback(IDirect3DDevice9* device);
        void EndCustomTransition();
        bool RenderOutgoingPreset(IDirect3DDevice9* device, int redraw, float delta);
        bool RenderPresetScene(IDirect3DDevice9* device, int redraw, float delta, bool deferHighlights, bool& highlightsExpanded);
        void ScalePresetWaveform();
        void UpdateCustomTransition();
        void RenderCustomTransition(IDirect3DDevice9* device, bool incomingDirect);
        void ResetCustomTransitionDevice();
        D3DXVECTOR4 NextTransitionRandom();
        void RebaseCustomTransitionClock(float offset)
        {
            if (m_activeTransition)
            {
                m_transitionStart -= offset;
                m_transitionPresetStart -= offset;
                m_transitionPresetEnd -= offset;
            }
        }

        int         m_nAMDMode = 0; // 0 - Auto, 1 - Force AMD Mode, 2 - Force Non-AMD Mode (if you are using Intel)
        int         m_nBassStart = 0;
        int         m_nBassEnd = 250;
        int         m_nMidStart = 250;
        int         m_nMidEnd = 4000;
        int         m_nTrebStart = 4000;
        int         m_nTrebEnd = 20000;
        float       m_nFFTShaderScaling = .175;
        float       m_nFFTShaderNoiseFloor = .03;
        bool        m_IsAMD = false;

    	// Applies a hardcut mode selected outside the keyboard handler (for example,
    	// from the notification-area menu) while keeping its dependent state in sync.
     	void SetHardcutMode(int mode);
        void ToggleAutoLockPresetWhenNoMusic(bool showNotification = true);

        //bool		m_bAlways3D;
        //float       m_fStereoSep;
        //bool		m_bAlwaysOnTop;
        //bool		m_bFixSlowText;
        //bool		m_bWarningsDisabled;		// messageboxes
        bool		m_bWarningsDisabled2;		// warnings/errors in upper-right corner (m_szUserMessage)
        //bool        m_bAnisotropicFiltering;
        bool        m_bPresetLockOnAtStartup;
		bool		m_bPreventScollLockHandling;
        int         m_nMaxPSVersion_ConfigPanel;  // -1 = auto, 0 = disable shaders, 2 = ps_2_0, 3 = ps_3_0
        int         m_nMaxPSVersion_DX9;          // 0 = no shader support, 2 = ps_2_0, 3 = ps_3_0
        int         m_nMaxPSVersion;              // this one will be the ~min of the other two.  0/2/3.
        int         m_nMaxImages;
        int         m_nMaxBytes;

        HFONT       m_gdi_title_font_doublesize;
        LPD3DXFONT  m_d3dx_title_font_doublesize;

        // PIXEL SHADERS
        DWORD                   m_dwShaderFlags;       // Shader compilation/linking flags
        //ID3DXFragmentLinker*    m_pFragmentLinker;     // Fragment linker interface
        //LPD3DXBUFFER            m_pCompiledFragments;  // Buffer containing compiled fragments
        LPD3DXBUFFER            m_pShaderCompileErrors;
        VShaderSet              m_fallbackShaders_vs;  // *these are the only vertex shaders used for the whole app.*
        PShaderSet              m_fallbackShaders_ps;  // these are just used when the preset's pixel shaders fail to compile.
        PShaderSet              m_shaders;     // includes shader pointers and constant tables for warp & comp shaders, for cur. preset
        PShaderSet              m_OldShaders;  // includes shader pointers and constant tables for warp & comp shaders, for prev. preset
        PShaderSet              m_NewShaders;  // includes shader pointers and constant tables for warp & comp shaders, for coming preset
        ShaderPairInfo          m_BlurShaders[2];
        bool                    m_bWarpShaderLock;
        bool                    m_bCompShaderLock;
        //bool LoadShaderFromFile( char* szFile, char* szFn, char* szProfile,
        //                         LPD3DXCONSTANTTABLE* ppConstTable, void** ppShader );
        #define SHADER_WARP  0
        #define SHADER_COMP  1
        #define SHADER_BLUR  2
        #define SHADER_OTHER 3
        bool LoadShaderFromMemory( const char* szShaderText, char* szFn, char* szProfile,
                                   LPD3DXCONSTANTTABLE* ppConstTable, void** ppShader, int shaderType, bool bHardErrors, bool bRecompileOnly);
        bool RecompileVShader(const char* szShadersText, VShaderInfo *si, int shaderType, bool bHardErrors, bool bRecompileOnly);
        bool RecompilePShader(const char* szShadersText, PShaderInfo *si, int shaderType, bool bHardErrors, int PSVersion, bool bRecompileOnly);
        bool EvictSomeTexture();
        void UpdateLiveTextures();
        typedef std::vector<TexInfo> TexInfoList;
        TexInfoList     m_textures;
        bool m_bNeedRescanTexturesDir;
        // vertex declarations:
        IDirect3DVertexDeclaration9* m_pSpriteVertDecl;
        IDirect3DVertexDeclaration9* m_pWfVertDecl;
        IDirect3DVertexDeclaration9* m_pMyVertDecl;

        D3DXVECTOR4 m_rand_frame;  // 4 random floats (0..1); randomized once per frame; fed to pixel shaders.

        // RUNTIME SETTINGS THAT WE'VE ADDED
        float       m_prev_time;
        bool		m_bTexSizeWasAutoPow2;
		bool        m_bTexSizeWasAutoExact;
        bool		m_bPresetLockedByUser;
        bool		m_bPresetLockedByCode;
        float		m_fAnimTime;
        float		m_fStartTime;
        float		m_fPresetStartTime;
        float		m_fNextPresetTime;
        float       m_fSnapPoint;
        CState		*m_pState;				// points to current CState
        CState		*m_pOldState;			// points to previous CState
        CState		*m_pNewState;			// points to the coming CState - we're not yet blending to it b/c we're still compiling the shaders for it!
        int         m_nLoadingPreset;
        wchar_t     m_szLoadingPreset[32768];
        float       m_fLoadingPresetBlendTime;
        int         m_nPresetsLoadedTotal; //important for texture eviction age-tracking...
        CState		m_state_DO_NOT_USE[3];	// do not use; use pState and pOldState instead.
        ui_mode		m_UI_mode;				// can be UI_REGULAR, UI_LOAD, UI_SAVEHOW, or UI_SAVEAS

        #define MASH_SLOTS 5
        #define MASH_APPLY_DELAY_FRAMES 1
        int         m_nMashSlot;    //0..MASH_SLOTS-1
        int         m_nMashPreset[MASH_SLOTS];
        int         m_nLastMashChangeFrame[MASH_SLOTS];

        bool		m_bUserPagedUp;
        bool		m_bUserPagedDown;
        float		m_fMotionVectorsTempDx;
        float		m_fMotionVectorsTempDy;

        td_waitstr  m_waitstring;
        void		WaitString_NukeSelection();
        void		WaitString_Cut();
        void		WaitString_Copy();
        void		WaitString_Paste();
        void		WaitString_SeekLeftWord();
        void		WaitString_SeekRightWord();
        int			WaitString_GetCursorColumn();
        int			WaitString_GetLineLength();
        void		WaitString_SeekUpOneLine();
        void		WaitString_SeekDownOneLine();

        int			m_nPresets;			// the # of entries in the file listing.  Includes directories and then files, sorted alphabetically.
        int			m_nDirs;			// the # of presets that are actually directories.  Always between 0 and m_nPresets.
        int			m_nPresetListCurPos;// Index of the currently-HIGHLIGHTED preset (the user must press Enter on it to select it).
        int			m_nCurrentPreset;	// Index of the currently-RUNNING preset.
								        //   Note that this is NOT the same as the currently-highlighted preset! (that's m_nPresetListCurPos)
								        //   Be careful - this can be -1 if the user changed dir. & a new preset hasn't been loaded yet.
        wchar_t		m_szCurrentPresetFile[32768];	// full path; supports long preset filenames and paths
        PresetList  m_presets;
	    void		UpdatePresetList(bool bBackground=false, bool bForce=false, bool bTryReselectCurrentPreset=true);
        wchar_t     m_szUpdatePresetMask[MAX_PATH];
        bool        m_bPresetListReady;
	    //void		UpdatePresetRatings();
        //int         m_nRatingReadProgress;  // equals 'm_nPresets' if all ratings are read in & ready to go; -1 if uninitialized; otherwise, it's still reading them in, and range is: [0 .. m_nPresets-1]
        bool        m_bInitialPresetSelected;
        std::wstring m_startupPresetFile; // One-time file argument from Explorer or the command line.

        // PRESET HISTORY
        #define PRESET_HIST_LEN (64+2)     // make this 2 more than the # you REALLY want to be able to go back.
        std::wstring     m_presetHistory[PRESET_HIST_LEN];   //circular
        int         m_presetHistoryPos;
        int         m_presetHistoryBackFence;
        int         m_presetHistoryFwdFence;
        void        PrevPreset(float fBlendTime);
        void        NextPreset(float fBlendTime);  // if not retracing our former steps, it will choose a random one.
        void        OnFinishedLoadingPreset();

        FFT            myfft;
        FFT            myfftshader;
        td_mysounddata mysound;
        bool            m_bFreezeBeatDetection;
        float           m_frozenBeatDetection[6]; // bass, mid, treb, bass_att, mid_att, treb_att
        void            ToggleBeatDetectionFreeze(bool showNotification = true);

        // stuff for displaying text to user:
        bool		m_bShowFPS;
        bool		m_bShowRating;
        bool		m_bShowPresetInfo;
        std::atomic<bool> m_bFilterProfanityOnPresetNames{false};
        void TogglePresetProfanityFilter(bool showNotification = true);
        std::wstring GetPresetDisplayName(const wchar_t* name) const;
        int		    m_bShowDebugInfo;
        bool		m_bShowSongTitle;
        bool		m_bShowSongTime;
        bool		m_bShowSongLen;
		int			m_nSongTimeDisplayMode;
        bool        m_bEnableLyrics;
        wchar_t     m_szLyricsFontFace[128] = L"Times New Roman";
        bool        m_bLyricsFontBold = false;
        bool        m_bLyricsFontItalic = true;
        int         m_nLyricsFontSize = 48;
        bool        m_bLyricsFontAA = true;
        int         m_nLyricsFontColorR = 180;
        int         m_nLyricsFontColorG = 0;
        int         m_nLyricsFontColorB = 255;
        float		m_fShowRatingUntilThisTime;

        #define ERR_ALL    0
        #define ERR_INIT   1  //specifically, loading a preset
        #define ERR_PRESET 2  //specifically, loading a preset
        #define ERR_MISC   3
        #define ERR_NOTIFY 4  // a simple notification - not an error at all. ("shuffle is now ON." etc.)
                              // NOTE: each NOTIFY msg clears all the old NOTIFY messages!
        #define ERR_SCANNING_PRESETS 5
        #define ERR_SHADER_PRECACHE 6
        #define ERR_TRANSITION 7
        std::mutex  m_errorsMutex;
        ErrorMsgList m_errors;
        void        AddNotif(wchar_t* szMsg);
        void        AddNotif(wchar_t* szMsg, float time);
        void        AddErrorNotif(wchar_t* szMsg);
        void        AddError(wchar_t* szMsg, float fDuration, int category=ERR_ALL, bool bBold=true);
        void        ClearErrors(int category=ERR_ALL);  // 0=all categories


        void GetSongTitle(wchar_t *szSongTitle, int nSize);
		void CycleSongTimeDisplay();
		bool GetSongTimeText(wchar_t *szSongTime, int nSize);
        void UpdateLyrics();
        bool DiscordPresenceEnabled() const { return m_discordPresence.Enabled(); }
        void ToggleDiscordPresence(bool showNotification = true);
        void ToggleLyrics(bool showNotification = true);
        void OpenLyricsEditor(HWND owner);

        //musik::core::sdk::IPlaybackService* playbackService;
        std::string emulatedWinampSongTitle;
        char		m_szDebugMessage[512];
        wchar_t		m_szSongTitle    [512];
        wchar_t		m_szSongTitlePrev[512];
        std::wstring m_lastLyricsLine;
        DiscordPresence m_discordPresence;
        BeatDropLyricsManager m_lyricsManager;
        BeatDropLyricsEditor m_lyricsEditor;
        BeatDropLyricsRenderer m_lyricsRenderer;

        // stuff for menu system:
        CMilkMenu	*m_pCurMenu;	// should always be valid!
        CMilkMenu	 m_menuPreset;
        CMilkMenu	  m_menuWave;
        CMilkMenu	  m_menuAugment;
        CMilkMenu	  m_menuCustomWave;
        CMilkMenu	  m_menuCustomShape;
        CMilkMenu	  m_menuMotion;
        CMilkMenu	  m_menuPost;
        CMilkMenu     m_menuFFTShader;
        CMilkMenu    m_menuWavecode[MAX_CUSTOM_WAVES];
        CMilkMenu    m_menuShapecode[MAX_CUSTOM_SHAPES];
        bool         m_bShowShaderHelp;

        wchar_t		m_szMilkdrop2Path[MAX_PATH];		// ends in a backslash
        wchar_t		m_szMsgIniFile[MAX_PATH];
        wchar_t     m_szImgIniFile[MAX_PATH];
        wchar_t		m_szPresetDir[MAX_PATH];
        wchar_t     m_szPresetStartup[MAX_PATH];
        float		m_fRandStart[4];

        // DIRECTX 9:
        IDirect3DTexture9 *m_lpVS[2];
        struct ShapeTextureCapture
        {
            std::shared_ptr<IDirect3DTexture9> texture;
            float centerX = 0.5f;
            float centerY = 0.5f;
            bool used = false;
            bool update = false;
            bool hasCurrentCenter = false;

            bool IsCentered() const { return centerX == 0.5f && centerY == 0.5f; }
        };
        std::array<ShapeTextureCapture, MAX_CUSTOM_SHAPES> m_shapeTextureCaptures;
        std::array<ShapeTextureCapture, MAX_CUSTOM_SHAPES> m_transitionShapes;
        std::shared_ptr<IDirect3DTexture9> m_transitionCenteredShape;
        std::shared_ptr<IDirect3DTexture9> m_centeredShapeCapture;
        bool m_shapeTextureMidpointPending = false;
        IDirect3DTexture9* m_lpFFTTexture = nullptr;  // FFT Samplesx2 R32F FFT spectrum texture (row 0: smoothed, row 1: peak hold)
        IDirect3DTexture9* m_lpWaveTexture = nullptr; // Waveform Samplesx2 R32F Waveform texture (row 0: left, row 1: right)
        struct ShaderFftEnvelope
        {
            float smoothed[MY_FFT_SHADER_SAMPLES] = {};
            float peak[MY_FFT_SHADER_SAMPLES] = {};
            int hold[MY_FFT_SHADER_SAMPLES] = {};
        };
        ShaderFftEnvelope m_shaderFft, m_transitionFft;
        BeatDropText::ComPtr<IDirect3DTexture9> m_transitionFftTexture;
        void UploadShaderFft(IDirect3DTexture9* texture, const ShaderFftEnvelope& envelope);
        #define NUM_BLUR_TEX 6
        #if (NUM_BLUR_TEX>0)
	    IDirect3DTexture9 *m_lpBlur[NUM_BLUR_TEX]; // each is successively 1/2 size of prev.
        IDirect3DTexture9* m_transitionBlur[NUM_BLUR_TEX] = {};
        int               m_nBlurTexW[NUM_BLUR_TEX];
        int               m_nBlurTexH[NUM_BLUR_TEX];
        #endif
        int m_nHighestBlurTexUsedThisFrame;
        IDirect3DTexture9 *m_lpDDSTitle;    // CAREFUL: MIGHT BE NULL (if not enough mem)!
        int               m_nTitleTexSizeX, m_nTitleTexSizeY;
        UINT              m_adapterId;
        MYVERTEX          *m_verts;
        MYVERTEX          *m_verts_temp;
        td_vertinfo       *m_vertinfo;
        int               *m_indices_strip;
        int               *m_indices_list;

        // for final composite grid:
        #define FCGSX 32 // final composite gridsize - # verts - should be EVEN.
        #define FCGSY 24 // final composite gridsize - # verts - should be EVEN.
                         // # of grid *cells* is two less,
                         // since we have redundant verts along the center line in X and Y (...for clean 'ang' interp)
        MYVERTEX    m_comp_verts[FCGSX*FCGSY];
        int         m_comp_indices[(FCGSX-2)*(FCGSY-2)*2*3];

        bool		m_bMMX;
        //bool		m_bSSE;
        bool        m_bHasFocus;
        bool        m_bHadFocus;
        bool		m_bOrigScrollLockState;
        //bool      m_bMilkdropScrollLockState;  // saved when focus is lost; restored when focus is regained

        int         m_nNumericInputMode;	// NUMERIC_INPUT_MODE_CUST_MSG, NUMERIC_INPUT_MODE_SPRITE
        int         m_nNumericInputNum;
        int			m_nNumericInputDigits;
        td_custom_msg_font   m_CustomMessageFont[MAX_CUSTOM_MESSAGE_FONTS];
        td_custom_msg        m_CustomMessage[MAX_CUSTOM_MESSAGES];

        texmgr      m_texmgr;		// for user sprites

        td_supertext m_supertext;	// **contains info about current Song Title or Custom Message.**

        IDirect3DTexture9 *m_tracer_tex;

        int         m_nFramesSinceResize;

        char        m_szShaderIncludeText[MAX_SHADER_INCLUDE_LEN];     // note: this still has char 13's and 10's in it - it's never edited on screen or loaded/saved with a preset.
        int         m_nShaderIncludeTextLen;          //  # of chars, not including the final NULL.
        char        m_szDefaultWarpVShaderText[32768]; // THIS HAS CHAR 13/10 CONVERTED TO LINEFEED_CONTROL_CHAR
        char        m_szDefaultWarpPShaderText[32768]; // THIS HAS CHAR 13/10 CONVERTED TO LINEFEED_CONTROL_CHAR
        char        m_szDefaultCompVShaderText[32768]; // THIS HAS CHAR 13/10 CONVERTED TO LINEFEED_CONTROL_CHAR
        char        m_szDefaultCompPShaderText[32768]; // THIS HAS CHAR 13/10 CONVERTED TO LINEFEED_CONTROL_CHAR
        char        m_szBlurVS[32768];
        char        m_szBlurPSX[32768];
        char        m_szBlurPSY[32768];
        void        GenWarpPShaderText(char* szShaderText, float decay, float decay_r, float decay_g, float decay_b, bool bWrap);
        void        GenCompPShaderText(char *szShaderText, float brightness, float ve_alpha, float ve_zoom, int ve_orient, float hue_shader, bool bBrighten, bool bDarken, bool bSolarize, bool bInvert);

   //====[ 2. methods added: ]=====================================================================================

        bool RenderFrame(int bRedraw);
        bool m_spoutFrameReady = false;
        void AlignWave(int nSamples);

        void        DrawTooltip(wchar_t* str, int xR, int yB);
        void        RandomizeBlendPattern(bool forceRandom = false);
        void        GenPlasma(int x0, int x1, int y0, int y1, float dt);
        void        RemoveAngleBrackets(wchar_t* str);
        void        LoadPerFrameEvallibVars(CState* pState);
        void        LoadCustomWavePerFrameEvallibVars(CState* pState, int i);
        void        LoadCustomShapePerFrameEvallibVars(CState* pState, int i, int instance);
    	void		WriteRealtimeConfig();	// called on Finish()
	    void		dumpmsg(wchar_t *s);
	    void		Randomize();
	    void		LoadRandomPreset(float fBlendTime);
	    bool		LoadPreset(const wchar_t *szPresetFilename, float fBlendTime);
        void        LoadPresetTick();
        void        FindValidPresetDir();
	    wchar_t*	GetMsgIniFile()    { return m_szMsgIniFile; };
	    wchar_t*    GetPresetDir()     { return m_szPresetDir; };
	    void		SavePresetAs(wchar_t *szNewFile);		// overwrites the file if it was already there.
	    void		DeletePresetFile(wchar_t *szDelFile);
	    void		RenamePresetFile(wchar_t *szOldFile, wchar_t *szNewFile);
	    void		SetCurrentPresetRating(float fNewRating);
	    void		SeekToPreset(wchar_t cStartChar);
	    bool		ReversePropagatePoint(float fx, float fy, float *fx2, float *fy2);
	    int 		HandleRegularKey(WPARAM wParam);
	    bool		OnResizeGraphicsWindow();
	    bool		OnResizeTextWindow();
	    void		ClearGraphicsWindow();	// for windowed mode only
	    void		LaunchCustomMessage(int nMsgNum);
	    void		ReadCustomMessages();
	    void		LaunchSongTitleAnim();
        void        ToggleRecording();
        void        CaptureScreenshot();
        void        FinishHdrScreenshot(bool frameReady);
        bool        m_hdrScreenshotRequested = false;
        bool        SaveScreenshot(IDirect3DSurface9* target, bool hdr);

	    bool		RenderStringToTitleTexture();
	    void		ShowSongTitleAnim(/*IDirect3DTexture9* lpRenderTarget,*/ int w, int h, float fProgress);
	    void		DrawWave(float *fL, float *fR);
        void        DrawCustomWaves(bool background, bool publishWaveValues);
        void        DrawCustomShapes(bool background);
        void        UpdateShapeTextureCaptures(IDirect3DDevice9* device);
	    void		DrawPresetBordersAndCenter();
        void        ComputeGridAlphaValues();
        //void        WarpedBlit();
                     // note: 'bFlipAlpha' just flips the alpha blending in fixed-fn pipeline - not the values for culling tiles.
	    void		 WarpedBlit_Shaders  (int nPass, bool bAlphaBlend, bool bFlipAlpha, bool bCullTiles, bool bFlipCulling);
        void		 WarpedBlit_NoShaders(int nPass, bool bAlphaBlend, bool bFlipAlpha, bool bCullTiles, bool bFlipCulling);
	    void		 ShowToUser_Shaders  (int nPass, bool bAlphaBlend, bool bFlipAlpha, bool bCullTiles, bool bFlipCulling);
	    void		 ShowToUser_NoShaders();
        void        BlurPasses();
        void        GetSafeBlurMinMax(CState* pState, float* blur_min, float* blur_max);
	    void		RunPerFrameEquations(int code);
        void DrawUserSprites(IDirect3DTexture9* currentFeedback, IDirect3DTexture9* outgoingFeedback);
	    void		MergeSortPresets(int left, int right);
	    void		BuildMenus();
        void        SetMenusForPresetVersion(int WarpPSVersion, int CompPSVersion);
	    //void  ResetWindowSizeOnDisk();
	    bool		LaunchSprite(int nSpriteNum, int nSlot);
	    void		KillSprite(int iSlot);
        void        DoCustomSoundAnalysis();
        void        DrawMotionVectors();

        bool        LoadShaders(PShaderSet* sh, CState* pState, bool bTick, bool bCompileOnly);
        void        CompilePresetShadersToFile(wchar_t* sPresetFile);
        void        UvToMathSpace(float u, float v, float* rad, float* ang);
        void        ApplyShaderParams(CShaderParams* p, LPD3DXCONSTANTTABLE pCT, CState* pState, bool transition = false);
        void        RestoreShaderParams();
        void        SaveShaderBytecodeToFile(ID3DXBuffer* pShaderByteCode, uint32_t checksum, char* prefix);
        ID3DXBuffer*LoadShaderBytecodeFromFile(uint32_t checksum, char* prefix);
        uint32_t    crc32(const char* data, size_t length);
        bool        AddNoiseTex(const wchar_t* szTexName, int size, int zoom_factor);
        bool        AddNoiseVol(const wchar_t* szTexName, int size, int zoom_factor);


    //====[ 3. virtual functions: ]===========================================================================

        virtual void OverrideDefaults();
        virtual void MyPreInitialize();
        virtual void MyReadConfig();
        virtual void MyWriteConfig();
        virtual int  AllocateMyNonDx9Stuff();
        virtual void  CleanUpMyNonDx9Stuff();
        virtual int  AllocateMyDX9Stuff();
        virtual void  CleanUpMyDX9Stuff(int final_cleanup);
        virtual void MyRenderFn(int redraw);
        virtual void MyRenderUI(int *upper_left_corner_y, int *upper_right_corner_y, int *lower_left_corner_y, int *lower_right_corner_y, int xL, int xR);
        virtual LRESULT MyWindowProc(HWND hWnd, unsigned uMsg, WPARAM wParam, LPARAM lParam);
        virtual void OnAltK();
};

#endif
