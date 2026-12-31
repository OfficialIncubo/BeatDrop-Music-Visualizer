#include <cmath>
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

/*
    TO DO
    -----
    -done/v1.06:
        -(nothing yet)
        -
        -
    -to do/v1.06:
        -FFT: high freq. data kinda sucks because of the 8-bit samples we get in;
            look for justin to put 16-bit vis data into wa5.
        -make an 'advanced view' button on config panel; hide complicated stuff
            til they click that.
        -put an asterisk(*) next to the 'max framerate' values that
            are ideal (given the current windows display mode or selected FS dispmode).
        -or add checkbox: "smart sync"
            -> matches FPS limit to nearest integer divisor of refresh rate.
        -debug.txt/logging support!
        -audio: make it a DSP plugin? then we could get the complete, continuous waveform
            and overlap our waveform windows, so we'd never miss a brief high note.
        -bugs:
            -vms plugins sometimes freeze after a several-minute pause; I've seen it
                with most of them.  hard to repro, though.
            -running FS on monitor 2, hit ALT-TAB -> minimizes!!!
                -but only if you let go of TAB first.  Let go of ALT first and it's fine!
                -> means it's related to the keyup...
            -fix delayloadhelper leak; one for each launch to config panel/plugin.
            -also, delayload(d3d9.dll) still leaks, if plugin has error initializing and
                quits by returning false from PluginInitialize().
        -add config panel option to ignore fake-fullscreen tips
            -"tip" boxes in dxcontext.cpp
            -"notice" box on WM_ACTIVATEAPP?
        -desktop mode:
            -icon context menus: 'send to', 'cut', and 'copy' links do nothing.
                -http://netez.com/2xExplorer/shellFAQ/bas_context.html
            -create a 2nd texture to render all icon text labels into
                (they're the sole reason that desktop mode is slow)
            -in UpdateIconBitmaps, don't read the whole bitmap and THEN
                realize it's a dupe; try to compare icon filename+index or somethign?
            -DRAG AND DROP.  COMPLICATED; MANY DETAILS.
                -http://netez.com/2xExplorer/shellFAQ/adv_drag.html
                -http://www.codeproject.com/shell/explorerdragdrop.asp
                -hmm... you can't drag icons between the 2 desktops (ugh)
            -multiple delete/open/props/etc
            -delete + enter + arrow keys.
            -try to solve mysteries w/ShellExecuteEx() and desktop *shortcuts* (*.lnk).
            -(notice that when icons are selected, they get modulated by the
                highlight color, when they should be blended 50% with that color.)

    ---------------------------
    final touches:
        -Tests:
            -make sure desktop still functions/responds properly when winamp paused
            -desktop mode + multimon:
                -try desktop mode on all monitors
                -try moving taskbar around; make sure icons are in the
                    right place, that context menus (general & for
                    specific icons) pop up in the right place, and that
                    text-off-left-edge is ok.
                -try setting the 2 monitors to different/same resolutions
        -check tab order of config panel controls!
        -Clean All
        -build in release mode to include in the ZIP
        -leave only one file open in workspace: README.TXT.
        -TEMPORARILY "ATTRIB -R" ALL FILES BEFORE ZIPPING THEM!

    ---------------------------
    KEEP IN VIEW:
        -EMBEDWND:
            -kiv: on resize of embedwnd, it's out of our control; winamp
                resizes the child every time the mouse position changes,
                and we have to cleanup & reallocate everything, b/c we
                can't tell when the resize begins & ends.
                [justin said he'd fix in wa5, though]
            -kiv: with embedded windows of any type (plugin, playlist, etc.)
                you can't place the winamp main wnd over them.
            -kiv: embedded windows are child windows and don't get the
                WM_SETFOCUS or WM_KILLFOCUS messages when they get or lose
                the focus.  (For a workaround, see milkdrop & scroll lock key.)
            -kiv: tiny bug (IGNORE): when switching between embedwnd &
                no-embedding, the window gets scooted a tiny tiny bit.
        -kiv: fake fullscreen mode w/multiple monitors: there is no way
            to keep the taskbar from popping up [potentially overtop of
            the plugin] when you click on something besides the plugin.
            To get around this, use true fullscreen mode.
        -kiv: max_fps implementation assumptions:
            -that most computers support high-precision timer
            -that no computers [regularly] sleep for more than 1-2 ms
                when you call Sleep(1) after timeBeginPeriod(1).
        -reminder: if vms_desktop.dll's interface needs changed,
            it will have to be renamed!  (version # upgrades are ok
            as long as it won't break on an old version; if the
            new functionality is essential, rename the DLL.)

    ---------------------------
    REMEMBER:
        -GF2MX + GF4 have icon scooting probs in desktop mode
            (when taskbar is on upper or left edge of screen)
        -Radeon is the one w/super slow text probs @ 1280x1024.
            (it goes unstable after you show playlist AND helpscr; -> ~1 fps)
        -Mark's win98 machine has hidden cursor (in all modes),
            but no one else seems to have this problem.
        -links:
            -win2k-only-style desktop mode: (uses VirtualAllocEx, vs. DLL Injection)
                http://www.digiwar.com/scripts/renderpage.php?section=2&subsection=2
            -http://www.experts-exchange.com/Programming/Programming_Platforms/Win_Prog/Q_20096218.html
*/
#include "pluginshell.h"
#include "unicode_text.h"
#include "utility.h"
#include "defines.h"
#include "shell_defines.h"
#include "resource.h"
#include "wasabi.h"
#include <WinUser.h>
#include "Milkdrop2PcmVisualizer.h"
#include "AutoCharFn.h"
#include <mmsystem.h>
#include "plugin.h"
#include "recording.h"
#include <shobjidl.h>
#include <shlobj.h>
#include <future>
#include "../audio/audiobuf.h"
#include "../audio/loopback-capture.h"
#include <shellapi.h>
#include <commctrl.h>
#pragma comment(lib,"winmm.lib")    // for timeGetTime

extern CPlugin g_plugin;
static UINT WM_TASKBARCREATED = 0;
#define TIMER_DESKTOP_REFRESH 1024
#define TIMER_DESKTOP_WATCHDOG 1025

static bool IsDesktopSettingChange(WPARAM wParam, LPARAM lParam)
{
	if (wParam == SPI_SETDESKWALLPAPER || wParam == SPI_SETWORKAREA)
		return true;

	if (!lParam)
		return false;

	const wchar_t* area = reinterpret_cast<const wchar_t*>(lParam);
	return _wcsicmp(area, L"Desktop") == 0 ||
		_wcsicmp(area, L"Control Panel\\Desktop") == 0;
}

static void StopDesktopModeTimers(HWND hwnd)
{
	KillTimer(hwnd, TIMER_DESKTOP_REFRESH);
	KillTimer(hwnd, TIMER_DESKTOP_WATCHDOG);
}

// Show/Hide Render Window Initializations
NOTIFYICONDATA nid = {};
bool renderWindowHidden = false;
HWND g_hWnd = NULL;
bool trayIconRegistered = false;
bool desktopModeHotkeyRegistered = false;
// Keep the HWND that owns the shell entry separately from nid.hWnd. During
// desktop recovery the renderer HWND can be replaced before the old entry is
// deleted, which otherwise leaves duplicate notification icons behind.
static HWND trayIconOwnerHwnd = NULL;

void UpdateTrayIconForHiddenWindow();
void UpdateTrayIconForShownWindow();
void UpdateTrayIconForDesktopMode();

static void HandleCtrlW(HWND hwnd)
{
	if (g_plugin.m_bDesktopMode)
		return;

	if (!IsWindowVisible(hwnd))
	{
		RestoreRenderWindowIcon(hwnd);
		UpdateTrayIconForShownWindow();
		SetForegroundWindow(hwnd);
		SetFocus(hwnd);
	}
	else
	{
		ShowWindow(hwnd, SW_HIDE);
		UpdateTrayIconForHiddenWindow();
	}
}

static void RevealHiddenRenderWindow(HWND hwnd)
{
	if (!g_plugin.m_bDesktopMode && (renderWindowHidden || !IsWindowVisible(hwnd)))
	{
		RestoreRenderWindowIcon(hwnd);
		UpdateTrayIconForShownWindow();
	}
}

static void HandleShiftW(HWND hwnd)
{
	RevealHiddenRenderWindow(hwnd);
	g_plugin.m_mouseDown = 0;
	g_plugin.ToggleDesktopMode(hwnd);
	if (!g_plugin.m_bDesktopMode)
		StopDesktopModeTimers(hwnd);
}

static const UINT WM_TRAY_MENU_COMMAND = WM_APP + 10;
static volatile LONG trayMenuOpen = 0;

static void EnsureTrayIconRegistered()
{
	if (!nid.hWnd || !IsWindow(nid.hWnd))
		return;

	if (trayIconOwnerHwnd && trayIconOwnerHwnd != nid.hWnd)
	{
		NOTIFYICONDATA oldNid = nid;
		oldNid.hWnd = trayIconOwnerHwnd;
		Shell_NotifyIcon(NIM_DELETE, &oldNid);
		trayIconOwnerHwnd = NULL;
		trayIconRegistered = false;
	}

	if (!trayIconRegistered)
	{
		// Explorer may still be rebuilding the notification area after a restart.
		// Keep the registration state so the desktop watchdog can retry safely.
		Shell_NotifyIcon(NIM_DELETE, &nid);
		trayIconRegistered = Shell_NotifyIcon(NIM_ADD, &nid) != FALSE;
		if (trayIconRegistered)
			trayIconOwnerHwnd = nid.hWnd;
	}
	else if (!Shell_NotifyIcon(NIM_MODIFY, &nid))
	{
		// The shell can forget an icon without destroying our window.
		trayIconRegistered = false;
		EnsureTrayIconRegistered();
	}
}

enum TrayMenuCommand
{
	TRAY_MENU_SHOW_WINDOW = 2000,
	TRAY_MENU_ENABLE_LYRICS,
	TRAY_MENU_OPEN_LYRICS_EDITOR,
	TRAY_MENU_SPOUT,
	TRAY_MENU_LOCK_PRESET,
	TRAY_MENU_AUTO_LOCK_SILENCE,
	TRAY_MENU_ORDER,
	TRAY_MENU_NEXT_PRESET,
	TRAY_MENU_NEXT_PRESET_SOFTCUT,
	TRAY_MENU_PREVIOUS_PRESET,
	TRAY_MENU_RELOAD_PRESET,
	TRAY_MENU_RESET_TIME,
	TRAY_MENU_FREEZE_BEAT,
	TRAY_MENU_AUDIO_DEVICE,
	TRAY_MENU_EXPORT_SDR,
	TRAY_MENU_RECORD,
	TRAY_MENU_SCREENSHOT,
	TRAY_MENU_PLAY,
	TRAY_MENU_PAUSE,
	TRAY_MENU_STOP,
	TRAY_MENU_PREVIOUS_TRACK,
	TRAY_MENU_NEXT_TRACK,
	TRAY_MENU_SEEK_LEFT,
	TRAY_MENU_SEEK_RIGHT,
	TRAY_MENU_FULLSCREEN,
	TRAY_MENU_MONITOR_STRETCH,
	TRAY_MENU_BORDERLESS,
	TRAY_MENU_HIDE_WINDOW,
	TRAY_MENU_DESKTOP_MODE,
	TRAY_MENU_ALWAYS_ON_TOP,
	TRAY_MENU_TRANSPARENCY,
	TRAY_MENU_EXIT,
	TRAY_MENU_FILTER_PRESET_PROFANITY,
	TRAY_MENU_AUDIO_SENSITIVITY_BASE = 2100,
	TRAY_MENU_FPS_BASE = 2200,
	TRAY_MENU_TRANSITION_BASE = 2600,
    TRAY_MENU_TRANSITION_MODE_BASE = 2620,
    TRAY_MENU_CUSTOM_TRANSITION_SELECT = 2623,
	TRAY_MENU_HARDCUT_BASE = 2700,
    TRAY_MENU_WEBCAM_MODE_BASE = 2800,
    TRAY_MENU_WEBCAM_OPACITIES = 2810,
    TRAY_MENU_WEBCAM_SET_OPACITY_BASE = 2820,
    TRAY_MENU_WEBCAM_SELECT = 2830,
    TRAY_MENU_HDR = 2840,
    TRAY_MENU_HDR_CALIBRATION = 2841,
    TRAY_MENU_DISCORD_PRESENCE = 2842,
    TRAY_MENU_DESKTOP_PRIMARY = 2843,
    TRAY_MENU_DESKTOP_STRETCH = 2844,
    TRAY_MENU_DESKTOP_SELECT = 2845,
    TRAY_MENU_REGISTER_MILK = 2846,
    TRAY_MENU_REMOVE_MILK_REGISTRATION = 2847,
    TRAY_MENU_WEBCAM_DEVICE_BASE = 10000
};

static void ToggleTraySpout()
{
	g_plugin.bSpoutChanged = true;
	g_plugin.bSpoutOut = !g_plugin.bSpoutOut;
	if (g_plugin.bInitialized)
	{
		g_plugin.spoutsender.ReleaseDX9sender();
		g_plugin.bInitialized = false;
	}
}

static void ExecuteTrayMenuCommand(HWND hwnd, UINT command, LPARAM value = 0);

struct ContextMenuRequest
{
    struct CustomTransitionItem
    {
        std::wstring filename;
        std::wstring label;
        bool selected;
    };

    HWND hwnd;
    bool visualWindowMenu;
    BeatDropWebcam::Mode webcamMode;
    bool hdrActive;
    bool discordPresenceEnabled;
    bool recording;
    std::wstring selectedCamera;
    unsigned long long cameraSelection;
    CPlugin::TransitionMode transitionMode;
    int transitionPattern;
    std::vector<CustomTransitionItem> customTransitions;
    CPlugin::DesktopMonitorMode desktopMonitorMode;
    std::wstring desktopMonitorId;
};

static constexpr int WebcamOpacityResolution = 1000;
// Owned and accessed only by the renderer/UI thread, independently of popup menus.
static HWND webcamOpacityWindow = nullptr;
static bool updatingWebcamOpacityControls = false;

static INT_PTR CALLBACK WebcamOpacityDialogProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_INITDIALOG)
    {
        // CreateDialogParam sends WM_INITDIALOG synchronously; the initial
        // values only need to remain alive until window creation returns.
        const auto* opacity = reinterpret_cast<const float*>(lParam);
        updatingWebcamOpacityControls = true;
        for (int i = 0; i < 3; ++i)
        {
            const HWND slider = GetDlgItem(dialog, IDC_WEBCAM_DEEP_SLIDER + i);
            SendMessageW(slider, TBM_SETRANGE, TRUE, MAKELPARAM(0, WebcamOpacityResolution));
            SendMessageW(slider, TBM_SETPOS, TRUE, static_cast<int>(opacity[i] * WebcamOpacityResolution + 0.5f));
            SendMessageW(slider, TBM_SETPAGESIZE, 0, WebcamOpacityResolution / 20);
            wchar_t label[32];
            swprintf_s(label, L"%.3f", opacity[i]);
            SetDlgItemTextW(dialog, IDC_WEBCAM_DEEP_VALUE + i, label);
        }
        const HICON icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_PLUGIN_ICON));
        SendMessageW(dialog, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
        SendMessageW(dialog, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
        updatingWebcamOpacityControls = false;
        SetFocus(GetDlgItem(dialog, IDC_WEBCAM_DEEP_SLIDER));
        return FALSE;
    }
    if (message == WM_COMMAND && !updatingWebcamOpacityControls &&
        LOWORD(wParam) >= IDC_WEBCAM_DEEP_VALUE && LOWORD(wParam) <= IDC_WEBCAM_TOP_VALUE)
    {
        int index=LOWORD(wParam)-IDC_WEBCAM_DEEP_VALUE;
        HWND slider=GetDlgItem(dialog,IDC_WEBCAM_DEEP_SLIDER+index);
        wchar_t text[64],*end=nullptr;GetDlgItemTextW(dialog,LOWORD(wParam),text,64);
        float value=wcstof(text,&end);while(end && (*end==L' '||*end==L'\t'))++end;
        bool valid=end!=text && end && !*end && std::isfinite(value) && value>=0 && value<=1;
        if(HIWORD(wParam)==EN_CHANGE && valid) {
            int position=static_cast<int>(value*WebcamOpacityResolution+.5f);
            SendMessageW(slider,TBM_SETPOS,TRUE,position);
            PostMessageW(g_hWnd,WM_TRAY_MENU_COMMAND,TRAY_MENU_WEBCAM_SET_OPACITY_BASE+index,position);
        }
        if(HIWORD(wParam)==EN_KILLFOCUS) {
            // Keep incomplete/invalid typing harmless and restore the last
            // accepted value when leaving the box. Match slider precision.
            int position=static_cast<int>(SendMessageW(slider,TBM_GETPOS,0,0));
            swprintf_s(text,L"%.3f",position/static_cast<float>(WebcamOpacityResolution));
            updatingWebcamOpacityControls=true;SetDlgItemTextW(dialog,LOWORD(wParam),text);updatingWebcamOpacityControls=false;
        }
        return TRUE;
    }
    if (message == WM_COMMAND && HIWORD(wParam) == BN_CLICKED &&
        LOWORD(wParam) >= IDC_WEBCAM_DEEP_RESET && LOWORD(wParam) <= IDC_WEBCAM_TOP_RESET)
    {
        const int index = LOWORD(wParam) - IDC_WEBCAM_DEEP_RESET;
        const HWND slider = GetDlgItem(dialog, IDC_WEBCAM_DEEP_SLIDER + index);
        SendMessageW(slider, TBM_SETPOS, TRUE, WebcamOpacityResolution / 2);
        // Programmatic slider changes do not send WM_HSCROLL themselves.
        // Reuse the live-preview handler to update the label and renderer.
        SendMessageW(dialog, WM_HSCROLL, TB_THUMBPOSITION, reinterpret_cast<LPARAM>(slider));
        return TRUE;
    }
    if (message == WM_HSCROLL)
    {
        const int index = GetDlgCtrlID(reinterpret_cast<HWND>(lParam)) - IDC_WEBCAM_DEEP_SLIDER;
        if (index >= 0 && index < 3)
        {
            const int position = static_cast<int>(SendMessageW(reinterpret_cast<HWND>(lParam), TBM_GETPOS, 0, 0));
            wchar_t label[32];
            swprintf_s(label, L"%.3f", position / static_cast<float>(WebcamOpacityResolution));
            updatingWebcamOpacityControls = true;
            SetDlgItemTextW(dialog, IDC_WEBCAM_DEEP_VALUE + index, label);
            updatingWebcamOpacityControls = false;
            PostMessageW(g_hWnd, WM_TRAY_MENU_COMMAND, TRAY_MENU_WEBCAM_SET_OPACITY_BASE + index, position);
        }
        return TRUE;
    }
    if (message == WM_CLOSE || (message == WM_COMMAND && (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL)))
    {
        DestroyWindow(dialog);
        return TRUE;
    }
    if (message == WM_NCDESTROY && webcamOpacityWindow == dialog)
        webcamOpacityWindow = nullptr;
    return FALSE;
}

static HWND hdrCalibrationWindow = nullptr;
struct HdrControlRange { float minimum, maximum, scale; };
static const HdrControlRange hdrControlRanges[] = {
    {0,1000,1}, {0,10000,1}, {0,4,1000}, {.25f,4,1000}, {.1f,4,1000}, {.1f,4,1000}
};
static bool ReadHdrControl(HWND dialog,int index,float& value) {
    wchar_t text[64],*end=nullptr;GetDlgItemTextW(dialog,IDC_HDR_VALUE_BASE+index,text,64);
    value=wcstof(text,&end);while(end && (*end==L' '||*end==L'\t'))++end;
    const auto& range=hdrControlRanges[index];
    return end!=text && end && !*end && std::isfinite(value) && value>=range.minimum && value<=range.maximum;
}

static bool populatingHdrControls=false;
static void PreviewHdrControl(HWND dialog,int index,float value) {
    HdrSettings next=g_plugin.m_hdr.settings;
    float* fields[]={&next.paperWhite,&next.peak,&next.highlights,&next.compression,&next.titleBrightness,&next.lyricsBrightness};
    *fields[index]=value;
    if(index<2) {
        float paired;
        if(ReadHdrControl(dialog,1-index,paired))*fields[1-index]=paired;
        if(next.paperWhite>0 && next.peak>0 && next.peak<next.paperWhite)return;
    }
    g_plugin.m_hdr.settings=next;
}
static void PopulateHdrCalibration(HWND dialog, const HdrSettings& values) {
    populatingHdrControls=true;
    const float numbers[]={values.paperWhite,values.peak,values.highlights,values.compression,values.titleBrightness,values.lyricsBrightness};
    for (int i=0;i<6;++i) { wchar_t text[32];swprintf_s(text,L"%.3f",numbers[i]);SetDlgItemTextW(dialog,IDC_HDR_VALUE_BASE+i,text); }
    populatingHdrControls=false;
}
static INT_PTR CALLBACK HdrCalibrationProc(HWND dialog,UINT message,WPARAM wParam,LPARAM lParam) {
    if(message==WM_INITDIALOG) {
        for(int i=0;i<6;++i) {
            const auto& range=hdrControlRanges[i];HWND slider=GetDlgItem(dialog,IDC_HDR_SLIDER_BASE+i);
            SendMessageW(slider,TBM_SETRANGEMIN,FALSE,static_cast<int>(range.minimum*range.scale));
            SendMessageW(slider,TBM_SETRANGEMAX,TRUE,static_cast<int>(range.maximum*range.scale));
            SendMessageW(slider,TBM_SETPAGESIZE,0,static_cast<int>((range.maximum-range.minimum)*range.scale/20));
        }
        PopulateHdrCalibration(dialog,g_plugin.m_hdr.settings);
        HICON icon=LoadIconW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDI_PLUGIN_ICON));
        SendMessageW(dialog,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(icon));
        SendMessageW(dialog,WM_SETICON,ICON_BIG,reinterpret_cast<LPARAM>(icon));
        return TRUE;
    }
    if(message==WM_COMMAND && HIWORD(wParam)==EN_CHANGE) {
        int index=LOWORD(wParam)-IDC_HDR_VALUE_BASE;float value;
        if(index>=0 && index<6 && ReadHdrControl(dialog,index,value)) {
            SendDlgItemMessageW(dialog,IDC_HDR_SLIDER_BASE+index,TBM_SETPOS,TRUE,static_cast<int>(value*hdrControlRanges[index].scale+.5f));
            if(!populatingHdrControls)PreviewHdrControl(dialog,index,value);
        }
        return TRUE;
    }
    if(message==WM_HSCROLL && lParam) {
        int index=GetDlgCtrlID(reinterpret_cast<HWND>(lParam))-IDC_HDR_SLIDER_BASE;
        if(index>=0 && index<6) {
            float value=static_cast<float>(SendMessageW(reinterpret_cast<HWND>(lParam),TBM_GETPOS,0,0))/hdrControlRanges[index].scale;
            wchar_t text[32];swprintf_s(text,L"%.3f",value);SetDlgItemTextW(dialog,IDC_HDR_VALUE_BASE+index,text);
        }
        return TRUE;
    }
    if(message==WM_COMMAND && LOWORD(wParam)==IDC_HDR_RESET) {
        g_plugin.m_hdr.settings=HdrSettings{};PopulateHdrCalibration(dialog,g_plugin.m_hdr.settings);
        g_plugin.SaveHdrSettings();return TRUE;
    }
    if(message==WM_COMMAND && LOWORD(wParam)==IDC_HDR_APPLY) {
        float values[6];
        for(int i=0;i<6;++i) {
            if(!ReadHdrControl(dialog,i,values[i])) {
                MessageBoxW(dialog,L"Enter a finite number within the indicated range. Reference white accepts 0 to 1000 nits; display peak accepts 0 to 10000 nits.",L"HDR calibration",MB_OK|MB_ICONINFORMATION);
                SetFocus(GetDlgItem(dialog,IDC_HDR_VALUE_BASE+i));return TRUE;
            }
        }
        if(values[0]>0 && values[1]>0 && values[1]<values[0]) {
            MessageBoxW(dialog,L"Display peak must be at least the reference-white brightness.",L"HDR calibration",MB_OK|MB_ICONINFORMATION);return TRUE;
        }
        HdrSettings next;next.paperWhite=values[0];next.peak=values[1];next.highlights=values[2];next.compression=values[3];next.titleBrightness=values[4];next.lyricsBrightness=values[5];
        g_plugin.m_hdr.settings=next;g_plugin.SaveHdrSettings();return TRUE;
    }
    if(message==WM_CLOSE || (message==WM_COMMAND && LOWORD(wParam)==IDCANCEL)) {g_plugin.SaveHdrSettings();DestroyWindow(dialog);return TRUE;}
    if(message==WM_NCDESTROY && hdrCalibrationWindow==dialog)hdrCalibrationWindow=nullptr;
    return FALSE;
}
static void ShowHdrCalibration() {
    INITCOMMONCONTROLSEX controls={sizeof(controls),ICC_BAR_CLASSES};
    if(!InitCommonControlsEx(&controls))return;
    if(!hdrCalibrationWindow)hdrCalibrationWindow=CreateDialogParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_HDR_CALIBRATION),nullptr,HdrCalibrationProc,0);
    if(hdrCalibrationWindow) {
        ShowWindow(hdrCalibrationWindow,SW_SHOWNORMAL);
        SetWindowPos(hdrCalibrationWindow,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);
        SetForegroundWindow(hdrCalibrationWindow);SetActiveWindow(hdrCalibrationWindow);
        SetFocus(GetDlgItem(hdrCalibrationWindow,IDC_HDR_VALUE_BASE));
    }
}

bool HandleWebcamOpacityDialogMessage(MSG* message)
{
    return (hdrCalibrationWindow && IsDialogMessageW(hdrCalibrationWindow,message)) ||
        (webcamOpacityWindow && IsDialogMessageW(webcamOpacityWindow, message));
}

void CloseWebcamOpacityDialog()
{
    if (webcamOpacityWindow) DestroyWindow(webcamOpacityWindow);
    if (hdrCalibrationWindow) DestroyWindow(hdrCalibrationWindow);
}

static void ShowWebcamOpacityDialog()
{
    if (!webcamOpacityWindow)
    {
        INITCOMMONCONTROLSEX controls = { sizeof(controls), ICC_BAR_CLASSES };
        if (!InitCommonControlsEx(&controls)) return;
        const float opacity[] = { g_plugin.m_fWebcamDeepOpacity,
            g_plugin.m_fWebcamBurnOpacity, g_plugin.m_fWebcamTopOpacity };
        webcamOpacityWindow = CreateDialogParamW(GetModuleHandleW(nullptr),
            MAKEINTRESOURCEW(IDD_WEBCAM_OPACITY), nullptr, WebcamOpacityDialogProc,
            reinterpret_cast<LPARAM>(opacity));
    }
    if (webcamOpacityWindow)
    {
        ShowWindow(webcamOpacityWindow, SW_SHOWNORMAL);
        // Raise within the normal window band; never enable WS_EX_TOPMOST.
        SetWindowPos(webcamOpacityWindow, HWND_TOP, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(webcamOpacityWindow);
        SetActiveWindow(webcamOpacityWindow);
        SetFocus(GetDlgItem(webcamOpacityWindow, IDC_WEBCAM_DEEP_SLIDER));
    }
}

static void ShowTrayContextMenu(const ContextMenuRequest& request)
{
    const HWND hwnd = request.hwnd;
    const bool visualWindowMenu = request.visualWindowMenu;
    const auto desktopMonitors = CPlugin::ListDesktopMonitors();
    // These dynamic IDs follow the webcam and custom transition entries.
    UINT desktopMonitorBase = 0;
	HMENU menu = CreatePopupMenu();
	HMENU sensitivityMenu = CreatePopupMenu();
	HMENU fpsMenu = CreatePopupMenu();
    HMENU transitionTypeMenu = CreatePopupMenu();
	HMENU transitionMenu = CreatePopupMenu();
	HMENU hardcutMenu = CreatePopupMenu();
	if (!menu || !sensitivityMenu || !fpsMenu || !transitionTypeMenu || !transitionMenu || !hardcutMenu)
	{
		if (menu) DestroyMenu(menu);
		if (sensitivityMenu) DestroyMenu(sensitivityMenu);
		if (fpsMenu) DestroyMenu(fpsMenu);
        if (transitionTypeMenu) DestroyMenu(transitionTypeMenu);
		if (transitionMenu) DestroyMenu(transitionMenu);
		if (hardcutMenu) DestroyMenu(hardcutMenu);
		return;
	}

	const bool desktopMode = g_plugin.m_bDesktopMode;
	if (renderWindowHidden || desktopMode)
	{
		const wchar_t* showText = renderWindowHidden
			? L"Show visual window"
			: L"Switch to normal visual window";
		AppendMenuW(menu, MF_STRING, TRAY_MENU_SHOW_WINDOW, showText);
	}
	if (visualWindowMenu || desktopMode || renderWindowHidden)
	{
		AppendMenuW(menu, MF_STRING | (fullscreen ? MF_CHECKED : MF_UNCHECKED),
			TRAY_MENU_FULLSCREEN, L"Full-screen mode");
		AppendMenuW(menu, MF_STRING | (stretch ? MF_CHECKED : MF_UNCHECKED),
			TRAY_MENU_MONITOR_STRETCH, L"Monitor stretch mode");
	}
	if (visualWindowMenu)
	{
		UINT borderlessFlags = MF_STRING | (borderless ? MF_CHECKED : MF_UNCHECKED);
		if (fullscreen || stretch || desktopMode)
			borderlessFlags |= MF_GRAYED;
		AppendMenuW(menu, borderlessFlags, TRAY_MENU_BORDERLESS, L"Borderless mode");
		AppendMenuW(menu, MF_STRING, TRAY_MENU_HIDE_WINDOW, L"Hide visual window");
	}
	AppendMenuW(menu, MF_STRING | (desktopMode ? MF_CHECKED : MF_UNCHECKED),
		TRAY_MENU_DESKTOP_MODE, L"Desktop mode");
	const int desktopMonitorPosition = GetMenuItemCount(menu);
	if (visualWindowMenu)
	{
		AppendMenuW(menu, MF_STRING | (g_plugin.m_bAlwaysOnTop ? MF_CHECKED : MF_UNCHECKED),
			TRAY_MENU_ALWAYS_ON_TOP, L"Always on top");
		AppendMenuW(menu, MF_STRING | (g_plugin.TranspaMode ? MF_CHECKED : MF_UNCHECKED),
			TRAY_MENU_TRANSPARENCY, L"Transparency mode");
	}
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    std::vector<BeatDropWebcam::Device> cameras;
    const HRESULT cameraStatus = BeatDropWebcam::ListDevices(cameras);
    HMENU cameraMenu = CreatePopupMenu();
    HMENU webcamModeMenu = CreatePopupMenu();
    if (!cameraMenu || !webcamModeMenu)
    {
        if (cameraMenu) DestroyMenu(cameraMenu);
        if (webcamModeMenu) DestroyMenu(webcamModeMenu);
        DestroyMenu(menu);
        DestroyMenu(sensitivityMenu);
        DestroyMenu(fpsMenu);
        DestroyMenu(transitionTypeMenu);
        DestroyMenu(transitionMenu);
        DestroyMenu(hardcutMenu);
        return;
    }
    if (FAILED(cameraStatus) || cameras.empty())
        AppendMenuW(cameraMenu, MF_STRING | MF_GRAYED, 0,
            FAILED(cameraStatus) ? L"Unable to list cameras" : L"No cameras found");
    for (size_t i = 0; i < cameras.size(); ++i)
    {
        const bool selected = request.selectedCamera.empty()
            ? request.cameraSelection % cameras.size() == i : request.selectedCamera == cameras[i].id;
        // Escape ampersands so the complete device name is shown literally.
        std::wstring label;
        for (wchar_t ch : cameras[i].name) { label += ch; if (ch == L'&') label += ch; }
        AppendMenuW(cameraMenu, MF_STRING | (selected ? MF_CHECKED : 0),
            TRAY_MENU_WEBCAM_DEVICE_BASE + i, label.c_str());
    }
    const wchar_t* webcamModes[] = { L"Disabled", L"Deep (no burn)", L"Deep (with burn)", L"Top" };
    const int modeOrder[] = { BeatDropWebcam::Deep, BeatDropWebcam::DeepBurn, BeatDropWebcam::Top, BeatDropWebcam::Off };
    for (int mode : modeOrder)
        AppendMenuW(webcamModeMenu, MF_STRING | (request.webcamMode == mode ? MF_CHECKED : 0),
            TRAY_MENU_WEBCAM_MODE_BASE + mode, webcamModes[mode]);
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(cameraMenu), L"Webcam/camera devices");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(webcamModeMenu), L"Webcam modes (layers)");
    AppendMenuW(menu, MF_STRING, TRAY_MENU_WEBCAM_OPACITIES, L"Webcam mode opacities...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

	AppendMenuW(menu, MF_STRING | (g_plugin.m_bEnableLyrics ? MF_CHECKED : MF_UNCHECKED),
		TRAY_MENU_ENABLE_LYRICS, L"Enable lyrics");
	AppendMenuW(menu, MF_STRING, TRAY_MENU_OPEN_LYRICS_EDITOR,
		L"Open lyrics editor");
    AppendMenuW(menu, MF_STRING | (request.hdrActive ? MF_CHECKED : MF_UNCHECKED),
        TRAY_MENU_HDR, L"HDR output");
    AppendMenuW(menu, MF_STRING, TRAY_MENU_HDR_CALIBRATION, L"HDR calibration...");
	AppendMenuW(menu, MF_STRING | (g_plugin.bSpoutOut ? MF_CHECKED : MF_UNCHECKED),
		TRAY_MENU_SPOUT, L"Spout output");
    AppendMenuW(menu, MF_STRING | (request.discordPresenceEnabled ? MF_CHECKED : MF_UNCHECKED),
        TRAY_MENU_DISCORD_PRESENCE, L"Discord Rich Presence");

	for (int value = 0; value <= 25; ++value)
	{
		wchar_t text[32];
		swprintf_s(text, L"%d", value);
		AppendMenuW(sensitivityMenu,
			MF_STRING | (static_cast<int>(g_plugin.m_nAudioSensitivity + 0.5f) == value ? MF_CHECKED : MF_UNCHECKED),
			TRAY_MENU_AUDIO_SENSITIVITY_BASE + value, text);
	}
	AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sensitivityMenu), L"Audio sensitivity");

	const int fpsValues[] = { 0, 15, 24, 30, 50, 60, 90, 120, 144, 180, 200, 240, 360 };
	for (int value : fpsValues)
	{
		wchar_t text[32];
		swprintf_s(text, value == 0 ? L"Unlimited (0)" : L"%d FPS", value);
		AppendMenuW(fpsMenu,
			MF_STRING | (g_plugin.GetMaxFPS() == value ? MF_CHECKED : MF_UNCHECKED),
			TRAY_MENU_FPS_BASE + value, text);
	}
	AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(fpsMenu), L"FPS limit");

    const wchar_t* transitionModeNames[] = { L"Normal", L"Custom", L"Hybrid" };
    for (UINT i = 0; i < _countof(transitionModeNames); ++i)
    {
        AppendMenuW(transitionTypeMenu,
            MF_STRING | (static_cast<UINT>(request.transitionMode) == i ? MF_CHECKED : MF_UNCHECKED),
            TRAY_MENU_TRANSITION_MODE_BASE + i, transitionModeNames[i]);
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(transitionTypeMenu), L"Transition type");

	const wchar_t* transitionNames[] = {
		L"Random", L"Fade", L"Directional Wipe", L"Plasma", L"Radial",
		L"Clock", L"Spiral/Snail", L"Rhombus/Diamond", L"Nuclear Clock",
		L"Square/Diamond", L"Checkerboard Wipe", L"Curtain", L"Bubble",
		L"Kaleidoscope", L"Moebius Strip", L"Star", L"Disco Floor",
		L"Fire/Flame", L"Whirlpool Drain", L"Julia Fractal"
	};
    const UINT customTransitionBase = TRAY_MENU_WEBCAM_DEVICE_BASE + static_cast<UINT>(cameras.size());
    desktopMonitorBase = customTransitionBase + static_cast<UINT>(request.customTransitions.size());
    if (HMENU desktopMonitorMenu = CreatePopupMenu())
    {
        using Mode = CPlugin::DesktopMonitorMode;
        const auto mode = request.desktopMonitorMode;
        AppendMenuW(desktopMonitorMenu, MF_STRING | (mode == Mode::Primary ? MF_CHECKED : MF_UNCHECKED),
            TRAY_MENU_DESKTOP_PRIMARY, L"Primary monitor");
        AppendMenuW(desktopMonitorMenu, MF_STRING | (mode == Mode::Stretch ? MF_CHECKED : MF_UNCHECKED),
            TRAY_MENU_DESKTOP_STRETCH, L"Stretch across monitors");
        if (HMENU choose = CreatePopupMenu())
        {
            bool selectedAvailable = false;
            for (size_t i = 0; i < desktopMonitors.size(); ++i)
            {
                const auto& monitor = desktopMonitors[i];
                const bool selected = mode == Mode::Selected &&
                    _wcsicmp(monitor.id.c_str(), request.desktopMonitorId.c_str()) == 0;
                selectedAvailable |= selected;
                const auto label = monitor.primary ? monitor.label + L" - Primary" : monitor.label;
                AppendMenuW(choose, MF_STRING | (selected ? MF_CHECKED : MF_UNCHECKED),
                    desktopMonitorBase + i, label.c_str());
            }
            if (mode == Mode::Selected && !selectedAvailable)
                AppendMenuW(choose, MF_STRING | MF_GRAYED | MF_CHECKED, 0,
                    L"Selected monitor unavailable (using primary)");
            else if (desktopMonitors.empty())
                AppendMenuW(choose, MF_STRING | MF_GRAYED, 0, L"No monitors available");

            if (!AppendMenuW(desktopMonitorMenu, MF_POPUP | (mode == Mode::Selected ? MF_CHECKED : MF_UNCHECKED),
                reinterpret_cast<UINT_PTR>(choose), L"Choose monitor"))
                DestroyMenu(choose);
        }
        if (!InsertMenuW(menu, desktopMonitorPosition, MF_BYPOSITION | MF_POPUP,
            reinterpret_cast<UINT_PTR>(desktopMonitorMenu), L"Desktop mode monitor"))
            DestroyMenu(desktopMonitorMenu);
    }
    const bool includeBuiltIns = request.transitionMode != CPlugin::TransitionMode::Custom;
    const UINT builtInCount = includeBuiltIns ? _countof(transitionNames) : 1;
    for (UINT i = 0; i < builtInCount; ++i)
    {
        AppendMenuW(transitionMenu,
            MF_STRING | (request.transitionPattern == static_cast<int>(i) - 1 ? MF_CHECKED : MF_UNCHECKED),
            TRAY_MENU_TRANSITION_BASE + i, transitionNames[i]);
    }
    if (!request.customTransitions.empty())
    {
        AppendMenuW(transitionMenu, MF_SEPARATOR, 0, nullptr);
        for (size_t i = 0; i < request.customTransitions.size(); ++i)
        {
            const auto& transition = request.customTransitions[i];
            std::wstring label;
            for (wchar_t ch : transition.label) { label += ch; if (ch == L'&') label += ch; }
            AppendMenuW(transitionMenu, MF_STRING | (transition.selected ? MF_CHECKED : MF_UNCHECKED),
                customTransitionBase + i, label.c_str());
        }
    }
    else if (!includeBuiltIns)
    {
        AppendMenuW(transitionMenu, MF_STRING | MF_GRAYED, 0, L"No custom transitions found");
    }
	AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(transitionMenu), L"Transition pattern");

	const wchar_t* hardcutNames[] = {
		L"OFF", L"Normal", L"Bass Blend", L"Bass", L"Middle", L"Treble",
		L"Bass Fast Blend", L"Treble Fast Blend", L"Bass Blend and Hardcut Treble",
		L"Rhythmic Hardcut", L"2 beats", L"4 beats", L"Kinetronix (Vizikord)"
	};
	for (int mode = 0; mode <= 12; ++mode)
	{
		AppendMenuW(hardcutMenu,
			MF_STRING | (HardcutMode == mode ? MF_CHECKED : MF_UNCHECKED),
			TRAY_MENU_HARDCUT_BASE + mode, hardcutNames[mode]);
	}
	AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(hardcutMenu), L"Hardcut mode");

	AppendMenuW(menu, MF_STRING | (g_plugin.m_bPresetLockedByUser ? MF_CHECKED : MF_UNCHECKED),
		TRAY_MENU_LOCK_PRESET, L"Lock current preset");
	AppendMenuW(menu, MF_STRING | (g_plugin.m_bAutoLockPresetWhenNoMusic ? MF_CHECKED : MF_UNCHECKED),
		TRAY_MENU_AUTO_LOCK_SILENCE, L"Auto lock preset when no music/silence");
	AppendMenuW(menu, MF_STRING | (g_plugin.m_bFilterProfanityOnPresetNames.load(std::memory_order_relaxed)
		? MF_CHECKED : MF_UNCHECKED),
		TRAY_MENU_FILTER_PRESET_PROFANITY, L"Filter profanity in preset names");
	AppendMenuW(menu, MF_STRING | (!g_plugin.m_bSequentialPresetOrder ? MF_CHECKED : MF_UNCHECKED),
		TRAY_MENU_ORDER, L"Random preset order");
	AppendMenuW(menu, MF_STRING, TRAY_MENU_NEXT_PRESET, L"Next preset");
	AppendMenuW(menu, MF_STRING, TRAY_MENU_NEXT_PRESET_SOFTCUT, L"Next preset (Softcut)");
	AppendMenuW(menu, MF_STRING, TRAY_MENU_PREVIOUS_PRESET, L"Previous preset");
	AppendMenuW(menu, MF_STRING, TRAY_MENU_RELOAD_PRESET, L"Reload preset");
	AppendMenuW(menu, MF_STRING, TRAY_MENU_RESET_TIME, L"Reset time variable");
	AppendMenuW(menu, MF_STRING | (g_plugin.m_bFreezeBeatDetection ? MF_CHECKED : MF_UNCHECKED),
		TRAY_MENU_FREEZE_BEAT, L"Freeze beat detection");
    const UINT audioBase = desktopMonitorBase + static_cast<UINT>(desktopMonitors.size());
    const auto sources = ListAudioSources();
    const auto selectedAudio = CurrentAudioSource();
    if (HMENU audioMenu = CreatePopupMenu()) {
        bool found = false;
        for (size_t i = 0; i < sources.size(); ++i) {
            const auto& item = sources[i];
            if (i == 2 || (i > 2 && item.source.microphone != sources[i-1].source.microphone))
                AppendMenuW(audioMenu, MF_SEPARATOR, 0, nullptr);
            const bool checked = selectedAudio.microphone == item.source.microphone && selectedAudio.id == item.source.id;
            found |= checked;
            AppendMenuW(audioMenu, MF_STRING | (checked ? MF_CHECKED : 0), audioBase + i, item.label.c_str());
        }
        if (!found)
            AppendMenuW(audioMenu, MF_GRAYED | MF_CHECKED, 0, selectedAudio.microphone
                ? L"[IN] Saved device unavailable (default microphone)"
                : L"[OUT] Saved device unavailable (default speaker)");
        if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(audioMenu), L"Audio source"))
            DestroyMenu(audioMenu);
    }
	AppendMenuW(menu, MF_STRING, TRAY_MENU_SCREENSHOT, L"Save screenshot");
	AppendMenuW(menu, MF_STRING, TRAY_MENU_RECORD,
		request.recording ? L"Stop visual recording" : L"Start visual recording");
	AppendMenuW(menu, MF_STRING | (request.recording ? MF_GRAYED : 0),
		TRAY_MENU_EXPORT_SDR, L"Convert a video to SDR MP4...");
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(menu, MF_STRING, TRAY_MENU_PLAY, L"Play");
	AppendMenuW(menu, MF_STRING, TRAY_MENU_PAUSE, L"Pause");
	AppendMenuW(menu, MF_STRING, TRAY_MENU_STOP, L"Stop");
	AppendMenuW(menu, MF_STRING, TRAY_MENU_PREVIOUS_TRACK, L"Previous track");
	AppendMenuW(menu, MF_STRING, TRAY_MENU_NEXT_TRACK, L"Next track");
	AppendMenuW(menu, MF_STRING, TRAY_MENU_SEEK_LEFT, L"Seek left");
	AppendMenuW(menu, MF_STRING, TRAY_MENU_SEEK_RIGHT, L"Seek right");
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, TRAY_MENU_REGISTER_MILK, L"Register .milk files");
    AppendMenuW(menu, MF_STRING, TRAY_MENU_REMOVE_MILK_REGISTRATION, L"Remove .milk registration");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	AppendMenuW(menu, MF_STRING, TRAY_MENU_EXIT, L"Exit");

	POINT point;
	GetCursorPos(&point);
	// TrackPopupMenu must be owned by a window on this menu thread.  Using the
	// renderer window here makes the popup close immediately on some Windows versions.
	HWND menuOwner = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"",
		WS_POPUP, point.x, point.y, 1, 1, NULL, NULL, GetModuleHandle(NULL), NULL);
	if (menuOwner)
	{
		ShowWindow(menuOwner, SW_SHOWNOACTIVATE);
		SetForegroundWindow(menuOwner);
	}
	const UINT command = TrackPopupMenu(menu,
		TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
		point.x, point.y, 0, menuOwner, NULL);

    // Finish the popup owner's activation/teardown before dispatching an
    // action that opens a window on the renderer thread.
    if (menuOwner) DestroyWindow(menuOwner);

    if (command >= TRAY_MENU_WEBCAM_DEVICE_BASE &&
        command - TRAY_MENU_WEBCAM_DEVICE_BASE < cameras.size())
    {
        const auto& id = cameras[command - TRAY_MENU_WEBCAM_DEVICE_BASE].id;
        // Synchronous dispatch keeps this borrowed string alive until it is copied.
        SendMessageW(hwnd, WM_TRAY_MENU_COMMAND, TRAY_MENU_WEBCAM_SELECT, reinterpret_cast<LPARAM>(&id));
    }
    else if (command >= customTransitionBase &&
        command - customTransitionBase < request.customTransitions.size())
    {
        const auto& filename = request.customTransitions[command - customTransitionBase].filename;
        SendMessageW(hwnd, WM_TRAY_MENU_COMMAND, TRAY_MENU_CUSTOM_TRANSITION_SELECT, reinterpret_cast<LPARAM>(&filename));
    }
    else if (command >= desktopMonitorBase && command - desktopMonitorBase < desktopMonitors.size())
    {
        const auto& id = desktopMonitors[command - desktopMonitorBase].id;
        SendMessageW(hwnd, WM_TRAY_MENU_COMMAND, TRAY_MENU_DESKTOP_SELECT, reinterpret_cast<LPARAM>(&id));
    }
    else if (command >= audioBase && command - audioBase < sources.size())
    {
        const auto& source = sources[command - audioBase].source;
        SendMessageW(hwnd, WM_TRAY_MENU_COMMAND, TRAY_MENU_AUDIO_DEVICE, reinterpret_cast<LPARAM>(&source));
    }
    else if (command != 0)
        PostMessageW(hwnd, WM_TRAY_MENU_COMMAND, command, 0);

	DestroyMenu(fpsMenu);
	DestroyMenu(sensitivityMenu);
    DestroyMenu(transitionTypeMenu);
	DestroyMenu(transitionMenu);
	DestroyMenu(hardcutMenu);
	DestroyMenu(menu);
}

static DWORD WINAPI TrayContextMenuThreadProc(void* parameter)
{
	ContextMenuRequest* request = static_cast<ContextMenuRequest*>(parameter);
	ShowTrayContextMenu(*request);
	delete request;
	InterlockedExchange(&trayMenuOpen, 0);
	return 0;
}

static void BeginContextMenu(HWND hwnd, bool visualWindowMenu)
{
	if (InterlockedCompareExchange(&trayMenuOpen, 1, 0) != 0)
		return;

	ContextMenuRequest* request = new ContextMenuRequest{ hwnd, visualWindowMenu,
        g_plugin.m_webcam.GetMode(), g_plugin.m_hdr.Active(), g_plugin.DiscordPresenceEnabled(), Recording::Active(),
        g_plugin.m_webcam.SelectedDevice(),
        g_plugin.m_webcam.CameraSelection(), g_plugin.m_transitionMode, g_plugin.m_nTransitionBlendPattern, {},
        g_plugin.GetDesktopMonitorMode(), g_plugin.GetDesktopMonitorId() };

    // Refresh on the renderer thread and pass only display data to the menu thread.
    if (request->transitionMode != CPlugin::TransitionMode::Normal)
    {
        g_plugin.RefreshCustomTransitions(false);
        if (request->transitionMode == CPlugin::TransitionMode::Custom || !g_plugin.m_customTransitionFile.empty())
            request->transitionPattern = -1;
        for (const auto& entry : g_plugin.m_customTransitions)
        {
            if (entry->failed)
                continue;
            const bool selected = _wcsicmp(entry->filename.c_str(), g_plugin.m_customTransitionFile.c_str()) == 0;
            request->customTransitions.push_back({entry->filename, g_plugin.CustomTransitionLabel(*entry), selected});
            if (selected)
                request->transitionPattern = -2; // The checkmark belongs to a custom item.
        }
    }
	HANDLE thread = CreateThread(NULL, 0, TrayContextMenuThreadProc, request, 0, NULL);
	if (thread)
		CloseHandle(thread);
	else
	{
		delete request;
		InterlockedExchange(&trayMenuOpen, 0);
	}
}

static void BeginTrayContextMenu(HWND hwnd)
{
	BeginContextMenu(hwnd, false);
}

void BeginVisualContextMenu(HWND hwnd)
{
	BeginContextMenu(hwnd, true);
}

static void SendMediaKey(WORD key)
{
	keybd_event(static_cast<BYTE>(key), 0, 0, 0);
	keybd_event(static_cast<BYTE>(key), 0, KEYEVENTF_KEYUP, 0);
}

struct SdrPickerResult {
    std::wstring path;
    bool failed = false;
};

// Only the renderer accesses this future. The picker thread owns its COM
// objects and never calls into the renderer or passes it a modal owner.
static std::future<SdrPickerResult> sdrPicker;

static SdrPickerResult PickSdrInput()
{
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(initialized)) return {{}, true};
    struct ComApartment {
        ~ComApartment() { CoUninitialize(); }
    } apartment;
    BeatDropText::ComPtr<IFileOpenDialog> dialog;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&dialog.p));
    if (SUCCEEDED(hr)) {
        const COMDLG_FILTERSPEC filters[] = {
            {L"BeatDrop HDR recordings", L"*-HDR.mp4"},
            {L"MP4 videos", L"*.mp4"},
        };
        dialog.p->SetFileTypes(ARRAYSIZE(filters), filters);
        dialog.p->SetTitle(L"Choose an HDR video to convert to SDR");
        FILEOPENDIALOGOPTIONS options{};
        if (SUCCEEDED(dialog.p->GetOptions(&options)))
            dialog.p->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);

        wchar_t module[MAX_PATH]{};
        const DWORD length = GetModuleFileNameW(nullptr, module, ARRAYSIZE(module));
        if (length && length < ARRAYSIZE(module)) {
            std::wstring folder(module, length);
            folder.resize(folder.find_last_of(L"\\/") + 1);
            folder += SUBDIR L"recordings";
            BeatDropText::ComPtr<IShellItem> item;
            if (SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(&item.p))))
                dialog.p->SetFolder(item.p);
        }

        hr = dialog.p->Show(nullptr);
        if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
        if (SUCCEEDED(hr)) {
            BeatDropText::ComPtr<IShellItem> chosen;
            hr = dialog.p->GetResult(&chosen.p);
            if (SUCCEEDED(hr)) {
                PWSTR path = nullptr;
                hr = chosen.p->GetDisplayName(SIGDN_FILESYSPATH, &path);
                if (SUCCEEDED(hr)) {
                    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> file(path, CoTaskMemFree);
                    return {file.get(), false};
                }
            }
        }
    }
    return {{}, true};
}

static void PollSdrPicker()
{
    if (!sdrPicker.valid() || sdrPicker.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    try {
        auto result = sdrPicker.get();
        if (result.failed) {
            g_plugin.AddErrorNotif(L"Could not open a video for SDR conversion.");
        } else if (!result.path.empty()) {
            std::wstring message;
            if (Recording::ExportSdr(result.path, message)) g_plugin.AddNotif(message.data());
            else g_plugin.AddErrorNotif(message.data());
        }
    } catch (...) {
        g_plugin.AddErrorNotif(L"Could not open a video for SDR conversion.");
    }
}

static void ExecuteTrayMenuCommand(HWND hwnd, UINT command, LPARAM value)
{
    if (command == TRAY_MENU_HDR_CALIBRATION) { ShowHdrCalibration(); return; }
    if (command == TRAY_MENU_HDR)
    {
        g_plugin.ToggleHdr(false);
        return;
    }

    if (command == TRAY_MENU_WEBCAM_OPACITIES)
    {
        ShowWebcamOpacityDialog();
        return;
    }
    if (command >= TRAY_MENU_WEBCAM_SET_OPACITY_BASE && command < TRAY_MENU_WEBCAM_SET_OPACITY_BASE + 3)
    {
        float* opacities[] = { &g_plugin.m_fWebcamDeepOpacity, &g_plugin.m_fWebcamBurnOpacity, &g_plugin.m_fWebcamTopOpacity };
        if (value >= 0 && value <= WebcamOpacityResolution)
            *opacities[command - TRAY_MENU_WEBCAM_SET_OPACITY_BASE] = value / static_cast<float>(WebcamOpacityResolution);
        return; // Keep keyboard focus in the slider dialog during live preview.
    }
    if (command == TRAY_MENU_WEBCAM_SELECT && value)
    {
        const auto* id = reinterpret_cast<const std::wstring*>(value);
        g_plugin.m_webcam.SelectCamera(*id, false);
        return;
    }
    if (command >= TRAY_MENU_WEBCAM_MODE_BASE && command <= TRAY_MENU_WEBCAM_MODE_BASE + BeatDropWebcam::Top)
    {
        g_plugin.SetWebcamMode(static_cast<BeatDropWebcam::Mode>(command - TRAY_MENU_WEBCAM_MODE_BASE), false);
        return;
    }
	HWND rendererWindow = hwnd;

	if (command == TRAY_MENU_SHOW_WINDOW)
	{
		if (renderWindowHidden)
		{
			ShowWindow(rendererWindow, SW_SHOW);
			RestoreRenderWindowIcon(rendererWindow);
			UpdateTrayIconForShownWindow();
		}
		else if (g_plugin.m_bDesktopMode)
		{
			g_plugin.m_mouseDown = 0;
			g_plugin.ToggleDesktopMode(rendererWindow);
		}
	}
	else if (command == TRAY_MENU_ENABLE_LYRICS)
		g_plugin.ToggleLyrics(false);
	else if (command == TRAY_MENU_OPEN_LYRICS_EDITOR)
		g_plugin.OpenLyricsEditor(rendererWindow);
	else if (command == TRAY_MENU_SPOUT)
		ToggleTraySpout();
	else if (command == TRAY_MENU_DISCORD_PRESENCE)
		g_plugin.ToggleDiscordPresence(false);
	else if (command >= TRAY_MENU_AUDIO_SENSITIVITY_BASE && command < TRAY_MENU_AUDIO_SENSITIVITY_BASE + 26)
	{
		g_plugin.m_nAudioSensitivity = static_cast<float>(command - TRAY_MENU_AUDIO_SENSITIVITY_BASE);
		g_fAudioSensitivity = g_plugin.m_nAudioSensitivity;
	}
	else if (command >= TRAY_MENU_FPS_BASE && command <= TRAY_MENU_FPS_BASE + 360)
		g_plugin.SetMaxFPS(command - TRAY_MENU_FPS_BASE);
    else if (command >= TRAY_MENU_TRANSITION_MODE_BASE && command < TRAY_MENU_TRANSITION_MODE_BASE + 3)
    {
        g_plugin.m_transitionMode = static_cast<CPlugin::TransitionMode>(command - TRAY_MENU_TRANSITION_MODE_BASE);
        g_plugin.m_transitionCatalogScanned = false;
    }
    else if (command == TRAY_MENU_CUSTOM_TRANSITION_SELECT && value)
    {
        if (g_plugin.m_transitionMode != CPlugin::TransitionMode::Normal)
            g_plugin.m_customTransitionFile = *reinterpret_cast<const std::wstring*>(value);
    }
    else if (command >= TRAY_MENU_TRANSITION_BASE && command < TRAY_MENU_TRANSITION_MODE_BASE)
    {
        const int pattern = static_cast<int>(command - TRAY_MENU_TRANSITION_BASE) - 1;
        if (g_plugin.m_transitionMode != CPlugin::TransitionMode::Custom)
            g_plugin.m_nTransitionBlendPattern = pattern;
        if (g_plugin.m_transitionMode == CPlugin::TransitionMode::Hybrid ||
            (g_plugin.m_transitionMode == CPlugin::TransitionMode::Custom && pattern == -1))
            g_plugin.m_customTransitionFile.clear();
    }
	else if (command >= TRAY_MENU_HARDCUT_BASE && command <= TRAY_MENU_HARDCUT_BASE + 12)
		g_plugin.SetHardcutMode(static_cast<int>(command - TRAY_MENU_HARDCUT_BASE));
	else if (command == TRAY_MENU_LOCK_PRESET)
	{
		g_plugin.m_bPresetLockedByUser = !g_plugin.m_bPresetLockedByUser;
	}
	else if (command == TRAY_MENU_AUTO_LOCK_SILENCE)
		g_plugin.ToggleAutoLockPresetWhenNoMusic(false);
	else if (command == TRAY_MENU_FILTER_PRESET_PROFANITY)
		g_plugin.TogglePresetProfanityFilter(false);
	else if (command == TRAY_MENU_ORDER)
	{
		g_plugin.m_bSequentialPresetOrder = !g_plugin.m_bSequentialPresetOrder;

		// erase all history, too:
		g_plugin.m_presetHistory[0] = g_plugin.m_szCurrentPresetFile;
		g_plugin.m_presetHistoryPos = 0;
		g_plugin.m_presetHistoryFwdFence = 1;
		g_plugin.m_presetHistoryBackFence = 0;
	}
	else if (command == TRAY_MENU_NEXT_PRESET)
		g_plugin.NextPreset(0.0f);
	else if (command == TRAY_MENU_NEXT_PRESET_SOFTCUT)
		g_plugin.NextPreset(g_plugin.m_fBlendTimeUser);
	else if (command == TRAY_MENU_PREVIOUS_PRESET)
		g_plugin.PrevPreset(0.0f);
	else if (command == TRAY_MENU_RELOAD_PRESET)
		g_plugin.LoadPreset(g_plugin.m_szCurrentPresetFile, 0.0f);
	else if (command == TRAY_MENU_RESET_TIME)
		g_plugin.ResetTimeVariable();
	else if (command == TRAY_MENU_FREEZE_BEAT)
		g_plugin.ToggleBeatDetectionFreeze(false);
    else if (command == TRAY_MENU_AUDIO_DEVICE && value)
    {
        if (!SelectAudioSource(*reinterpret_cast<const AudioSource*>(value), g_plugin.GetConfigIniFile()))
            g_plugin.AddErrorNotif(L"Could not save the audio source to beatdrop.ini.");
    }
    else if (command == TRAY_MENU_EXPORT_SDR)
    {
        if (sdrPicker.valid()) return;
        try {
            std::packaged_task<SdrPickerResult()> task(PickSdrInput);
            auto result = task.get_future();
            std::thread picker(std::move(task));
            picker.detach();
            sdrPicker = std::move(result);
        } catch (...) {
            g_plugin.AddErrorNotif(L"Could not start the video picker.");
        }
    }
	else if (command == TRAY_MENU_RECORD)
		g_plugin.ToggleRecording();
	else if (command == TRAY_MENU_SCREENSHOT)
		g_plugin.CaptureScreenshot();
	else if (command == TRAY_MENU_PLAY || command == TRAY_MENU_PAUSE)
		SendMediaKey(VK_MEDIA_PLAY_PAUSE);
	else if (command == TRAY_MENU_STOP)
		SendMediaKey(VK_MEDIA_STOP);
	else if (command == TRAY_MENU_PREVIOUS_TRACK)
		SendMediaKey(VK_MEDIA_PREV_TRACK);
	else if (command == TRAY_MENU_NEXT_TRACK)
		SendMediaKey(VK_MEDIA_NEXT_TRACK);
	else if (command == TRAY_MENU_SEEK_LEFT)
		SendNotifyMessage(HWND_BROADCAST, WM_APPCOMMAND, 0, MAKELPARAM(0, APPCOMMAND_MEDIA_REWIND));
	else if (command == TRAY_MENU_SEEK_RIGHT)
		SendNotifyMessage(HWND_BROADCAST, WM_APPCOMMAND, 0, MAKELPARAM(0, APPCOMMAND_MEDIA_FAST_FORWARD));
	else if (command == TRAY_MENU_FULLSCREEN || command == TRAY_MENU_MONITOR_STRETCH)
	{
		RevealHiddenRenderWindow(rendererWindow);
		if (IsIconic(rendererWindow))
			ShowWindow(rendererWindow, SW_RESTORE);
		if (command == TRAY_MENU_FULLSCREEN)
			ToggleFullScreen(rendererWindow);
		else
			ToggleStretch(rendererWindow);
	}
	else if (command == TRAY_MENU_BORDERLESS)
	{
		if (!fullscreen && !stretch)
			ToggleBorderlessWindow(rendererWindow);
	}
	else if (command == TRAY_MENU_HIDE_WINDOW)
	{
		ShowWindow(rendererWindow, SW_HIDE);
		UpdateTrayIconForHiddenWindow();
	}
	else if (command == TRAY_MENU_DESKTOP_MODE)
		HandleShiftW(rendererWindow);
	else if (command == TRAY_MENU_DESKTOP_PRIMARY)
		g_plugin.SetDesktopMonitor(rendererWindow, CPlugin::DesktopMonitorMode::Primary);
	else if (command == TRAY_MENU_DESKTOP_STRETCH)
		g_plugin.SetDesktopMonitor(rendererWindow, CPlugin::DesktopMonitorMode::Stretch);
	else if (command == TRAY_MENU_DESKTOP_SELECT && value != 0)
		g_plugin.SetDesktopMonitor(rendererWindow, CPlugin::DesktopMonitorMode::Selected,
			*reinterpret_cast<const std::wstring*>(value));
	else if (command == TRAY_MENU_ALWAYS_ON_TOP)
	{
		g_plugin.m_bAlwaysOnTop = !g_plugin.m_bAlwaysOnTop;
		g_plugin.ToggleAlwaysOnTop(rendererWindow);
	}
	else if (command == TRAY_MENU_TRANSPARENCY)
	{
		if (!g_plugin.m_bDesktopMode)
		{
			g_plugin.TranspaMode = !g_plugin.TranspaMode;
			ToggleTransparency(rendererWindow);
		}
	}
    else if (command == TRAY_MENU_REGISTER_MILK || command == TRAY_MENU_REMOVE_MILK_REGISTRATION)
    {
        const bool enable = command == TRAY_MENU_REGISTER_MILK;
        MilkRegistrationChange change;
        const LSTATUS result = SetMilkFileRegistration(enable, change);
        if (result == ERROR_SUCCESS)
        {
            switch (change)
            {
            case MilkRegistrationChange::Added:
                g_plugin.AddNotif(L"Added Open with BeatDrop for .milk files in Explorer.");
                break;
            case MilkRegistrationChange::Updated:
                g_plugin.AddNotif(L"Updated the .milk registration to use this copy of BeatDrop.");
                break;
            case MilkRegistrationChange::Removed:
                g_plugin.AddNotif(L"BeatDrop's .milk registration was removed.");
                break;
            case MilkRegistrationChange::Unchanged:
                g_plugin.AddNotif(enable ? L"This copy of BeatDrop is already registered for .milk files."
                                         : L"BeatDrop's .milk registration is already removed.");
                break;
            }
        }
        else
        {
            wchar_t message[128];
            swprintf_s(message, L"Could not %ls the .milk registration (Windows error %ld).",
                       enable ? L"add" : L"remove", result);
            g_plugin.AddErrorNotif(message);
        }
    }
	else if (command == TRAY_MENU_EXIT)
		PostMessage(hwnd, WM_CLOSE, 0, 0);

	// The popup has its own temporary owner window. Restore keyboard focus to
	// the renderer after actions that leave it as a normal interactive window.
	if (command != TRAY_MENU_EXIT && !g_plugin.m_bDesktopMode && IsWindowVisible(rendererWindow))
	{
		SetForegroundWindow(rendererWindow);
		SetFocus(rendererWindow);
	}
}

void InitializeTrayIcon(HWND hWnd)
{
	if (trayIconOwnerHwnd)
	{
		NOTIFYICONDATA oldNid = nid;
		oldNid.hWnd = trayIconOwnerHwnd;
		Shell_NotifyIcon(NIM_DELETE, &oldNid);
		trayIconOwnerHwnd = NULL;
	}
	g_hWnd = hWnd;
	trayIconRegistered = false;

	nid.cbSize = sizeof(NOTIFYICONDATA);
	nid.hWnd = hWnd;
	nid.uID = 1;
	nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
	nid.uCallbackMessage = WM_USER + 1; // Custom message for tray events
	nid.hIcon = LoadIcon(GetModuleHandle(NULL), MAKEINTRESOURCE(IDI_PLUGIN_ICON)); // Use your app icon

	// A recovered render window has a new HWND. Re-register the tray icon
	// immediately so Desktop Mode keeps its notification-area entry.
	if (g_plugin.m_bDesktopMode)
		UpdateTrayIconForDesktopMode();
	else if (renderWindowHidden)
		UpdateTrayIconForHiddenWindow();
}

// Function to update tray icon when window is hidden
void UpdateTrayIconForHiddenWindow()
{
	lstrcpy(nid.szTip, TEXT("BeatDrop Music Visualizer - Render window hidden\nLeft click to show. Right click for options."));
	EnsureTrayIconRegistered();
	renderWindowHidden = true;
}

// Function to update tray icon when window is shown
void UpdateTrayIconForShownWindow()
{
	NOTIFYICONDATA iconToDelete = nid;
	if (trayIconOwnerHwnd)
		iconToDelete.hWnd = trayIconOwnerHwnd;
	Shell_NotifyIcon(NIM_DELETE, &iconToDelete);
	trayIconOwnerHwnd = NULL;
	trayIconRegistered = false;
	renderWindowHidden = false;
}

void UpdateTrayIconForDesktopMode()
{
	renderWindowHidden = false;
	lstrcpy(nid.szTip, TEXT("BeatDrop Music Visualizer - Desktop Mode ON\nLeft click to restore. Right click for options."));
	EnsureTrayIconRegistered();
}

// Function to remove tray icon (call this when closing)
void RemoveTrayIcon()
{
	NOTIFYICONDATA iconToDelete = nid;
	if (trayIconOwnerHwnd)
		iconToDelete.hWnd = trayIconOwnerHwnd;
	Shell_NotifyIcon(NIM_DELETE, &iconToDelete);
	trayIconOwnerHwnd = NULL;
	trayIconRegistered = false;
}

// STATE VALUES & VERTEX FORMATS FOR HELP SCREEN TEXTURE:
#define TEXT_SURFACE_NOT_READY  0
#define TEXT_SURFACE_REQUESTED  1
#define TEXT_SURFACE_READY      2
#define TEXT_SURFACE_ERROR      3
typedef struct _HELPVERTEX
{
	float x, y;      // screen position
	float z;         // Z-buffer depth
	DWORD Diffuse;   // diffuse color. also acts as filler; aligns struct to 16 bytes (good for random access/indexed prims)
	float tu, tv;    // texture coordinates for texture #0
} HELPVERTEX, *LPHELPVERTEX;
#define HELP_VERTEX_FORMAT (D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1)
typedef struct _SIMPLEVERTEX
{
	float x, y;      // screen position
	float z;         // Z-buffer depth
	DWORD Diffuse;   // diffuse color. also acts as filler; aligns struct to 16 bytes (good for random access/indexed prims)
} SIMPLEVERTEX, *LPSIMPLEVERTEX;
#define SIMPLE_VERTEX_FORMAT (D3DFVF_XYZ | D3DFVF_DIFFUSE)


// resides in vms_desktop.dll/lib:
//void getItemData(int x);

// LJ DEBUG
static int bdn = 0;
static BOOL CALLBACK GetWindowNames(HWND h, LPARAM l)
{
	char search_window_name[MAX_PATH];

	if (h == NULL) {
		printf("GetWindowNames - null handle\n");
		return FALSE;
	}

	if (IsWindow(h) && IsWindowVisible(h)) {
		GetWindowTextA(h, search_window_name, MAX_PATH);
		if (search_window_name[0]) {
			// printf("GetWindowNames - %s (%x)\n", search_window_name, h);
			// Does the search window name contain "BeatDrop Music Visualizer" ?
			if (strstr(search_window_name, "BeatDrop Music Visualizer") != NULL) {
				// printf("Found beatdrop (%d)\n", bdn);
				bdn++;
			}
		}
	}
	return TRUE;
}



CPluginShell::CPluginShell()
{
	// this should remain empty!
}

CPluginShell::~CPluginShell()
{
	// this should remain empty!
}

int       CPluginShell::GetFrame()
{
	return m_frame;
};
float     CPluginShell::GetTime()
{
	return m_time;
};
float     CPluginShell::GetFps()
{
	return m_fps;
};
HWND      CPluginShell::GetPluginWindow()
{
	if (m_lpDX) return m_lpDX->GetHwnd();       else return NULL;
};
int       CPluginShell::GetWidth()
{
	if (m_lpDX) return m_lpDX->m_client_width;  else return 0;
};
int       CPluginShell::GetHeight()
{
	if (m_lpDX) return m_lpDX->m_client_height; else return 0;
};
int       CPluginShell::GetCanvasMarginX()
{
	if (m_lpDX) return (m_lpDX->m_client_width  - m_lpDX->m_REAL_client_width)/2; else return 0;
};
int       CPluginShell::GetCanvasMarginY()
{
	if (m_lpDX) return (m_lpDX->m_client_height - m_lpDX->m_REAL_client_height)/2; else return 0;
};
HINSTANCE CPluginShell::GetInstance()
{
	return m_hInstance;
};
wchar_t* CPluginShell::GetPluginsDirPath()
{
	return m_szPluginsDirPath;
};
wchar_t* CPluginShell::GetConfigIniFile()
{
	return m_szConfigIniFile;
};
char* CPluginShell::GetConfigIniFileA()
{
	return m_szConfigIniFileA;
}
int       CPluginShell::GetFontHeight(eFontIndex idx)
{
	if (idx >= 0 && idx < NUM_BASIC_FONTS + NUM_EXTRA_FONTS) return m_fontinfo[idx].nSize; else return 0;
};
int       CPluginShell::GetBitDepth()
{
	return m_lpDX->GetBitDepth();
};

// SPOUT - DX9EX
LPDIRECT3DDEVICE9EX CPluginShell::GetDevice()
{
	if (m_lpDX) return m_lpDX->m_lpDevice; else return NULL;
};

D3DCAPS9* CPluginShell::GetCaps()
{
	if (m_lpDX) return &(m_lpDX->m_caps);  else return NULL;
};
D3DFORMAT CPluginShell::GetBackBufFormat()
{
	if (m_lpDX) return m_lpDX->m_current_mode.display_mode.Format; else return D3DFMT_UNKNOWN;
};
D3DFORMAT CPluginShell::GetBackBufZFormat()
{
	if (m_lpDX) return m_lpDX->GetZFormat(); else return D3DFMT_UNKNOWN;
};
LPD3DXFONT CPluginShell::GetFont(eFontIndex idx)
{
	if (idx >= 0 && idx < NUM_BASIC_FONTS + NUM_EXTRA_FONTS) return m_d3dx_font[idx]; else return NULL;
};
char* CPluginShell::GetDriverFilename()
{
	if (m_lpDX) return m_lpDX->GetDriver(); else return NULL;
};
char* CPluginShell::GetDriverDescription()
{
	if (m_lpDX) return m_lpDX->GetDesc(); else return NULL;
};

int CPluginShell::InitNondx9Stuff()
{
	timeBeginPeriod(1);
	m_fftobj.Init(576, NUM_FREQUENCIES);
	if (!InitGDIStuff()) return false;
	return AllocateMyNonDx9Stuff();
}

void CPluginShell::CleanUpNondx9Stuff()
{
	timeEndPeriod(1);
	CleanUpMyNonDx9Stuff();
	CleanUpGDIStuff();
	m_fftobj.CleanUp();
}

int CPluginShell::InitGDIStuff()
{
	wchar_t title[64];
	// note: messagebox parent window should be NULL here, because lpDX is still NULL!
	for (int i=0; i<NUM_BASIC_FONTS + NUM_EXTRA_FONTS; i++)
	{
		if (!(m_font[i] = CreateFontW(m_fontinfo[i].nSize, 0, 0, 0, m_fontinfo[i].bBold ? 900 : 400, m_fontinfo[i].bItalic, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, m_fontinfo[i].bAntiAliased ? ANTIALIASED_QUALITY : DEFAULT_QUALITY, DEFAULT_PITCH, m_fontinfo[i].szFace)))
		{
			MessageBoxW(NULL, wasabiApiLangString(IDS_ERROR_CREATING_GDI_FONTS),
					    wasabiApiLangString(IDS_MILKDROP_ERROR, title, 64),
					    MB_OK|MB_SETFOREGROUND|MB_TOPMOST);
			return false;
		}
	}

	return true;
}

void CPluginShell::CleanUpGDIStuff()
{
	for (int i=0; i<NUM_BASIC_FONTS + NUM_EXTRA_FONTS; i++)
	{
		if (m_font[i])
		{
			DeleteObject(m_font[i]);
			m_font[i] = NULL;
		}
	}
}

int CPluginShell::InitVJStuff(RECT* pClientRect)
{
	wchar_t title[64];

	// Init VJ mode (second window for text):
	if (m_vj_mode)
	{
		DWORD dwStyle = WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_SYSMENU;
		POINT upper_left_corner;
		upper_left_corner.x = 0;
		upper_left_corner.y = 0;

		// Create direct 3d & get some infos
		if (!(m_vjd3d9 = Direct3DCreate9(D3D_SDK_VERSION)))
		{
			MessageBoxW(NULL, wasabiApiLangString(IDS_ERROR_CREATING_DIRECT3D_DEVICE_FOR_VJ_MODE),
				wasabiApiLangString(IDS_MILKDROP_ERROR, title, 64), MB_OK | MB_SETFOREGROUND | MB_TOPMOST);
			return false;
		}

		// Get ordinal adapter # for the currently-selected Windowed Mode display adapter
		int ordinal_adapter = D3DADAPTER_DEFAULT;
		int nAdapters = m_vjd3d9->GetAdapterCount();
		for (int i = 0; i < nAdapters; i++)
		{
			D3DADAPTER_IDENTIFIER9 temp;
			if ((m_vjd3d9->GetAdapterIdentifier(i, /*D3DENUM_NO_WHQL_LEVEL*/ 0, &temp) == D3D_OK) &&
				(memcmp(&temp.DeviceIdentifier, &m_adapter_guid_windowed, sizeof(GUID)) == 0))
			{
				ordinal_adapter = i;
				break;
			}
		}

		// Get current display mode for windowed-mode adapter:
		D3DDISPLAYMODE dm;
		if (D3D_OK != m_vjd3d9->GetAdapterDisplayMode(ordinal_adapter, &dm))
		{
			MessageBoxW(NULL, wasabiApiLangString(IDS_VJ_MODE_INIT_ERROR),
				wasabiApiLangString(IDS_MILKDROP_ERROR, title, 64),
				MB_OK | MB_SETFOREGROUND | MB_TOPMOST);
			return false;
		}

		// And get the upper-left corner of the monitor for it:
		HMONITOR hMon = m_vjd3d9->GetAdapterMonitor(ordinal_adapter);
		if (hMon)
		{
			MONITORINFO mi;
			mi.cbSize = sizeof(mi);
			//if (GetMonitorInfo(hMon, &mi))
			//{
			//	upper_left_corner.x = mi.rcWork.left;
			//	upper_left_corner.y = mi.rcWork.top;
			//}
		}

		// CREATE THE WINDOW

		RECT rect;
		if (pClientRect)
		{
			rect = *pClientRect;
			AdjustWindowRect(&rect, dwStyle, 0); // convert client->wnd
		}
		else
		{
			// SPOUT - make help screen wider
			// SetRect(&rect, 0, 0, 384, 384);
			SetRect(&rect, 0, 0, 720, 720);
			AdjustWindowRect(&rect, dwStyle, 0); // convert client->wnd

			rect.right -= rect.left;
			rect.left = 0;
			rect.bottom -= rect.top;
			rect.top = 0;

			rect.top += upper_left_corner.y + 32;
			rect.left += upper_left_corner.x + 32;
			rect.right += upper_left_corner.x + 32;
			rect.bottom += upper_left_corner.y + 32;
		}

		WNDCLASS wc = { 0 };
		wc.lpfnWndProc = VJModeWndProc;				// our window procedure
		wc.hInstance = GetInstance();	// hInstance of DLL
		wc.hIcon = LoadIcon(GetInstance(), MAKEINTRESOURCE(IDI_PLUGIN_ICON));
		wc.lpszClassName = TEXT_WINDOW_CLASSNAME;			// our window class name
		wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS; // CS_DBLCLKS lets the window receive WM_LBUTTONDBLCLK, for toggling fullscreen mode...
		wc.cbWndExtra = sizeof(DWORD);
		wc.hCursor = LoadCursor(NULL, IDC_ARROW);
		wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);

		if (!RegisterClass(&wc))
		{
			MessageBoxW(NULL, wasabiApiLangString(IDS_ERROR_REGISTERING_WINDOW_CLASS_FOR_TEXT_WINDOW),
				wasabiApiLangString(IDS_MILKDROP_ERROR, title, 64),
				MB_OK | MB_SETFOREGROUND | MB_TOPMOST);
			return false;
		}
		m_bTextWindowClassRegistered = true;

		//DWORD nThreadID;
		//CreateThread(NULL, 0, TextWindowThread, &rect, 0, &nThreadID);

		// =====================================
		// SPOUT
		// The render window title will have been modified
		// to show the number of BeatDrop instances.
		// Copy this number to the VJ text window title
		// The render window handle is already saved
		char consoletitle[64];
		strcpy_s(consoletitle, 64, TEXT_WINDOW_CLASSNAME); // Default is the class name re-used
		char temp[64];
		int nc = GetWindowTextA(m_hRenderWnd, temp, 64);
		// The return value is the number of characters
		// Default is "BeatDrop Music Visualizer" (25 chars)
		// (see Milkdrop2PcmVisualzer.cpp)
		if (nc > 25) {
			// Get the _01 - _02 etc.. appended for multiple instances
			std::string str1 = temp;
			std::string str2 = str1.substr(25);
			// Append to the text window title
			strcat_s(consoletitle, 64, str2.c_str());
		}
		// =====================================

		// Create the text window
		m_hTextWnd = CreateWindowEx(
		               0,
		               TEXT_WINDOW_CLASSNAME,				// our window class name
		               // SPOUT
					   // ===============
			           consoletitle,
		               // TEXT_WINDOW_CLASSNAME,				// use description for a window title
					   // ===============
		               dwStyle,
		               rect.left, rect.top,								// screen position (read from config)
		               rect.right - rect.left, rect.bottom - rect.top,  // width & height of window (need to adjust client area later)
		               NULL,								// parent window (winamp main window)
		               NULL,								// no menu
		               GetInstance(),						// hInstance of DLL
		               NULL
		             ); // no window creation data

		if (!m_hTextWnd)
		{
			MessageBoxW(NULL, wasabiApiLangString(IDS_ERROR_CREATING_VJ_WINDOW),
					   wasabiApiLangString(IDS_MILKDROP_ERROR, title, 64),
					   MB_OK|MB_SETFOREGROUND|MB_TOPMOST);
			return false;
		}

		SetWindowLongPtr(m_hTextWnd, GWLP_USERDATA, (LONG_PTR)this);

		// SPOUT - remove close button
		//EnableMenuItem(GetSystemMenu(m_hTextWnd, FALSE), SC_CLOSE, MF_BYCOMMAND | MF_DISABLED | MF_GRAYED);

		// SPOUT
		// LJ
		// Hide VJ window if NestImmersion UI is open
		// For compile option set m_vj_mode = 0 in pluginshell.cpp
		if (FindWindowA(NULL, "BeatDropUI") != NULL)
			ShowWindow(m_hTextWnd, SW_HIDE);
		else if (IsIconic(m_hTextWnd))
			ShowWindow(m_hTextWnd, SW_RESTORE);

		GetClientRect(m_hTextWnd, &rect);
		m_nTextWndWidth  = rect.right-rect.left;
		m_nTextWndHeight = rect.bottom-rect.top;


		// Create the device
		D3DPRESENT_PARAMETERS pres_param;
		ZeroMemory(&pres_param,sizeof(pres_param));
		pres_param.BackBufferCount = 0;
		pres_param.BackBufferFormat = dm.Format;
		pres_param.BackBufferWidth  = rect.right - rect.left;
		pres_param.BackBufferHeight = rect.bottom - rect.top;
		pres_param.hDeviceWindow = m_hTextWnd;
		pres_param.AutoDepthStencilFormat = D3DFMT_D16;
		pres_param.EnableAutoDepthStencil = FALSE;
		pres_param.SwapEffect = D3DSWAPEFFECT_DISCARD;
		pres_param.MultiSampleType = D3DMULTISAMPLE_NONE;
		pres_param.Flags = 0;
		pres_param.FullScreen_RefreshRateInHz = 0;
		pres_param.PresentationInterval       = D3DPRESENT_INTERVAL_IMMEDIATE;//D3DPRESENT_INTERVAL_ONE;//D3DPRESENT_INTERVAL_IMMEDIATE;//m_current_mode.allow_page_tearing ? D3DPRESENT_INTERVAL_IMMEDIATE : D3DPRESENT_INTERVAL_ONE;//D3DPRESENT_INTERVAL_IMMEDIATE;//D3DPRESENT_INTERVAL_ONE;
		//pres_param.FullScreen_PresentationInterval = 0;
		pres_param.Windowed = TRUE;

		HRESULT hr;
		if (D3D_OK != (hr = m_vjd3d9->CreateDevice(ordinal_adapter,//D3DADAPTER_DEFAULT,
		                    D3DDEVTYPE_HAL,
		                    m_hTextWnd,
		                    D3DCREATE_SOFTWARE_VERTEXPROCESSING,
		                    &pres_param,
		                    &m_vjd3d9_device)))
		{
			m_vjd3d9_device = NULL;
			MessageBoxW(m_lpDX->GetHwnd(), wasabiApiLangString(IDS_ERROR_CREATING_D3D_DEVICE_FOR_VJ_MODE),
					   wasabiApiLangString(IDS_MILKDROP_ERROR, title, 64),
					   MB_OK|MB_SETFOREGROUND|MB_TOPMOST);
			return false;
		}

		if (!AllocateFonts(m_vjd3d9_device))
			return false;

		if (m_fix_slow_text)    // note that when not doing vj mode, m_lpDDSText is allocated in AllocateDX9Stuff
			AllocateTextSurface();

		m_text.Finish();
		m_text.Init(m_vjd3d9_device, m_lpDDSText, 0);

		m_bClearVJWindow = true;
	}

	return true;
}

void CPluginShell::CleanUpVJStuff()
{
	// ALWAYS set the textures to NULL before releasing textures,
	// otherwise they might still have a hanging reference!
	if (m_lpDX && m_lpDX->m_lpDevice)
	{
		for (int i=0; i<16; i++)
			m_lpDX->m_lpDevice->SetTexture(i, NULL);
	}

	if (m_vjd3d9_device)
	{
		for (int i=0; i<16; i++)
			m_vjd3d9_device->SetTexture(i, NULL);
	}

	if (!m_vj_mode)
		return;

	// clean up VJ mode
	{
		CleanUpFonts();
		SafeRelease(m_lpDDSText);

		SafeRelease(m_vjd3d9_device);
		SafeRelease(m_vjd3d9);

		if (m_hTextWnd)
		{
			//dumpmsg("Finish: destroying text window");
			DestroyWindow(m_hTextWnd);
			m_hTextWnd = NULL;
			//dumpmsg("Finish: text window destroyed");
		}

		if (m_bTextWindowClassRegistered)
		{
			//dumpmsg("Finish: unregistering text window class");
			UnregisterClass(TEXT_WINDOW_CLASSNAME,GetInstance()); // unregister window class
			m_bTextWindowClassRegistered = false;
			//dumpmsg("Finish: text window class unregistered");
		}
	}
}

int CPluginShell::AllocateFonts(IDirect3DDevice9* pDevice)
{
	// Create D3DX system font:
	for (int i=0; i<NUM_BASIC_FONTS + NUM_EXTRA_FONTS; i++)
		if (D3DXCreateFontW(pDevice,  //m_font[i],
		                   m_fontinfo[i].nSize,
		                   i == HELPSCREEN_FONT ? 0 : m_fontinfo[i].nSize*4/10,
		                   m_fontinfo[i].bBold ? 900 : 400,
		                   1,  // mip levels
		                   m_fontinfo[i].bItalic,
		                   DEFAULT_CHARSET,
		                   OUT_DEFAULT_PRECIS,
		                   m_fontinfo[i].bAntiAliased ? ANTIALIASED_QUALITY :
		                       (i == HELPSCREEN_FONT ? NONANTIALIASED_QUALITY : DEFAULT_QUALITY),
		                   DEFAULT_PITCH,
		                   m_fontinfo[i].szFace,
		                   &m_d3dx_font[i]
		                  ) != D3D_OK)
		{
			wchar_t title[64];
			MessageBoxW(m_lpDX ? m_lpDX->GetHwnd() : NULL, wasabiApiLangString(IDS_ERROR_CREATING_D3DX_FONTS),
					    wasabiApiLangString(IDS_MILKDROP_ERROR, title, 64),
					    MB_OK|MB_SETFOREGROUND|MB_TOPMOST);
			return false;
		}

	// get actual font heights
	for (i=0; i<NUM_BASIC_FONTS + NUM_EXTRA_FONTS; i++)
	{
		if (i == HELPSCREEN_FONT) continue;  // Preserve the configured size across device resets and INI saves.
		RECT r;
		SetRect(&r, 0, 0, 1024, 1024);
		int h = m_d3dx_font[i]->DrawText(NULL, "M", -1, &r, DT_CALCRECT, 0xFFFFFFFF);
		if (h>0) m_fontinfo[i].nSize = h;
	}

	return true;
}

void CPluginShell::CleanUpFonts()
{
	SafeRelease(m_helpTexture);
	m_helpLayoutWidth = 0;
	for (int i=0; i<NUM_BASIC_FONTS + NUM_EXTRA_FONTS; i++)
		SafeRelease(m_d3dx_font[i]);
}

void CPluginShell::AllocateTextSurface()
{
	IDirect3DDevice9 *pDevice = m_vjd3d9_device ? m_vjd3d9_device : GetDevice();
	int w = m_vjd3d9_device ? m_nTextWndWidth  : GetWidth() ;
	int h = m_vjd3d9_device ? m_nTextWndHeight : GetHeight();

	if (D3D_OK != D3DXCreateTexture(pDevice, w, h, 1, D3DUSAGE_RENDERTARGET, GetBackBufFormat(), D3DPOOL_DEFAULT, &m_lpDDSText))
		m_lpDDSText = NULL; // OK if there's not enough mem for it!
	else
	{
		// if m_lpDDSText doesn't cover enough of screen, cancel it.
		D3DSURFACE_DESC desc;
		if (D3D_OK == m_lpDDSText->GetLevelDesc(0, &desc))
		{
			if ((desc.Width  < 256 && w >= 256)  ||
			    (desc.Height < 256 && h >= 256)  ||
			    (desc.Width /(float)w < 0.74f) ||
			    (desc.Height/(float)h < 0.74f)
			   )
			{
				m_lpDDSText->Release();
				m_lpDDSText = NULL;
			}
		}
	}
}

int CPluginShell::AllocateDX9Stuff()
{
	if (!m_vj_mode)
	{
		AllocateFonts(m_lpDX->m_lpDevice);
		if (m_fix_slow_text)    // note that when not doing vj mode, m_lpDDSText is allocated in AllocateDX9Stuff
			AllocateTextSurface();
	}

	int ret = AllocateMyDX9Stuff();

	// invalidate various 'caches' here:
	m_playlist_top_idx = -1;    // invalidating playlist cache forces recompute of playlist width
	//m_icon_list.clear();      // clear desktop mode icon list, so it has to read the bitmaps back in

	if (!m_vj_mode)
	{
		m_text.Finish();
		m_text.Init(GetDevice(), m_lpDDSText, 1);
	}

	return ret;
}

void CPluginShell::CleanUpDX9Stuff(int final_cleanup)
{
    Recording::ResetSurface();
	// ALWAYS unbind the textures before releasing textures,
	// otherwise they might still have a hanging reference!
	if (m_lpDX && m_lpDX->m_lpDevice)
	{
		for (int i=0; i<16; i++)
			m_lpDX->m_lpDevice->SetTexture(i, NULL);
	}

	if (!m_vj_mode)
	{
		CleanUpFonts();
		SafeRelease(m_lpDDSText);
	}

	CleanUpMyDX9Stuff(final_cleanup);
}

void CPluginShell::PrepareForExternalDeviceReset()
{
	// See the comment on this method's declaration in pluginshell.h - call
	// this immediately before any Reset() issued from outside this class on
	// the device it owns (final_cleanup=0: this is a temporary teardown, not
	// the plugin shutting down, so everything gets reallocated right after).
	CleanUpDX9Stuff(0);
	if (m_lpDX)
		m_lpDX->FlushGPU();
}

void CPluginShell::RestoreAfterExternalDeviceReset()
{
	AllocateDX9Stuff();
}

void CPluginShell::ReplaceRenderWindow(HWND hwnd)
{
	m_hRenderWnd = hwnd;
	m_lpDX->SetHwnd(hwnd);
}

void CPluginShell::StartDesktopModeRecoveryTimers(HWND hwnd)
{
	SetTimer(hwnd, TIMER_DESKTOP_REFRESH, 250, NULL);
	SetTimer(hwnd, TIMER_DESKTOP_WATCHDOG, 1000, NULL);
}

void CPluginShell::ResizeDesktopRenderer()
{
	RECT client = {};
	if (m_lpDX && m_lpDX->m_ready &&
		GetClientRect(GetPluginWindow(), &client) &&
		client.right > 0 && client.bottom > 0 &&
		(client.right != m_lpDX->m_REAL_client_width ||
		 client.bottom != m_lpDX->m_REAL_client_height))
		OnUserResizeWindow();
}

void CPluginShell::ResetTimeVariable()
{
	// A soft cut has already installed the destination preset as m_pState.
	// Finish a native cross-fade before moving its clock backwards. A custom
	// blend has its own clock, which can be rebased without changing progress.
	if (g_plugin.m_pState && g_plugin.m_pState->m_bBlending)
		g_plugin.m_pState->m_bBlending = false;

	// Error notifications use the visualizer time. Shift their lifetime along
	// with the clock so resetting it does not expire messages prematurely.
	const float timeOffset = m_time;
	g_plugin.RebaseCustomTransitionClock(timeOffset);
	if (timeOffset != 0.0f)
	{
		std::lock_guard<std::mutex> lock(g_plugin.m_errorsMutex);
		for (auto& message : g_plugin.m_errors)
		{
			message.birthTime -= timeOffset;
			message.expireTime -= timeOffset;
		}
	}
	m_time = 0;
	g_plugin.m_fStartTime = g_plugin.m_fPresetStartTime = g_plugin.GetTime();
	g_plugin.m_fNextPresetTime = -1.0f;
}

void CPluginShell::SetMaxFPS(int fps)
{
	if (fps < 0)
		fps = 0;
	if (fps > 360)
		fps = 360;
	m_max_fps_fs = fps;
	m_max_fps_dm = fps;
	m_max_fps_w = fps;
}

int CPluginShell::GetMaxFPS() const
{
	return m_max_fps_w;
}

void CPluginShell::OnUserResizeTextWindow()
{
	// Update window properties
	RECT w, c;
	GetWindowRect(m_hTextWnd, &w);
	GetClientRect(m_hTextWnd, &c);

	WINDOWPLACEMENT wp;
	ZeroMemory(&wp, sizeof(wp));
	wp.length = sizeof(wp);
	GetWindowPlacement(m_hTextWnd, &wp);

	// convert client rect from client coords to screen coords:
	// (window rect is already in screen coords...)
	POINT p;
	p.x = c.left;
	p.y = c.top;
	if (ClientToScreen(m_hTextWnd, &p))
	{
		c.left += p.x;
		c.right += p.x;
		c.top += p.y;
		c.bottom += p.y;
	}

	if (wp.showCmd != SW_SHOWMINIMIZED)
	{
		if (m_nTextWndWidth  != c.right-c.left ||
		    m_nTextWndHeight != c.bottom-c.top)
		{
			CleanUpVJStuff();
			if (!InitVJStuff(&c))
			{
				SuggestHowToFreeSomeMem();
				m_lpDX->m_ready = false;   // flag to exit
				return;
			}
		}

		// save the new window position:
		//if (wp.showCmd==SW_SHOWNORMAL)
		//    SaveTextWindowPos();
	}
}

void CPluginShell::OnUserResizeWindow()
{
	// Update window properties
	RECT w, c;
	GetWindowRect(m_lpDX->GetHwnd(), &w);
	GetClientRect(m_lpDX->GetHwnd(), &c);

	WINDOWPLACEMENT wp;
	ZeroMemory(&wp, sizeof(wp));
	wp.length = sizeof(wp);
	GetWindowPlacement(m_lpDX->GetHwnd(), &wp);

	// convert client rect from client coords to screen coords:
	// (window rect is already in screen coords...)
	POINT p;
	p.x = c.left;
	p.y = c.top;
	if (ClientToScreen(m_lpDX->GetHwnd(), &p))
	{
		c.left += p.x;
		c.right += p.x;
		c.top += p.y;
		c.bottom += p.y;
	}

	if (wp.showCmd != SW_SHOWMINIMIZED)
	{
		int new_REAL_client_w = c.right-c.left;
		int new_REAL_client_h = c.bottom-c.top;

		// kiv: could we just resize when the *snapped* w/h changes?  slightly more ideal...
		if (m_lpDX->m_REAL_client_width  != new_REAL_client_w ||
		    m_lpDX->m_REAL_client_height != new_REAL_client_h)
		{
			//CleanUpVJStuff();
			CleanUpDX9Stuff(0);
			if (!m_lpDX->OnUserResizeWindow(&w, &c))
			{
				// note: a basic warning messagebox will have already been given.
				// now suggest specific advice on how to regain more video memory:
				SuggestHowToFreeSomeMem();
				return;
			}
			if (!AllocateDX9Stuff())
			{
				m_lpDX->m_ready = false;   // flag to exit
				return;
			}
			/*if (!InitVJStuff())
			{
			    m_lpDX->m_ready = false;   // flag to exit
			    return;
			}*/
		}

		// save the new window position:
		if (!g_plugin.m_bDesktopMode && wp.showCmd==SW_SHOWNORMAL)
			m_lpDX->SaveWindow();
	}
}

void CPluginShell::StuffParams(DXCONTEXT_PARAMS *pParams)
{
	pParams->display_mode = m_disp_mode_fs;
	pParams->nbackbuf = 1;
	pParams->m_dualhead_horz = m_dualhead_horz;
	pParams->m_dualhead_vert = m_dualhead_vert;
	pParams->m_skin = m_skin;
    pParams->allow_page_tearing = m_allow_page_tearing_w;
    pParams->adapter_guid = m_adapter_guid_windowed;
    pParams->multisamp = m_multisample_windowed;
    strcpy(pParams->adapter_devicename, m_adapter_devicename_windowed);
	pParams->parent_window = NULL;
}

// SPOUT - DX9EX
int CPluginShell::InitDirectX(LPDIRECT3DDEVICE9EX device, D3DPRESENT_PARAMETERS* d3dpp, HWND hwnd)
{
    if (device) {
        m_lpDX = new DXContext(device, d3dpp, hwnd, m_szConfigIniFile);
    }

	if (!m_lpDX)
	{
		wchar_t title[64];
		MessageBoxW(NULL, wasabiApiLangString(IDS_UNABLE_TO_INIT_DXCONTEXT),
				    wasabiApiLangString(IDS_MILKDROP_ERROR, title, 64),
				    MB_OK|MB_SETFOREGROUND|MB_TOPMOST);
		return FALSE;
	}

	if (m_lpDX->m_lastErr != S_OK)
	{
		// warning messagebox will have already been given
		delete m_lpDX;
		return FALSE;
	}

	// initialize graphics
	DXCONTEXT_PARAMS params;
	StuffParams(&params);

	if (!m_lpDX->StartOrRestartDevice(&params))
	{
		// note: a basic warning messagebox will have already been given.

		if (m_lpDX->m_lastErr == DXC_ERR_CREATEDEV_PROBABLY_OUTOFVIDEOMEMORY)
		{
			// suggest specific advice on how to regain more video memory:
			SuggestHowToFreeSomeMem();
		}

		delete m_lpDX;
		m_lpDX = NULL;
		return FALSE;
	}

	return TRUE;
}

void CPluginShell::CleanUpDirectX()
{
	SafeDelete(m_lpDX);
}

int CPluginShell::PluginPreInitialize(HWND hWinampWnd, HINSTANCE hWinampInstance)
{

	// PROTECTED CONFIG PANEL SETTINGS (also see 'private' settings, below)
	m_start_fullscreen      = 0;
	m_start_desktop         = 0;
	m_fake_fullscreen_mode  = 0;
	m_max_fps_fs            = 144;
	m_max_fps_dm            = 144;
	m_max_fps_w             = 144;
	m_show_press_f1_msg     = 1;
	m_allow_page_tearing_w  = 1;
	m_allow_page_tearing_fs = 0;
	m_allow_page_tearing_dm = 0;
	m_minimize_winamp       = 1;
	m_desktop_show_icons    = 1;
	m_desktop_textlabel_boxes = 1;
	m_desktop_manual_icon_scoot = 0;
	m_desktop_555_fix       = 2;
	m_dualhead_horz         = 2;
	m_dualhead_vert         = 1;
	m_save_cpu              = 1;
	m_skin                  = 1;
	m_fix_slow_text         = 0;

	// initialize font settings:
	wcscpy(m_fontinfo[SIMPLE_FONT    ].szFace,        SIMPLE_FONT_DEFAULT_FACE);
	m_fontinfo[SIMPLE_FONT    ].nSize        = SIMPLE_FONT_DEFAULT_SIZE ;
	m_fontinfo[SIMPLE_FONT    ].bBold        = SIMPLE_FONT_DEFAULT_BOLD ;
	m_fontinfo[SIMPLE_FONT    ].bItalic      = SIMPLE_FONT_DEFAULT_ITAL ;
	m_fontinfo[SIMPLE_FONT    ].bAntiAliased = SIMPLE_FONT_DEFAULT_AA   ;
	wcscpy(m_fontinfo[DECORATIVE_FONT].szFace,        DECORATIVE_FONT_DEFAULT_FACE);
	m_fontinfo[DECORATIVE_FONT].nSize        = DECORATIVE_FONT_DEFAULT_SIZE;
	m_fontinfo[DECORATIVE_FONT].bBold        = DECORATIVE_FONT_DEFAULT_BOLD;
	m_fontinfo[DECORATIVE_FONT].bItalic      = DECORATIVE_FONT_DEFAULT_ITAL;
	m_fontinfo[DECORATIVE_FONT].bAntiAliased = DECORATIVE_FONT_DEFAULT_AA  ;
	wcscpy(m_fontinfo[HELPSCREEN_FONT].szFace,        HELPSCREEN_FONT_DEFAULT_FACE);
	m_fontinfo[HELPSCREEN_FONT].nSize        = HELPSCREEN_FONT_DEFAULT_SIZE;
	m_fontinfo[HELPSCREEN_FONT].bBold        = HELPSCREEN_FONT_DEFAULT_BOLD;
	m_fontinfo[HELPSCREEN_FONT].bItalic      = HELPSCREEN_FONT_DEFAULT_ITAL;
	m_fontinfo[HELPSCREEN_FONT].bAntiAliased = HELPSCREEN_FONT_DEFAULT_AA  ;
	wcscpy(m_fontinfo[PLAYLIST_FONT  ].szFace,        PLAYLIST_FONT_DEFAULT_FACE);
	m_fontinfo[PLAYLIST_FONT  ].nSize        = PLAYLIST_FONT_DEFAULT_SIZE;
	m_fontinfo[PLAYLIST_FONT  ].bBold        = PLAYLIST_FONT_DEFAULT_BOLD;
	m_fontinfo[PLAYLIST_FONT  ].bItalic      = PLAYLIST_FONT_DEFAULT_ITAL;
	m_fontinfo[PLAYLIST_FONT  ].bAntiAliased = PLAYLIST_FONT_DEFAULT_AA  ;

#if (NUM_EXTRA_FONTS >= 1)
	wcscpy(m_fontinfo[NUM_BASIC_FONTS + 0].szFace,        EXTRA_FONT_1_DEFAULT_FACE);
	m_fontinfo[NUM_BASIC_FONTS + 0].nSize        = EXTRA_FONT_1_DEFAULT_SIZE;
	m_fontinfo[NUM_BASIC_FONTS + 0].bBold        = EXTRA_FONT_1_DEFAULT_BOLD;
	m_fontinfo[NUM_BASIC_FONTS + 0].bItalic      = EXTRA_FONT_1_DEFAULT_ITAL;
	m_fontinfo[NUM_BASIC_FONTS + 0].bAntiAliased = EXTRA_FONT_1_DEFAULT_AA;
#endif
#if (NUM_EXTRA_FONTS >= 2)
	wcscpy(m_fontinfo[NUM_BASIC_FONTS + 1].szFace,        EXTRA_FONT_2_DEFAULT_FACE);
	m_fontinfo[NUM_BASIC_FONTS + 1].nSize        = EXTRA_FONT_2_DEFAULT_SIZE;
	m_fontinfo[NUM_BASIC_FONTS + 1].bBold        = EXTRA_FONT_2_DEFAULT_BOLD;
	m_fontinfo[NUM_BASIC_FONTS + 1].bItalic      = EXTRA_FONT_2_DEFAULT_ITAL;
	m_fontinfo[NUM_BASIC_FONTS + 1].bAntiAliased = EXTRA_FONT_2_DEFAULT_AA;
#endif
#if (NUM_EXTRA_FONTS >= 3)
	strcpy(m_fontinfo[NUM_BASIC_FONTS + 2].szFace,        EXTRA_FONT_3_DEFAULT_FACE);
	m_fontinfo[NUM_BASIC_FONTS + 2].nSize        = EXTRA_FONT_3_DEFAULT_SIZE;
	m_fontinfo[NUM_BASIC_FONTS + 2].bBold        = EXTRA_FONT_3_DEFAULT_BOLD;
	m_fontinfo[NUM_BASIC_FONTS + 2].bItalic      = EXTRA_FONT_3_DEFAULT_ITAL;
	m_fontinfo[NUM_BASIC_FONTS + 2].bAntiAliased = EXTRA_FONT_3_DEFAULT_AA;
#endif
#if (NUM_EXTRA_FONTS >= 4)
	strcpy(m_fontinfo[NUM_BASIC_FONTS + 3].szFace,        EXTRA_FONT_4_DEFAULT_FACE);
	m_fontinfo[NUM_BASIC_FONTS + 3].nSize        = EXTRA_FONT_4_DEFAULT_SIZE;
	m_fontinfo[NUM_BASIC_FONTS + 3].bBold        = EXTRA_FONT_4_DEFAULT_BOLD;
	m_fontinfo[NUM_BASIC_FONTS + 3].bItalic      = EXTRA_FONT_4_DEFAULT_ITAL;
	m_fontinfo[NUM_BASIC_FONTS + 3].bAntiAliased = EXTRA_FONT_4_DEFAULT_AA;
#endif
#if (NUM_EXTRA_FONTS >= 5)
	strcpy(m_fontinfo[NUM_BASIC_FONTS + 4].szFace,        EXTRA_FONT_5_DEFAULT_FACE);
	m_fontinfo[NUM_BASIC_FONTS + 4].nSize        = EXTRA_FONT_5_DEFAULT_SIZE;
	m_fontinfo[NUM_BASIC_FONTS + 4].bBold        = EXTRA_FONT_5_DEFAULT_BOLD;
	m_fontinfo[NUM_BASIC_FONTS + 4].bItalic      = EXTRA_FONT_5_DEFAULT_ITAL;
	m_fontinfo[NUM_BASIC_FONTS + 4].bAntiAliased = EXTRA_FONT_5_DEFAULT_AA;
#endif

	m_disp_mode_fs.Width = DEFAULT_FULLSCREEN_WIDTH;
	m_disp_mode_fs.Height = DEFAULT_FULLSCREEN_HEIGHT;
	m_disp_mode_fs.Format = D3DFMT_UNKNOWN;
	m_disp_mode_fs.RefreshRate = 60;
	// better yet - in case there is no config INI file saved yet, use the current display mode (if detectable) as the default fullscreen res:
	DEVMODE dm;
	dm.dmSize = sizeof(dm);
	dm.dmDriverExtra = 0;
	if (EnumDisplaySettings(NULL, ENUM_CURRENT_SETTINGS, &dm))
	{
		m_disp_mode_fs.Width  = dm.dmPelsWidth;
		m_disp_mode_fs.Height = dm.dmPelsHeight;
		m_disp_mode_fs.RefreshRate = dm.dmDisplayFrequency;
		m_disp_mode_fs.Format = (dm.dmBitsPerPel==16) ? D3DFMT_R5G6B5 : D3DFMT_X8R8G8B8;
	}

	// PROTECTED STRUCTURES/POINTERS
	for (int i=0; i<NUM_BASIC_FONTS + NUM_EXTRA_FONTS; i++)
		m_d3dx_font[i] = NULL;
	m_d3dx_desktop_font = NULL;
	m_lpDDSText = NULL;
	ZeroMemory(&m_sound, sizeof(td_soundinfo));
	for (int ch=0; ch<2; ch++)
		for (int i=0; i<3; i++)
		{
			m_sound.infinite_avg[ch][i] = m_sound.avg[ch][i] = m_sound.med_avg[ch][i] = m_sound.long_avg[ch][i] = 1.0f;
		}

	// GENERAL PRIVATE STUFF
	//m_screenmode: set at end (derived setting)
	m_frame = 0;
	m_time = 0;
	m_fps = 60;
	m_hInstance = hWinampInstance;
	m_lpDX = NULL;
	m_szPluginsDirPath[0] = 0;  // will be set further down
	m_szConfigIniFile[0] = 0;  // will be set further down
	// m_szPluginsDirPath:

	wcscpy(m_szPluginsDirPath, m_szBaseDir);

	// get path to INI file & read in prefs/settings right away, so DumpMsg works!
	GetModuleFileNameW(m_hInstance, m_szPluginsDirPath, MAX_PATH);
	wchar_t *p = m_szPluginsDirPath + wcslen(m_szPluginsDirPath);
	while (p >= m_szPluginsDirPath && *p != L'\\') p--;
	if (++p >= m_szPluginsDirPath) *p = 0;
    swprintf(m_szConfigIniFile, L"%s%s", m_szPluginsDirPath, INIFILE);
	lstrcpyn(m_szConfigIniFileA,AutoCharFn(m_szConfigIniFile),MAX_PATH);

	// PRIVATE CONFIG PANEL SETTINGS
	m_multisample_fullscreen = D3DMULTISAMPLE_NONE;
	m_multisample_desktop = D3DMULTISAMPLE_NONE;
	m_multisample_windowed = D3DMULTISAMPLE_NONE;
	ZeroMemory(&m_adapter_guid_fullscreen, sizeof(GUID));
	ZeroMemory(&m_adapter_guid_desktop , sizeof(GUID));
	ZeroMemory(&m_adapter_guid_windowed , sizeof(GUID));
	m_adapter_devicename_windowed[0]   = 0;
	m_adapter_devicename_fullscreen[0] = 0;
	m_adapter_devicename_desktop[0]    = 0;


	// PRIVATE RUNTIME SETTINGS
	m_lost_focus = 0;
	m_hidden     = 0;
	m_resizing   = 0;
	m_show_help  = 0;
	m_show_playlist = 0;
	m_playlist_pos = 0;
	m_playlist_pageups = 0;
	m_playlist_top_idx = -1;
	m_playlist_btm_idx = -1;
	// m_playlist_width_pixels will be considered invalid whenever 'm_playlist_top_idx' is -1.
	// m_playlist[256][256] will be considered invalid whenever 'm_playlist_top_idx' is -1.
	m_exiting    = 0;
	m_upper_left_corner_y = 0;
	m_lower_left_corner_y = 0;
	m_upper_right_corner_y = 0;
	m_lower_right_corner_y = 0;
	m_left_edge = 0;
	m_right_edge = 0;
	m_force_accept_WM_WINDOWPOSCHANGING = 0;

	// PRIVATE - GDI STUFF
	for (i=0; i<NUM_BASIC_FONTS + NUM_EXTRA_FONTS; i++)
		m_font[i] = NULL;
	m_font_desktop = NULL;

	// PRIVATE - MORE TIMEKEEPING
	m_last_raw_time = 0;
	memset(m_time_hist, 0, sizeof(m_time_hist));
	m_time_hist_pos = 0;
	if (!QueryPerformanceFrequency(&m_high_perf_timer_freq))
		m_high_perf_timer_freq.QuadPart = 0;
	m_prev_end_of_frame.QuadPart = 0;

	// PRIVATE AUDIO PROCESSING DATA
	//(m_fftobj needs no init)
	memset(m_oldwave[0], 0, sizeof(float)*576);
	memset(m_oldwave[1], 0, sizeof(float)*576);
	m_prev_align_offset[0] = 0;
	m_prev_align_offset[1] = 0;
	m_align_weights_ready = 0;

	// SEPARATE TEXT WINDOW (FOR VJ MODE)
	// SPOUT
	m_vj_mode = 0; // 0;
	m_hidden_textwnd = 0;
	m_resizing_textwnd = 0;
	m_hTextWnd		= NULL;
	m_nTextWndWidth = 0;
	m_nTextWndHeight = 0;
	m_bTextWindowClassRegistered = false;
	m_vjd3d9        = NULL;
	m_vjd3d9_device = NULL;

	//-----

	OverrideDefaults();
	ReadConfig();
	MyPreInitialize();
	MyReadConfig();
	SetAMDFlag();

	//-----

	return TRUE;
}

// SPOUT - DX9EX
int CPluginShell::PluginInitialize(LPDIRECT3DDEVICE9EX device, D3DPRESENT_PARAMETERS* d3dpp, HWND hwnd, int iWidth, int iHeight)
{
    // note: initialize GDI before DirectX.  Also separate them because
    // when we change windowed<->fullscreen, or lose the device and restore it,
    // we don't want to mess with any (persistent) GDI stuff.

    if (!InitDirectX(device, d3dpp, hwnd)) return FALSE;  // gives its own error messages

    m_lpDX->m_client_width = iWidth;
    m_lpDX->m_client_height = iHeight;
    m_lpDX->m_REAL_client_height = iHeight;
    m_lpDX->m_REAL_client_width = iWidth;

    if (!InitNondx9Stuff()) return FALSE;  // gives its own error messages
    if (!AllocateDX9Stuff()) return FALSE;  // gives its own error messages
	// SPOUT
	// Save the handle to the render window to use in InitVJStuff
	m_hRenderWnd = hwnd;
	if (!InitVJStuff()) return FALSE;

    return TRUE;
}

void CPluginShell::PluginQuit()
{
	CleanUpVJStuff();
	CleanUpDX9Stuff(1);
	CleanUpNondx9Stuff();
	CleanUpDirectX();
}

wchar_t* BuildSettingName(wchar_t* name, int number){
static wchar_t temp[64];
	swprintf(temp, L"%s%d", name, number);
	return temp;
}

void CPluginShell::READ_FONT(int n){
	GetPrivateProfileStringW(L"settings",BuildSettingName(L"szFontFace",n),m_fontinfo[n].szFace,m_fontinfo[n].szFace,sizeof(m_fontinfo[n].szFace), m_szConfigIniFile);
	m_fontinfo[n].nSize   = GetPrivateProfileIntW(L"settings",BuildSettingName(L"nFontSize",n),m_fontinfo[n].nSize  ,m_szConfigIniFile);
	m_fontinfo[n].bBold   = GetPrivateProfileIntW(L"settings",BuildSettingName(L"bFontBold",n),m_fontinfo[n].bBold  ,m_szConfigIniFile);
	m_fontinfo[n].bItalic = GetPrivateProfileIntW(L"settings",BuildSettingName(L"bFontItalic",n),m_fontinfo[n].bItalic,m_szConfigIniFile);
	m_fontinfo[n].bAntiAliased = GetPrivateProfileIntW(L"settings",BuildSettingName(L"bFontAA",n),m_fontinfo[n].bAntiAliased,m_szConfigIniFile);
}

void CPluginShell::ReadConfig()
{
	int old_ver    = GetPrivateProfileIntW(L"settings",L"version"   ,-1,m_szConfigIniFile);
	int old_subver = GetPrivateProfileIntW(L"settings",L"subversion",-1,m_szConfigIniFile);

	// nuke old settings from prev. version:
	if (old_ver < INT_VERSION)
		return;
	else if (old_subver < INT_SUBVERSION)
		return;

	//D3DMULTISAMPLE_TYPE m_multisample_fullscreen;
	//D3DMULTISAMPLE_TYPE m_multisample_desktop;
	//D3DMULTISAMPLE_TYPE m_multisample_windowed;
	m_multisample_fullscreen      = (D3DMULTISAMPLE_TYPE)GetPrivateProfileIntW(L"settings",L"multisample_fullscreen",m_multisample_fullscreen,m_szConfigIniFile);
	m_multisample_desktop         = (D3DMULTISAMPLE_TYPE)GetPrivateProfileIntW(L"settings",L"multisample_desktop",m_multisample_desktop,m_szConfigIniFile);
	m_multisample_windowed        = (D3DMULTISAMPLE_TYPE)GetPrivateProfileIntW(L"settings",L"multisample_windowed"  ,m_multisample_windowed  ,m_szConfigIniFile);

	//GUID m_adapter_guid_fullscreen
	//GUID m_adapter_guid_desktop
	//GUID m_adapter_guid_windowed
	char str[256];
	GetPrivateProfileString("settings","adapter_guid_fullscreen","",str,sizeof(str)-1,m_szConfigIniFileA);
	TextToGuid(str, &m_adapter_guid_fullscreen);
	GetPrivateProfileString("settings","adapter_guid_desktop","",str,sizeof(str)-1,m_szConfigIniFileA);
	TextToGuid(str, &m_adapter_guid_desktop);
	GetPrivateProfileString("settings","adapter_guid_windowed","",str,sizeof(str)-1,m_szConfigIniFileA);
	TextToGuid(str, &m_adapter_guid_windowed);
	GetPrivateProfileString("settings","adapter_devicename_fullscreen","",m_adapter_devicename_fullscreen,sizeof(m_adapter_devicename_fullscreen)-1,m_szConfigIniFileA);
	GetPrivateProfileString("settings","adapter_devicename_desktop",   "",m_adapter_devicename_desktop   ,sizeof(m_adapter_devicename_desktop)-1,m_szConfigIniFileA);
	GetPrivateProfileString("settings","adapter_devicename_windowed",  "",m_adapter_devicename_windowed  ,sizeof(m_adapter_devicename_windowed)-1,m_szConfigIniFileA);

	// FONTS
	READ_FONT(0);
	READ_FONT(1);
	READ_FONT(2);
	READ_FONT(3);
#if (NUM_EXTRA_FONTS >= 1)
	READ_FONT(4);
#endif
#if (NUM_EXTRA_FONTS >= 2)
	READ_FONT(5);
#endif
#if (NUM_EXTRA_FONTS >= 3)
	READ_FONT(6);
#endif
#if (NUM_EXTRA_FONTS >= 4)
	READ_FONT(7);
#endif
#if (NUM_EXTRA_FONTS >= 5)
	READ_FONT(8);
#endif

	m_start_fullscreen     = GetPrivateProfileIntW(L"settings",L"start_fullscreen",m_start_fullscreen,m_szConfigIniFile);
	m_start_desktop        = GetPrivateProfileIntW(L"settings",L"start_desktop"   ,m_start_desktop   ,m_szConfigIniFile);
	m_fake_fullscreen_mode = GetPrivateProfileIntW(L"settings",L"fake_fullscreen_mode",m_fake_fullscreen_mode,m_szConfigIniFile);
	m_max_fps_fs           = GetPrivateProfileIntW(L"settings",L"max_fps_fs",m_max_fps_fs,m_szConfigIniFile);
	m_max_fps_dm           = GetPrivateProfileIntW(L"settings",L"max_fps_dm",m_max_fps_dm,m_szConfigIniFile);
	m_max_fps_w            = GetPrivateProfileIntW(L"settings",L"max_fps_w" ,m_max_fps_w ,m_szConfigIniFile);
	m_show_press_f1_msg    = GetPrivateProfileIntW(L"settings",L"show_press_f1_msg",m_show_press_f1_msg,m_szConfigIniFile);
	m_allow_page_tearing_w = GetPrivateProfileIntW(L"settings",L"allow_page_tearing_w",m_allow_page_tearing_w,m_szConfigIniFile);
	m_allow_page_tearing_fs= GetPrivateProfileIntW(L"settings",L"allow_page_tearing_fs",m_allow_page_tearing_fs,m_szConfigIniFile);
	m_allow_page_tearing_dm= GetPrivateProfileIntW(L"settings",L"allow_page_tearing_dm",m_allow_page_tearing_dm,m_szConfigIniFile);
	m_minimize_winamp      = GetPrivateProfileIntW(L"settings",L"minimize_winamp",m_minimize_winamp,m_szConfigIniFile);
	m_desktop_show_icons   = GetPrivateProfileIntW(L"settings",L"desktop_show_icons",m_desktop_show_icons,m_szConfigIniFile);
	m_desktop_textlabel_boxes = GetPrivateProfileIntW(L"settings",L"desktop_textlabel_boxes",m_desktop_textlabel_boxes,m_szConfigIniFile);
	m_desktop_manual_icon_scoot = GetPrivateProfileIntW(L"settings",L"desktop_manual_icon_scoot",m_desktop_manual_icon_scoot,m_szConfigIniFile);
	m_desktop_555_fix      = GetPrivateProfileIntW(L"settings",L"desktop_555_fix",m_desktop_555_fix,m_szConfigIniFile);
	m_dualhead_horz        = GetPrivateProfileIntW(L"settings",L"dualhead_horz",m_dualhead_horz,m_szConfigIniFile);
	m_dualhead_vert        = GetPrivateProfileIntW(L"settings",L"dualhead_vert",m_dualhead_vert,m_szConfigIniFile);
	m_save_cpu             = GetPrivateProfileIntW(L"settings",L"save_cpu",m_save_cpu,m_szConfigIniFile);
	m_skin                 = GetPrivateProfileIntW(L"settings",L"skin",m_skin,m_szConfigIniFile);
	m_fix_slow_text        = GetPrivateProfileIntW(L"settings",L"fix_slow_text",m_fix_slow_text,m_szConfigIniFile);
	m_vj_mode              = GetPrivateProfileBoolW(L"settings",L"vj_mode",m_vj_mode,m_szConfigIniFile);


	//D3DDISPLAYMODE m_fs_disp_mode
	m_disp_mode_fs.Width       = GetPrivateProfileIntW(L"settings",L"disp_mode_fs_w", m_disp_mode_fs.Width           ,m_szConfigIniFile);
	m_disp_mode_fs.Height      = GetPrivateProfileIntW(L"settings",L"disp_mode_fs_h",m_disp_mode_fs.Height          ,m_szConfigIniFile);
	m_disp_mode_fs.RefreshRate = GetPrivateProfileIntW(L"settings",L"disp_mode_fs_r",m_disp_mode_fs.RefreshRate,m_szConfigIniFile);
	m_disp_mode_fs.Format      = (D3DFORMAT)GetPrivateProfileIntW(L"settings",L"disp_mode_fs_f",m_disp_mode_fs.Format     ,m_szConfigIniFile);

	// note: we don't call MyReadConfig() yet, because we
	// want to completely finish CPluginShell's preinit (and ReadConfig)
	// before calling CPlugin's preinit and ReadConfig.
}

void CPluginShell::WRITE_FONT(int n){
	WritePrivateProfileStringW(L"settings",BuildSettingName(L"szFontFace",n),m_fontinfo[n].szFace,m_szConfigIniFile);
	WritePrivateProfileIntW(m_fontinfo[n].bBold,  BuildSettingName(L"bFontBold",n),   m_szConfigIniFile, L"settings");
	WritePrivateProfileIntW(m_fontinfo[n].bItalic,BuildSettingName(L"bFontItalic",n), m_szConfigIniFile, L"settings");
	WritePrivateProfileIntW(m_fontinfo[n].nSize,  BuildSettingName(L"nFontSize",n),   m_szConfigIniFile, L"settings");
	WritePrivateProfileIntW(m_fontinfo[n].bAntiAliased, BuildSettingName(L"bFontAA",n),m_szConfigIniFile, L"settings");
}

void CPluginShell::WriteConfig()
{
	//D3DMULTISAMPLE_TYPE m_multisample_fullscreen;
	//D3DMULTISAMPLE_TYPE m_multisample_desktop;
	//D3DMULTISAMPLE_TYPE m_multisample_windowed;
	WritePrivateProfileIntW((int)m_multisample_fullscreen,L"multisample_fullscreen",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW((int)m_multisample_desktop   ,L"multisample_desktop"   ,m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW((int)m_multisample_windowed  ,L"multisample_windowed"  ,m_szConfigIniFile,L"settings");

	//GUID m_adapter_guid_fullscreen
	//GUID m_adapter_guid_desktop
	//GUID m_adapter_guid_windowed
	char str[256];
	GuidToText(&m_adapter_guid_fullscreen, str, sizeof(str));
	WritePrivateProfileString("settings","adapter_guid_fullscreen",str,m_szConfigIniFileA);
	GuidToText(&m_adapter_guid_desktop, str, sizeof(str));
	WritePrivateProfileString("settings","adapter_guid_desktop",str,m_szConfigIniFileA);
	GuidToText(&m_adapter_guid_windowed,   str, sizeof(str));
	WritePrivateProfileString("settings","adapter_guid_windowed"  ,str,m_szConfigIniFileA);
	WritePrivateProfileString("settings","adapter_devicename_fullscreen",m_adapter_devicename_fullscreen,m_szConfigIniFileA);
	WritePrivateProfileString("settings","adapter_devicename_desktop"   ,m_adapter_devicename_desktop   ,m_szConfigIniFileA);
	WritePrivateProfileString("settings","adapter_devicename_windowed"  ,m_adapter_devicename_windowed  ,m_szConfigIniFileA);

	// FONTS
	WRITE_FONT(0);
	WRITE_FONT(1);
	WRITE_FONT(2);
	WRITE_FONT(3);
#if (NUM_EXTRA_FONTS >= 1)
	WRITE_FONT(4);
#endif
#if (NUM_EXTRA_FONTS >= 2)
	WRITE_FONT(5);
#endif
#if (NUM_EXTRA_FONTS >= 3)
	WRITE_FONT(6);
#endif
#if (NUM_EXTRA_FONTS >= 4)
	WRITE_FONT(7);
#endif
#if (NUM_EXTRA_FONTS >= 5)
	WRITE_FONT(8);
#endif

	WritePrivateProfileIntW(m_start_fullscreen,L"start_fullscreen",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_start_desktop   ,L"start_desktop"   ,m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_fake_fullscreen_mode,L"fake_fullscreen_mode",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_max_fps_fs,L"max_fps_fs",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_max_fps_dm,L"max_fps_dm",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_max_fps_w ,L"max_fps_w" ,m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_show_press_f1_msg,L"show_press_f1_msg",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_allow_page_tearing_w,L"allow_page_tearing_w",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_allow_page_tearing_fs,L"allow_page_tearing_fs",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_allow_page_tearing_dm,L"allow_page_tearing_dm",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_minimize_winamp,L"minimize_winamp",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_desktop_show_icons,L"desktop_show_icons",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_desktop_textlabel_boxes,L"desktop_textlabel_boxes",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_desktop_manual_icon_scoot,L"desktop_manual_icon_scoot",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_desktop_555_fix,L"desktop_555_fix",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_dualhead_horz,L"dualhead_horz",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_dualhead_vert,L"dualhead_vert",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_save_cpu,L"save_cpu",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_skin,L"skin",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_fix_slow_text,L"fix_slow_text",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_vj_mode,L"vj_mode",m_szConfigIniFile,L"settings");

	//D3DDISPLAYMODE m_fs_disp_mode
	WritePrivateProfileIntW(m_disp_mode_fs.Width          ,L"disp_mode_fs_w",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_disp_mode_fs.Height          ,L"disp_mode_fs_h",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_disp_mode_fs.RefreshRate,L"disp_mode_fs_r",m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(m_disp_mode_fs.Format     ,L"disp_mode_fs_f",m_szConfigIniFile,L"settings");

	WritePrivateProfileIntW(INT_VERSION            ,L"version"    ,m_szConfigIniFile,L"settings");
	WritePrivateProfileIntW(INT_SUBVERSION         ,L"subversion" ,m_szConfigIniFile,L"settings");

	// finally, save the plugin's unique settings:
	MyWriteConfig();
}

//----------------------------------------------------------------------
//----------------------------------------------------------------------
//----------------------------------------------------------------------

int CPluginShell::PluginRender(unsigned char *pWaveL, unsigned char *pWaveR)//, unsigned char *pSpecL, unsigned char *pSpecR)
{
	// return FALSE here to tell Winamp to terminate the plugin

	if (!m_lpDX || !m_lpDX->m_ready)
	{
		// note: 'm_ready' will go false when a device reset fatally fails
		//       (for example, when user resizes window, or toggles fullscreen.)
		m_exiting = 1;
		return false;   // EXIT THE PLUGIN
	}

	if (m_hTextWnd)
		m_lost_focus = ((GetFocus() != GetPluginWindow()) && (GetFocus() != m_hTextWnd));
	else
		m_lost_focus = (GetFocus() != GetPluginWindow());

	// SPOUT
	// Allow render when minimized
	// if (m_hidden || m_resizing)
	if (m_resizing)
	{
		Sleep(30);
		return true;
	}

	// test for lost device
	// (this happens when device is fullscreen & user alt-tabs away,
	//  or when monitor power-saving kicks in)
	HRESULT hr = m_lpDX->m_lpDevice->TestCooperativeLevel();
	if (hr == D3DERR_DEVICENOTRESET)
	{
		// device WAS lost, and is now ready to be reset (and come back online):
		CleanUpDX9Stuff(0);
		m_lpDX->FlushGPU();
		if (m_lpDX->m_lpDevice->Reset(m_lpDX->m_d3dpp) != D3D_OK)
		{
			// note: a basic warning messagebox will have already been given.
			// now suggest specific advice on how to regain more video memory:
			if (m_lpDX->m_lastErr == DXC_ERR_CREATEDEV_PROBABLY_OUTOFVIDEOMEMORY)
				SuggestHowToFreeSomeMem();
			return false;  // EXIT THE PLUGIN
		}
		if (!AllocateDX9Stuff())
			return false;  // EXIT THE PLUGIN
	}
	else if (hr != D3D_OK)
	{
		// device is lost, and not yet ready to come back; sleep.
		Sleep(30);
		return true;
	}

	if (m_vjd3d9_device)
	{
		HRESULT hr = m_vjd3d9_device->TestCooperativeLevel();
		if (hr == D3DERR_DEVICENOTRESET)
		{
			RECT c;
			GetClientRect(m_hTextWnd, &c);

			POINT p;
			p.x = c.left;
			p.y = c.top;
			if (ClientToScreen(m_hTextWnd, &p))
			{
				c.left += p.x;
				c.right += p.x;
				c.top += p.y;
				c.bottom += p.y;
			}

			CleanUpVJStuff();
			if (!InitVJStuff(&c))
				return false;  // EXIT THE PLUGIN
		}
	}

	DoTime();
	AnalyzeNewSound(pWaveL, pWaveR);
	AlignWaves();

	DrawAndDisplay(0);

	EnforceMaxFPS();

	m_frame++;

	return true;
}

void CPluginShell::DrawAndDisplay(int redraw)
{
	int cx = m_vjd3d9_device ? m_nTextWndWidth  : m_lpDX->m_client_width;
	int cy = m_vjd3d9_device ? m_nTextWndHeight : m_lpDX->m_client_height;
	if (m_lpDDSText)
	{
		D3DSURFACE_DESC desc;
		if (D3D_OK == m_lpDDSText->GetLevelDesc(0, &desc))
		{
			cx = min(cx, (int)desc.Width);
			cy = min(cy, (int)desc.Height);
		}
	}
	m_upper_left_corner_y  = TEXT_MARGIN + GetCanvasMarginY();
	m_upper_right_corner_y = TEXT_MARGIN + GetCanvasMarginY();
	m_lower_left_corner_y  = cy - TEXT_MARGIN - GetCanvasMarginY();
	m_lower_right_corner_y = cy - TEXT_MARGIN - GetCanvasMarginY();
	m_left_edge            = TEXT_MARGIN + GetCanvasMarginX();
	m_right_edge           = cx - TEXT_MARGIN - GetCanvasMarginX();
	const int helpMarginX = m_vjd3d9_device ? 0 : GetCanvasMarginX();
	const int helpMarginY = m_vjd3d9_device ? 0 : GetCanvasMarginY();
	const RECT helpViewport{helpMarginX, helpMarginY, cx - helpMarginX, cy - helpMarginY};

	/*if (m_screenmode == DESKTOP || m_screenmode == FAKE_FULLSCREEN)
	{
	    // check if taskbar is above plugin window;
	    // if so, scoot text & icons out of the way.
	    //     [...should always be true for Desktop Mode,
	    //         but it's like this for code simplicity.]
	    int taskbar_is_above_plugin_window = 1;
	    HWND h = FindWindow("Shell_TrayWnd", NULL);
	    while (h) //(..shouldn't be very many windows to iterate through here)
	    {
	        h = GetWindow(h, GW_HWNDPREV);
	        if (h == GetPluginWindow())
	        {
	            taskbar_is_above_plugin_window = 0;
	            break;
	        }
	    }

	    if (taskbar_is_above_plugin_window)
	    {
	        // respect the taskbar area; make sure the text, desktop icons, etc.
	        // don't appear underneath it.
	        //m_upper_left_corner_y  += m_lpDX->m_monitor_work_rect.top - m_lpDX->m_monitor_rect.top;
	        //m_upper_right_corner_y += m_lpDX->m_monitor_work_rect.top - m_lpDX->m_monitor_rect.top;
	        //m_lower_left_corner_y  -= m_lpDX->m_monitor_rect.bottom - m_lpDX->m_monitor_work_rect.bottom;
	        //m_lower_right_corner_y -= m_lpDX->m_monitor_rect.bottom - m_lpDX->m_monitor_work_rect.bottom;
	        //m_left_edge  += m_lpDX->m_monitor_work_rect.left - m_lpDX->m_monitor_rect.left;
	        //m_right_edge -= m_lpDX->m_monitor_rect.right - m_lpDX->m_monitor_work_rect.right;
	        m_lpDX->UpdateMonitorWorkRect();
	        m_upper_left_corner_y  = max(m_upper_left_corner_y , m_lpDX->m_monitor_work_rect.top - m_lpDX->m_monitor_rect.top + TEXT_MARGIN + GetCanvasMarginY());
	        m_upper_right_corner_y = max(m_upper_right_corner_y, m_lpDX->m_monitor_work_rect.top - m_lpDX->m_monitor_rect.top + TEXT_MARGIN + GetCanvasMarginY());
	        m_lower_left_corner_y  = min(m_lower_left_corner_y , m_lpDX->m_client_height - (m_lpDX->m_monitor_rect.bottom - m_lpDX->m_monitor_work_rect.bottom) - TEXT_MARGIN - GetCanvasMarginY());
	        m_lower_right_corner_y = min(m_lower_right_corner_y, m_lpDX->m_client_height - (m_lpDX->m_monitor_rect.bottom - m_lpDX->m_monitor_work_rect.bottom) - TEXT_MARGIN - GetCanvasMarginY());
	        m_left_edge  = max(m_left_edge , m_lpDX->m_monitor_work_rect.left - m_lpDX->m_monitor_rect.left + TEXT_MARGIN + GetCanvasMarginX() );
	        m_right_edge = min(m_right_edge, m_lpDX->m_client_width - (m_lpDX->m_monitor_rect.right - m_lpDX->m_monitor_work_rect.right) - TEXT_MARGIN + GetCanvasMarginX());
	    }
	}*/

    if (g_plugin.m_bHdr)
    {
        std::wstring reason;
        const bool compatibleMode = !m_vjd3d9_device &&
            m_lpDX->m_client_width == m_lpDX->m_REAL_client_width &&
            m_lpDX->m_client_height == m_lpDX->m_REAL_client_height &&
            !g_plugin.TranspaMode;
        if (!compatibleMode || !g_plugin.m_hdr.Prepare(GetDevice(), GetPluginWindow(), reason))
        {
            g_plugin.m_bHdr = false;
            g_plugin.m_hdr.Reset();
            if (reason.empty()) reason = L"HDR is unavailable in this window mode. SDR output retained.";
            g_plugin.AddErrorNotif(reason.data());
        }
    }

    PollSdrPicker();
    std::wstring recordingStatus;
    bool recordingFailed = false;
    if (Recording::Poll(recordingStatus, recordingFailed)) {
        if (recordingFailed) g_plugin.AddErrorNotif(recordingStatus.data());
        else g_plugin.AddNotif(recordingStatus.data());
    }
    const bool recordFrame = Recording::FrameDue();
    // HDR changes only the display target. Warp feedback and blur keep their
    // original formats: changing their clipping changes preset dynamics.
    bool hdrFrame = g_plugin.m_hdr.Active() && g_plugin.m_hdr.BeginFrame(GetDevice());
    if (g_plugin.m_hdr.Active() && !hdrFrame)
    {
        g_plugin.m_bHdr = false;
        g_plugin.m_hdr.Reset();
    }

	bool sceneOpen = D3D_OK == m_lpDX->m_lpDevice->BeginScene();
	bool sceneFinished = false;
	if (sceneOpen)
	{
		MyRenderFn(redraw);

		// Spout and recording share the SDR backbuffer. Finish the scene before
		// copying it, then open another scene for the local UI.
		if (!hdrFrame && (g_plugin.bSpoutOut || recordFrame))
		{
			if (SUCCEEDED(m_lpDX->m_lpDevice->EndScene()))
            {
                if (recordFrame && g_plugin.m_spoutFrameReady) {
                    BeatDropText::ComPtr<IDirect3DSurface9> target;
                    GetDevice()->GetRenderTarget(0, &target.p);
                    Recording::Capture(GetDevice(), target.p, m_lpDX->m_REAL_client_width, m_lpDX->m_REAL_client_height, GetFps());
                }
                if (g_plugin.bSpoutOut) g_plugin.SendSpoutFrame(false);
            }
			sceneOpen = SUCCEEDED(m_lpDX->m_lpDevice->BeginScene());
		}
	}

	if (sceneOpen)
	{
		PrepareFor2DDrawing_B(GetDevice(), GetWidth(), GetHeight());

		if (!m_vjd3d9_device)   // In VJ mode, draw after BeginScene on the text device.
		{
			RenderHelp(GetDevice(), helpViewport);
			RenderBuiltInTextMsgs();
		}
		
		MyRenderUI(&m_upper_left_corner_y, &m_upper_right_corner_y, &m_lower_left_corner_y, &m_lower_right_corner_y, m_left_edge, m_right_edge);
		RenderPlaylist();

		if (!m_vjd3d9_device) m_text.DrawNow();

		sceneFinished = SUCCEEDED(m_lpDX->m_lpDevice->EndScene());
	}

    // Read back the requested HDR still after closing the scene.
    g_plugin.FinishHdrScreenshot(hdrFrame && sceneFinished);

    // Use the pre-UI exports for HDR recording and Spout.
    if (hdrFrame && sceneFinished)
    {
        if (recordFrame && g_plugin.m_spoutFrameReady) {
            BeatDropText::ComPtr<IDirect3DSurface9> target;
            g_plugin.m_hdr.GetRecordingExport(&target.p);
            Recording::Capture(GetDevice(), target.p, 0, 0, GetFps());
        }
        g_plugin.SendSpoutFrame(true);
    }

    if (hdrFrame && (!sceneFinished || !g_plugin.m_hdr.EndFrame(GetDevice())))
    {
        g_plugin.m_bHdr = false;
        g_plugin.m_hdr.Reset();
    }

	// VJ Mode:
	if (m_vj_mode && m_vjd3d9_device && !m_hidden_textwnd && D3D_OK==m_vjd3d9_device->BeginScene())
	{
		if (!m_lpDDSText || m_bClearVJWindow)
			m_vjd3d9_device->Clear(0, 0, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);

		m_bClearVJWindow = false;
		// note: when using debug DX runtime, textwnd will flash red/green after frame 4, if no text is drawn on a frame!

		RenderBuiltInTextMsgs();

		PrepareFor2DDrawing_B(m_vjd3d9_device, m_nTextWndWidth, m_nTextWndHeight);

		RenderHelp(m_vjd3d9_device, helpViewport);
		m_text.DrawNow();

		m_vjd3d9_device->EndScene();
	}

    bool hdrHandledFrame = false;
    if (g_plugin.m_hdr.Active())
    {
        std::wstring reason;
        hdrHandledFrame = g_plugin.m_hdr.Present(GetDevice(), reason);
        if (!hdrHandledFrame)
        {
            g_plugin.m_bHdr = false;
            if (!reason.empty()) g_plugin.AddErrorNotif(reason.data());
        }
    }

    if (!hdrHandledFrame)
    {
        RECT src, dst;
        const RECT* sourceRect = nullptr;
        const RECT* destinationRect = nullptr;
        if (m_lpDX->m_client_width != m_lpDX->m_REAL_client_width || m_lpDX->m_client_height != m_lpDX->m_REAL_client_height)
        {
            const int realWidth = m_lpDX->m_REAL_client_width;
            const int realHeight = m_lpDX->m_REAL_client_height;
            const int extraWidth = m_lpDX->m_client_width - realWidth;
            const int extraHeight = m_lpDX->m_client_height - realHeight;
            SetRect(&src, extraWidth/2, extraHeight/2, extraWidth/2 + realWidth, extraHeight/2 + realHeight);
            SetRect(&dst, 0, 0, realWidth, realHeight);
            sourceRect = &src;
            destinationRect = &dst;
        }

        g_plugin.m_hdr.FinishSdrTransition();
        m_lpDX->m_lpDevice->Present(sourceRect, destinationRect, nullptr, nullptr);
    }

	if (m_vjd3d9_device && !m_hidden_textwnd)
		m_vjd3d9_device->Present(NULL,NULL,NULL,NULL);

}

void CPluginShell::EnforceMaxFPS()
{
	int max_fps = m_max_fps_w;

	if (max_fps <= 0)
		return;

	float fps_lo = (float)max_fps;
	float fps_hi = (float)max_fps;

	if (m_save_cpu)
	{
		// Find the optimal lo/hi bounds for the fps
		// that will result in a maximum difference,
		// in the time for a single frame, of 0.003 seconds -
		// the assumed granularity for Sleep(1) -

		// Using this range of acceptable fps
		// will allow us to do (sloppy) fps limiting
		// using only Sleep(1), and never the
		// second half of it: Sleep(0) in a tight loop,
		// which sucks up the CPU (whereas Sleep(1)
		// leaves it idle).

		// The original equation:
		//   1/(max_fps*t1) = 1/(max*fps/t1) - 0.003
		// where:
		//   t1 > 0
		//   max_fps*t1 is the upper range for fps
		//   max_fps/t1 is the lower range for fps

		float a = 1;
		float b = -0.003f * max_fps;
		float c = -1.0f;
		float det = b*b - 4*a*c;
		if (det>0)
		{
			float t1 = (-b + sqrtf(det)) / (2*a);
			//float t2 = (-b - sqrtf(det)) / (2*a);

			if (t1 > 1.0f)
			{
				fps_lo = max_fps / t1;
				fps_hi = max_fps * t1;
				// verify: now [1.0f/fps_lo - 1.0f/fps_hi] should equal 0.003 seconds.
				// note: allowing tolerance to go beyond these values for
				// fps_lo and fps_hi would gain nothing.
			}
		}
	}

	if (m_high_perf_timer_freq.QuadPart > 0)
	{
		LARGE_INTEGER t;
		QueryPerformanceCounter(&t);

		if (m_prev_end_of_frame.QuadPart != 0)
		{
			int ticks_to_wait_lo = (int)((float)m_high_perf_timer_freq.QuadPart / (float)fps_hi);
			int ticks_to_wait_hi = (int)((float)m_high_perf_timer_freq.QuadPart / (float)fps_lo);
			int done = 0;
			int loops = 0;
			do
			{
				QueryPerformanceCounter(&t);

				__int64 t2 = t.QuadPart - m_prev_end_of_frame.QuadPart;
				if (t2 > 2147483000)
					done = 1;
				if (t.QuadPart < m_prev_end_of_frame.QuadPart)    // time wrap
					done = 1;

				// this is sloppy - if your freq. is high, this can overflow (to a (-) int) in just a few minutes
				// but it's ok, we have protection for that above.
				int ticks_passed = (int)(t.QuadPart - m_prev_end_of_frame.QuadPart);
				if (ticks_passed >= ticks_to_wait_lo)
					done = 1;

				if (!done)
				{
					// if > 0.01s left, do Sleep(1), which will actually sleep some
					//   steady amount of up to 3 ms (depending on the OS),
					//   and do so in a nice way (cpu meter drops; laptop battery spared).
					// otherwise, do a few Sleep(0)'s, which just give up the timeslice,
					//   but don't really save cpu or battery, but do pass a tiny
					//   amount of time.

					//if (ticks_left > (int)m_high_perf_timer_freq.QuadPart/500)
					if (ticks_to_wait_hi - ticks_passed > (int)m_high_perf_timer_freq.QuadPart/100)
						Sleep(5);
					else if (ticks_to_wait_hi - ticks_passed > (int)m_high_perf_timer_freq.QuadPart/1000)
						Sleep(1);
					else
						for (int i=0; i<10; i++)
							Sleep(0);  // causes thread to give up its timeslice
				}
			}
			while (!done);
		}

		m_prev_end_of_frame = t;
	}
	else
	{
		Sleep(1000/max_fps);
	}
}

void CPluginShell::DoTime()
{
	if (m_frame==0)
	{
		m_fps = 60;
		m_time = 0;
		m_time_hist_pos = 0;
	}

	double new_raw_time;
	float elapsed;

	if (m_high_perf_timer_freq.QuadPart != 0)
	{
		// get high-precision time
		// precision: usually from 1..6 us (MICROseconds), depending on the cpu speed.
		// (higher cpu speeds tend to have better precision here)
		LARGE_INTEGER t;
		if (!QueryPerformanceCounter(&t))
		{
			m_high_perf_timer_freq.QuadPart = 0;   // something went wrong (exception thrown) -> revert to crappy timer
		}
		else
		{
			new_raw_time = (double)t.QuadPart;
			elapsed = (float)((new_raw_time - m_last_raw_time)/(double)m_high_perf_timer_freq.QuadPart);
		}
	}

	if (m_high_perf_timer_freq.QuadPart == 0)
	{
		// get low-precision time
		// precision: usually 1 ms (MILLIsecond) for win98, and 10 ms for win2k.
		new_raw_time = (double)(timeGetTime()*0.001);
		elapsed = (float)(new_raw_time - m_last_raw_time);
	}

	m_last_raw_time = new_raw_time;
	int slots_to_look_back = (m_high_perf_timer_freq.QuadPart==0) ? TIME_HIST_SLOTS : TIME_HIST_SLOTS/2;

	m_time += 1.0f/m_fps;
	if (m_time >= m_dTimeVariableResetDelay)
		ResetTimeVariable(); // Reset the time variable after 250000 seconds.

	if ((GetKeyState(VK_CONTROL) & 0x8000) && (GetKeyState('T') & 0x8000))
		ResetTimeVariable();

	// timekeeping goals:
	//    1. keep 'm_time' increasing SMOOTHLY: (smooth animation depends on it)
	//          m_time += 1.0f/m_fps;     // where m_fps is a bit damped
	//    2. keep m_time_hist[] 100% accurate (except for filtering out pauses),
	//       so that when we look take the difference between two entries,
	//       we get the real amount of time that passed between those 2 frames.
	//          m_time_hist[i] = m_last_raw_time + elapsed_corrected;

	if (m_frame > TIME_HIST_SLOTS)
	{
		if (m_fps < 60.0f)
			slots_to_look_back = (int)(slots_to_look_back*(0.1f + 0.9f*(m_fps/60.0f)));

		if (elapsed > 5.0f/m_fps || elapsed > 1.0f || elapsed < 0)
			elapsed = 1.0f / 30.0f;

		float old_hist_time = m_time_hist[(m_time_hist_pos - slots_to_look_back + TIME_HIST_SLOTS) % TIME_HIST_SLOTS];
		float new_hist_time = m_time_hist[(m_time_hist_pos - 1 + TIME_HIST_SLOTS) % TIME_HIST_SLOTS]
		                      + elapsed;

		m_time_hist[m_time_hist_pos] = new_hist_time;
		m_time_hist_pos = (m_time_hist_pos+1) % TIME_HIST_SLOTS;

		float new_fps = slots_to_look_back / (float)(new_hist_time - old_hist_time);
		float damping = (m_high_perf_timer_freq.QuadPart==0) ? 0.93f : 0.87f;

		// damp heavily, so that crappy timer precision doesn't make animation jerky
		if (fabsf(m_fps - new_fps) > 3.0f)
			m_fps = new_fps;
		else
			m_fps = damping*m_fps + (1-damping)*new_fps;
	}
	else
	{
		float damping = (m_high_perf_timer_freq.QuadPart==0) ? 0.8f : 0.6f;

		if (m_frame < 2)
			elapsed = 1.0f / 30.0f;
		else if (elapsed > 1.0f || elapsed < 0)
			elapsed = 1.0f / m_fps;

		float old_hist_time = m_time_hist[0];
		float new_hist_time = m_time_hist[(m_time_hist_pos - 1 + TIME_HIST_SLOTS) % TIME_HIST_SLOTS]
		                      + elapsed;

		m_time_hist[m_time_hist_pos] = new_hist_time;
		m_time_hist_pos = (m_time_hist_pos+1) % TIME_HIST_SLOTS;

		if (m_frame > 0)
		{
			float new_fps = (m_frame) / (new_hist_time - old_hist_time);
			m_fps = damping*m_fps + (1-damping)*new_fps;
		}
	}
}

void CPluginShell::AnalyzeNewSound(unsigned char *pWaveL, unsigned char *pWaveR)
{
	// we get 576 samples in from winamp.
	// the output of the fft has 'num_frequencies' samples,
	//   and represents the frequency range 0 hz - 22,050 hz.
	// usually, plugins only use half of this output (the range 0 hz - 11,025 hz),
	//   since >10 khz doesn't usually contribute much.

	int i;

	float temp_wave[2][576];

	int old_i = 0;
	for (i=0; i<576; i++)
	{
		m_sound.fWaveform[0][i] = (float)((pWaveL[i] ^ 128) - 128);
		m_sound.fWaveform[1][i] = (float)((pWaveR[i] ^ 128) - 128);

		// simulating single frequencies from 200 to 11,025 Hz:
		//float freq = 1.0f + 11050*(GetFrame() % 100)*0.01f;
		//m_sound.fWaveform[0][i] = 10*sinf(i*freq*6.28f/44100.0f);

		// damp the input into the FFT a bit, to reduce high-frequency noise:
		temp_wave[0][i] = 0.5f*(m_sound.fWaveform[0][i] + m_sound.fWaveform[0][old_i]);
		temp_wave[1][i] = 0.5f*(m_sound.fWaveform[1][i] + m_sound.fWaveform[1][old_i]);
		old_i = i;
	}

	m_fftobj.time_to_frequency_domain(temp_wave[0], m_sound.fSpectrum[0]);
	m_fftobj.time_to_frequency_domain(temp_wave[1], m_sound.fSpectrum[1]);

	// sum (left channel) spectrum up into 3 bands
	// [note: the new ranges do it so that the 3 bands are equally spaced, pitch-wise]
	float min_freq = 20.0f;
	float max_freq = 20000.0f;
	float net_octaves = (logf(max_freq/min_freq) / logf(2.0f));     // 5.7846348455575205777914165223593
	float octaves_per_band = net_octaves / 3.0f;                    // 1.9282116151858401925971388407864
	float mult = powf(2.0f, octaves_per_band); // each band's highest freq. divided by its lowest freq.; 3.805831305510122517035102576162
	// [to verify: min_freq * mult * mult * mult should equal max_freq.]
	for (int ch=0; ch<2; ch++)
	{
		for (i=0; i<3; i++)
		{
			// old guesswork code for this:
			//   float exp = 2.1f;
			//   int start = (int)(NUM_FREQUENCIES*0.5f*powf(i/3.0f, exp));
			//   int end   = (int)(NUM_FREQUENCIES*0.5f*powf((i+1)/3.0f, exp));
			// results:
			//          old range:      new range (ideal):
			//   bass:  0-1097          200-761
			//   mids:  1097-4705       761-2897
			//   treb:  4705-11025      2897-11025
			int start = (int)(NUM_FREQUENCIES * min_freq*powf(mult, (float)i)/max_freq);
			int end   = (int)(NUM_FREQUENCIES * min_freq*powf(mult, (float)(i+1))/max_freq);
			if (start < 0) start = 0;
			if (end > NUM_FREQUENCIES) end = NUM_FREQUENCIES;

			m_sound.imm[ch][i] = 0;
			for (int j=start; j<end; j++)
				m_sound.imm[ch][i] += m_sound.fSpectrum[ch][j];
			m_sound.imm[ch][i] /= (float)(end-start);
		}
	}

	// multiply by long-term, empirically-determined inverse averages:
	// (for a trial of 244 songs, 10 seconds each, somewhere in the 2nd or 3rd minute,
	//  the average levels were: 0.326781557	0.38087377	0.199888934
	for (ch=0; ch<2; ch++)
	{
		m_sound.imm[ch][0] /= 0.326781557f;//0.270f;
		m_sound.imm[ch][1] /= 0.380873770f;//0.343f;
		m_sound.imm[ch][2] /= 0.199888934f;//0.295f;
	}

	// do temporal blending to create attenuated and super-attenuated versions
	for (ch=0; ch<2; ch++)
	{
		for (i=0; i<3; i++)
		{
			// m_sound.avg[i]
			{
				float avg_mix;
				if (m_sound.imm[ch][i] > m_sound.avg[ch][i])
					avg_mix = AdjustRateToFPS(0.2f, 14.0f, m_fps);
				else
					avg_mix = AdjustRateToFPS(0.5f, 14.0f, m_fps);
				m_sound.avg[ch][i] = m_sound.avg[ch][i]*avg_mix + m_sound.imm[ch][i]*(1-avg_mix);
			}

			// m_sound.med_avg[i]
			// m_sound.long_avg[i]
			{
				float med_mix  = 0.91f;//0.800f + 0.11f*powf(t, 0.4f);    // primarily used for velocity_damping
				float long_mix = 0.96f;//0.800f + 0.16f*powf(t, 0.2f);    // primarily used for smoke plumes
				med_mix  = AdjustRateToFPS(med_mix, 14.0f, m_fps);
				long_mix = AdjustRateToFPS(long_mix, 14.0f, m_fps);
				m_sound.med_avg[ch][i]  =  m_sound.med_avg[ch][i]*(med_mix) + m_sound.imm[ch][i]*(1-med_mix);
				m_sound.long_avg[ch][i] = m_sound.long_avg[ch][i]*(long_mix) + m_sound.imm[ch][i]*(1-long_mix);
			}
		}
	}
}

void CPluginShell::PrepareFor2DDrawing_B(IDirect3DDevice9 *pDevice, int w, int h)
{
	// New 2D drawing area will have x,y coords in the range <-1,-1> .. <1,1>
	//         +--------+ Y=-1
	//         |        |
	//         | screen |             Z=0: front of scene
	//         |        |             Z=1: back of scene
	//         +--------+ Y=1
	//       X=-1      X=1
	// NOTE: After calling this, be sure to then call (at least):
	//  1. SetVertexShader()
	//  2. SetTexture(), if you need it
	// before rendering primitives!
	// Also, be sure your sprites have a z coordinate of 0.

	pDevice->SetRenderState(D3DRS_ZENABLE, TRUE);
	pDevice->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
	pDevice->SetRenderState(D3DRS_ZFUNC,     D3DCMP_LESSEQUAL);
	pDevice->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
	pDevice->SetRenderState(D3DRS_FILLMODE,  D3DFILL_SOLID);
	pDevice->SetRenderState(D3DRS_FOGENABLE, FALSE);
	pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
	pDevice->SetRenderState(D3DRS_CLIPPING, TRUE);
	pDevice->SetRenderState(D3DRS_LIGHTING, FALSE);
	pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
	pDevice->SetRenderState(D3DRS_LOCALVIEWER, FALSE);
	pDevice->SetRenderState(D3DRS_COLORVERTEX, TRUE);

	pDevice->SetTexture(0, NULL);
	pDevice->SetTexture(1, NULL);
	pDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);//D3DTEXF_LINEAR);
	pDevice->SetSamplerState(1, D3DSAMP_MAGFILTER, D3DTEXF_POINT);//D3DTEXF_LINEAR);
	pDevice->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	pDevice->SetTextureStageState(1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
	pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
	pDevice->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_CURRENT);
	pDevice->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);

	pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
	pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
	pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);

	pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);

	// set up for 2D drawing:
	{
		D3DXMATRIX Ortho2D;
		D3DXMATRIX Identity;

		D3DXMatrixOrthoLH(&Ortho2D, (float)w, (float)h, 0.0f, 1.0f);
		D3DXMatrixIdentity(&Identity);

		pDevice->SetTransform(D3DTS_PROJECTION, &Ortho2D);
		pDevice->SetTransform(D3DTS_WORLD, &Identity);
		pDevice->SetTransform(D3DTS_VIEW, &Identity);
	}
}

void CPluginShell::DrawDarkTranslucentBox(RECT* pr)
{
	// 'pr' is the rectangle that some text will occupy;
	// a black box will be drawn around it, plus a bit of extra margin space.

	if (m_vjd3d9_device)
		return;

	m_lpDX->m_lpDevice->SetVertexShader(NULL);
	m_lpDX->m_lpDevice->SetPixelShader(NULL);
	m_lpDX->m_lpDevice->SetFVF(SIMPLE_VERTEX_FORMAT);
	m_lpDX->m_lpDevice->SetTexture(0, NULL);

	m_lpDX->m_lpDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
	m_lpDX->m_lpDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
	m_lpDX->m_lpDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);

	m_lpDX->m_lpDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	m_lpDX->m_lpDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
	m_lpDX->m_lpDevice->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
	m_lpDX->m_lpDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
	m_lpDX->m_lpDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);

	// set up a quad
	SIMPLEVERTEX verts[4];
	for (int i=0; i<4; i++)
	{
		verts[i].x = (i%2==0) ? (float)(-m_lpDX->m_client_width /2  + pr->left)  :
		             (float)(-m_lpDX->m_client_width /2  + pr->right);
		verts[i].y = (i/2==0) ? (float)-(-m_lpDX->m_client_height/2 + pr->bottom)  :
		             (float)-(-m_lpDX->m_client_height/2 + pr->top);
		verts[i].z = 0;
		verts[i].Diffuse = 0xD0000000;
	}

	m_lpDX->m_lpDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, verts, sizeof(SIMPLEVERTEX));

	// undo unusual state changes:
	m_lpDX->m_lpDevice->SetRenderState(D3DRS_ZENABLE, TRUE);
	m_lpDX->m_lpDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
}

namespace
{
    std::wstring LoadHelpText(HINSTANCE instance)
    {
        for (const auto id : {IDR_TEXT2, IDR_TEXT1})
        {
            const auto resource = FindResourceW(instance, MAKEINTRESOURCEW(id), L"TEXT");
            if (!resource) continue;
            const auto size = SizeofResource(instance, resource);
            const auto bytes = static_cast<const char*>(LockResource(LoadResource(instance, resource)));
            if (!bytes || !size) continue;
            if (id == IDR_TEXT2)
            {
                const auto text = reinterpret_cast<const wchar_t*>(bytes);
                std::wstring result(text, size / sizeof(wchar_t));
                if (!result.empty() && result.front() == 0xfeff) result.erase(0, 1);
                const auto terminator = result.find(L'\0');
                if (terminator != result.npos) result.resize(terminator);
                return result;
            }
            const auto count = MultiByteToWideChar(CP_ACP, 0, bytes, size, nullptr, 0);
            std::wstring result(count, L'\0');
            if (count) MultiByteToWideChar(CP_ACP, 0, bytes, size, result.data(), count);
            const auto terminator = result.find(L'\0');
            if (terminator != result.npos) result.resize(terminator);
            return result;
        }
        return {};
    }

}

void CPluginShell::RenderHelp(IDirect3DDevice9* device, RECT viewport)
{
    auto* font = m_d3dx_font[HELPSCREEN_FONT];
    if (!m_show_help || !device || !font) return;
    D3DVIEWPORT9 target{};
    if (FAILED(device->GetViewport(&target))) return;
    const RECT actual{static_cast<LONG>(target.X), static_cast<LONG>(target.Y),
        static_cast<LONG>(target.X + target.Width), static_cast<LONG>(target.Y + target.Height)};
    if (!IntersectRect(&viewport, &viewport, &actual)) return;

    const int width = viewport.right - viewport.left, height = viewport.bottom - viewport.top;
    const int padding = (std::clamp)((std::min)(width, height) / 35, 2, 12);
    const int bodyWidth = width - 3 * padding;
    if (bodyWidth <= 0) return;

    const bool reflow = width != m_helpLayoutWidth || height != m_helpLayoutHeight;
    if (reflow || m_helpFormattedPage != m_helpPage || !m_helpTexture)
    {
        // Use the same font and sampling scale for layout and painting.
        const bool antialias = m_fontinfo[HELPSCREEN_FONT].bAntiAliased;
        const int scale = !antialias ? 1 :
            (static_cast<size_t>(width) * height <= 2000000 ? 3 : 2);
        BeatDropText::Canvas metricsCanvas(font, 0, 0, scale);
        TEXTMETRICW metrics{};
        if (!metricsCanvas.Valid() || !GetTextMetricsW(metricsCanvas.dc, &metrics)) return;
        const auto measure = [&metricsCanvas, scale](std::wstring_view text) -> int
        {
            if (text.empty()) return 0;
            RECT bounds{0, 0, 32767, 1024};
            ::DrawTextW(metricsCanvas.dc, text.data(), static_cast<int>(text.size()), &bounds,
                DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
            return (bounds.right + scale - 1) / scale;
        };

        if (reflow)
        {
            if (m_helpSections.empty()) m_helpSections = BeatDropHelp::Parse(LoadHelpText(GetInstance()));
            const int lineHeight = metrics.tmHeight + metrics.tmExternalLeading;
            m_helpRowHeight = (lineHeight + scale - 1) / scale + 1;
            const int rows = (height - 3 * padding) / m_helpRowHeight;
            if (rows <= 0 || measure(L"M") > bodyWidth) return;

            m_helpHeader = rows >= 2;
            const auto footerBudget = static_cast<size_t>((rows - m_helpHeader) / 2);
            const auto docs = BeatDropHelp::Wrap(
                L"--- for more information, please read these from docs folder. ---", bodyWidth, measure);
            const auto paginate = [&]
            {
                m_helpFooter.insert(m_helpFooter.end(), docs.begin(), docs.end());
                if (m_helpFooter.size() > footerBudget)
                {
                    m_helpFooter.resize(footerBudget);
                    if (!m_helpFooter.empty()) m_helpFooter.back() += L" ...";
                }
                return BeatDropHelp::Paginate(m_helpSections, bodyWidth,
                    rows - m_helpHeader - m_helpFooter.size(), measure(L"    "), measure);
            };

            const bool hadPage = m_helpPage < m_helpPages.size();
            const auto section = hadPage ? m_helpPages[m_helpPage].section : 0;
            const auto entry = hadPage ? m_helpPages[m_helpPage].firstEntry : 0;
            m_helpFooter.clear();
            m_helpPages = paginate();
            if (m_helpPages.size() > 1 && footerBudget)
            {
                std::wstring_view tip = L"TIP: Left/Right arrow keys or mouse wheel browse pages.   Esc closes help.";
                if (measure(tip) > bodyWidth) tip = L"TIP: Left/Right arrow keys or mouse wheel browse pages.";
                if (measure(tip) > bodyWidth) tip = L"Left/Right or mouse wheel to browse.";
                m_helpFooter = BeatDropHelp::Wrap(tip, bodyWidth, measure);
                m_helpPages = paginate();
            }
            m_helpPage = 0;
            for (size_t i = 0; hadPage && i < m_helpPages.size(); ++i)
            {
                const auto& page = m_helpPages[i];
                if (page.section > section || (page.section == section && page.firstEntry > entry)) break;
                m_helpPage = i;
                if (page.section == section && page.firstEntry == entry) break;
            }
            m_helpLayoutWidth = width;
            m_helpLayoutHeight = height;
            m_helpFormattedPage = static_cast<size_t>(-1);
        }
        if (m_helpPages.empty()) return;

        const auto& page = m_helpPages[m_helpPage];
        std::wstring heading;
        if (m_helpHeader)
        {
            const auto& topic = m_helpSections[page.section].title;
            heading = topic + L":";
            if (m_helpPages.size() > 1)
            {
                const auto number = std::to_wstring(m_helpPage + 1) + L"/" + std::to_wstring(m_helpPages.size());
                heading += L"   Page " + number;
                if (measure(heading) > bodyWidth) heading = L"Page " + number + L"   " + topic;
            }
        }
        int textWidth = measure(heading);
        for (const auto& row : page.lines)
        {
            if (!row.key.empty())
                textWidth = (std::max)(textWidth, page.keyOffset + measure(row.key));
            if (!row.description.empty())
                textWidth = (std::max)(textWidth, page.descriptionOffset + measure(row.description));
        }
        for (const auto& line : m_helpFooter) textWidth = (std::max)(textWidth, measure(line));

        // Keep a little room for italic overhang while fitting the entire panel to the viewport.
        const int contentWidth = (std::min)(bodyWidth, textWidth);
        const int textureWidth = contentWidth + 2 * padding;
        const int textureHeight = 2 * padding + m_helpRowHeight *
            static_cast<int>(m_helpHeader + page.lines.size() + m_helpFooter.size());
        BeatDropText::ComPtr<IDirect3DTexture9> texture;
        if (FAILED(device->CreateTexture(textureWidth, textureHeight, 1, 0,
            D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &texture.p, nullptr))) return;
        D3DSURFACE_DESC desc{};
        if (FAILED(texture.p->GetLevelDesc(0, &desc))) return;
        BeatDropText::Canvas canvas(font, desc.Width * scale, desc.Height * scale, scale);
        if (!canvas.Valid() || !canvas.pixels) return;

        const auto paint = [&canvas, contentWidth, padding, scale, this](const std::wstring& text, int x, int y)
        {
            if (text.empty()) return;
            RECT row{(padding + x) * scale, y * scale,
                (padding + contentWidth) * scale, (y + m_helpRowHeight) * scale};
            ::DrawTextW(canvas.dc, text.c_str(), static_cast<int>(text.size()), &row,
                DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        };
        paint(heading, 0, padding);
        int y = padding + m_helpHeader * m_helpRowHeight;
        for (const auto& row : page.lines)
        {
            paint(row.key, page.keyOffset, y);
            paint(row.description, page.descriptionOffset, y);
            y += m_helpRowHeight;
        }
        for (const auto& line : m_helpFooter)
        {
            paint(line, 0, y);
            y += m_helpRowHeight;
        }

        // Composite the background with the text so they share the same screen-space bounds.
        const DWORD backdropAlpha = m_vjd3d9_device ? 0 : 0xD0;
        if (!BeatDropText::UploadMask(device, texture.p, canvas, desc, 0xFFFFFFFF, scale, backdropAlpha)) return;
        std::swap(m_helpTexture, texture.p);
        m_helpTextureSize = {textureWidth, textureHeight};
        m_helpFormattedPage = m_helpPage;
    }

    const LONG left = viewport.left + padding, top = viewport.top + padding;
    const RECT area{left, top, left + m_helpTextureSize.cx, top + m_helpTextureSize.cy};
    BeatDropText::DrawTexture(device, m_helpTexture, area, D3DTEXF_POINT);
}

void CPluginShell::RenderBuiltInTextMsgs()
{
	int _show_press_f1_NOW = (m_show_press_f1_msg && m_time < PRESS_F1_DUR);
	{
		RECT r;

		// render 'Press F1 for Help' message in lower-right corner:
		if (_show_press_f1_NOW)
		{
			//DeepSeek & Incubo_ - New Press F1 for Help Animation
			int dx;
			if (m_time < 0.75f) {
				// Phase 1: Exponential ease-in (0s to 0.75s)
				float t = m_time / 0.75f;
				dx = (int)(PRESS_F1_MAX_DX * (1 - log10f(1.0f + t * (PRESS_F1_LOG_BASE - 1.0f)))*1.5); //Tweak
			}
			else if (m_time <= 4.25f) {
				// Phase 2: Stationary (0.75s to 4.25s)
				dx = 0; // Tweak
			}
			else {
				// Phase 3: Exponential ease-out (4.25s to 5s)
				float t = (m_time - 4.25f) / 0.75f;
				dx = (int)(PRESS_F1_MAX_DX * powf(t, PRESS_F1_EXP/1.5)); //Tweak
			}

			SetRect(&r, m_left_edge, m_lower_right_corner_y - GetFontHeight(DECORATIVE_FONT), m_right_edge + dx, m_lower_right_corner_y);
			m_lower_right_corner_y -= BeatDropText::Draw(m_d3dx_font[DECORATIVE_FONT], wasabiApiLangString(IDS_PRESS_F1_MSG), -1, &r, DT_RIGHT, 0xFFFFFFFF);
		}
	}
}

void CPluginShell::RenderPlaylist()
{
	// draw playlist:
	if (m_show_playlist)
	{
		RECT r;
        int nSongs = 0;  //SendMessage(m_hWndWinamp, WM_USER, 0, 124);
        int now_playing = 0; // SendMessage(m_hWndWinamp, WM_USER, 0, 125);

		if (nSongs <= 0)
		{
			m_show_playlist = 0;
		}
		else
		{
			int playlist_vert_pixels = m_lower_left_corner_y - m_upper_left_corner_y;
			int disp_lines  = min(MAX_SONGS_PER_PAGE, (playlist_vert_pixels - PLAYLIST_INNER_MARGIN*2) / GetFontHeight(PLAYLIST_FONT));
			int total_pages = (nSongs) / disp_lines;

			if (disp_lines<=0)
				return;

			// apply PgUp/PgDn keypresses since last time
			m_playlist_pos -= m_playlist_pageups * disp_lines;
			m_playlist_pageups = 0;

			if (m_playlist_pos < 0)
				m_playlist_pos = 0;
			if (m_playlist_pos >= nSongs)
				m_playlist_pos = nSongs-1;

			// NOTE: 'dwFlags' is used for both DDRAW and DX9
			DWORD dwFlags   = DT_SINGLELINE;// | DT_NOPREFIX | DT_WORD_ELLIPSIS;
			DWORD color;

			int cur_page    = (m_playlist_pos) / disp_lines;
			int cur_line    = (m_playlist_pos + disp_lines - 1) % disp_lines;
			int new_top_idx = cur_page * disp_lines;
			int new_btm_idx = new_top_idx + disp_lines;
			wchar_t buf[1024] = {0};

			// ask winamp for the song names, but DO IT BEFORE getting the DC,
			// otherwise vaio will crash (~DDRAW port).
			if (m_playlist_top_idx != new_top_idx ||
			    m_playlist_btm_idx != new_btm_idx)
			{
				for (int i=0; i<disp_lines; i++)
				{
					int j = new_top_idx + i;
					if (j < nSongs)
					{
						// clip max len. of song name to 240 chars, to prevent overflows
						//lstrcpynW(buf, (wchar_t*)SendMessage(m_hWndWinamp, WM_USER, j, IPC_GETPLAYLISTTITLEW), 240);
						//wsprintfW(m_playlist[i], L"%d. %s ", j+1, buf);  // leave an extra space @ end, so italicized fonts don't get clipped
					}
				}
			}

			// update playlist cache, if necessary:
			if (m_playlist_top_idx != new_top_idx ||
			    m_playlist_btm_idx != new_btm_idx)
			{
				m_playlist_top_idx = new_top_idx;
				m_playlist_btm_idx = new_btm_idx;
				m_playlist_width_pixels = 0;

				int max_w = min(m_right_edge - m_left_edge, m_lpDX->m_client_width - TEXT_MARGIN*2 - PLAYLIST_INNER_MARGIN*2);

				for (int i=0; i<disp_lines; i++)
				{
					int j = new_top_idx + i;
					if (j < nSongs)
					{
						// clip max len. of song name to 240 chars, to prevent overflows
						//strcpy(buf, (char*)SendMessage(m_hWndWinamp, WM_USER, j, 212));
						//buf[240] = 0;
						//sprintf(m_playlist[i], "%d. %s ", j+1, buf);  // leave an extra space @ end, so italicized fonts don't get clipped

						SetRect(&r, 0, 0, max_w, 1024);
						BeatDropText::Draw(m_d3dx_font[PLAYLIST_FONT], m_playlist[i], -1, &r, dwFlags | DT_CALCRECT, 0xFFFFFFFF);
						int w = r.right-r.left;
						if (w>0)
							m_playlist_width_pixels = max(m_playlist_width_pixels, w);
					}
					else
					{
						m_playlist[i][0] = 0;
					}
				}

				if (m_playlist_width_pixels == 0 ||
				    m_playlist_width_pixels > max_w)
					m_playlist_width_pixels = max_w;
			}

			int start = max(0, (cur_page)*disp_lines);
			int end   = min(nSongs, (cur_page+1)*disp_lines);

			// draw dark box around where the playlist will go:

			RECT r;
			r.top    = m_upper_left_corner_y;
			r.left   = m_left_edge;
			r.right  = m_left_edge + m_playlist_width_pixels + PLAYLIST_INNER_MARGIN*2;
			r.bottom = m_upper_left_corner_y + (end-start)*GetFontHeight(PLAYLIST_FONT) + PLAYLIST_INNER_MARGIN*2;
			DrawDarkTranslucentBox(&r);

			//m_d3dx_font[PLAYLIST_FONT]->Begin();

			// draw playlist text
			int y = m_upper_left_corner_y + PLAYLIST_INNER_MARGIN;
			for (int i=start; i<end; i++)
			{
				SetRect(&r, m_left_edge + PLAYLIST_INNER_MARGIN, y, m_left_edge + PLAYLIST_INNER_MARGIN + m_playlist_width_pixels, y + GetFontHeight(PLAYLIST_FONT));

				if (m_lpDX->GetBitDepth() == 8)
					color = (i==m_playlist_pos) ?
					        (i==now_playing ? 0xFFFFFFFF : 0xFFFFFFFF) :
							        (i==now_playing ? 0xFFFFFFFF : 0xFF707070);
				else
					color = (i==m_playlist_pos) ?
					        (i==now_playing ? PLAYLIST_COLOR_BOTH : PLAYLIST_COLOR_HILITE_TRACK) :
							        (i==now_playing ? PLAYLIST_COLOR_PLAYING_TRACK : PLAYLIST_COLOR_NORMAL);

				y += BeatDropText::Draw(m_d3dx_font[PLAYLIST_FONT], m_playlist[i-start], -1, &r, dwFlags, color);
			}

			//m_d3dx_font[PLAYLIST_FONT]->End();
		}
	}
}

void CPluginShell::SuggestHowToFreeSomeMem()
{
	// This function is called when the plugin runs out of video memory;
	//   it lets you show a messagebox to the user so you can (intelligently)
	//   suggest how to free up some video memory, based on what settings
	//   they've chosen.

	wchar_t str[1024];

	if (m_lpDX->m_current_mode.multisamp != D3DMULTISAMPLE_NONE)
	{
		wasabiApiLangString(IDS_TO_FREE_UP_SOME_MEMORY_RESTART_WINAMP_THEN_GO_TO_CONFIG, str, 2048);
	}
    else
    {
        wasabiApiLangString(IDS_TO_FREE_UP_VIDEO_MEMORY, str, 2048);
    }

	MessageBoxW(m_lpDX->GetHwnd(), str, wasabiApiLangString(IDS_MILKDROP_SUGGESTION), MB_OK|MB_SETFOREGROUND|MB_TOPMOST);
}

LRESULT CALLBACK CPluginShell::WindowProc(HWND hWnd, unsigned uMsg, WPARAM wParam, LPARAM lParam)
{
	//if (uMsg==WM_GETDLGCODE)
	//    return DLGC_WANTALLKEYS|DLGC_WANTCHARS|DLGC_WANTMESSAGE;    // this tells the embedwnd that we want keypresses to flow through to our client wnd.

	if (uMsg == WM_CREATE)
	{
		CREATESTRUCT *create = (CREATESTRUCT *)lParam;
		SetWindowLongPtr(hWnd, GWLP_USERDATA, (LONG_PTR)create->lpCreateParams);
	}

	CPluginShell* p = (CPluginShell*)GetWindowLongPtr(hWnd,GWLP_USERDATA);
	if (p)
		return p->PluginShellWindowProc(hWnd, uMsg, wParam, lParam);
	else
		return DefWindowProcW(hWnd, uMsg, wParam, lParam);
}

LRESULT CPluginShell::PluginShellWindowProc(HWND hWnd, unsigned uMsg, WPARAM wParam, LPARAM lParam)
{
	if (WM_TASKBARCREATED == 0)
		WM_TASKBARCREATED = RegisterWindowMessageW(L"TaskbarCreated");

	// F10 is a system-menu accelerator if it reaches DefWindowProc. Consume it
	// here and use it to cycle the SMTC track-time overlay instead.
	if ((uMsg == WM_KEYDOWN || uMsg == WM_SYSKEYDOWN) && wParam == VK_F10)
	{
		g_plugin.CycleSongTimeDisplay();
		return 0;
	}

	USHORT mask = 1 << (sizeof(SHORT)*8 - 1);
	//bool bShiftHeldDown = (GetKeyState(VK_SHIFT) & mask) != 0;
	bool bCtrlHeldDown  = (GetKeyState(VK_CONTROL) & mask) != 0;
	//bool bAltHeldDown: most keys come in under WM_SYSKEYDOWN when ALT is depressed.
	//RECT rect;

	// Catch Explorer restarts
	if (uMsg == WM_TASKBARCREATED)
	{
		if (g_plugin.m_bDesktopMode)
		{
			// Explorer removes notification icons while rebuilding the shell.
			trayIconRegistered = false;
			UpdateTrayIconForDesktopMode();
			// Explorer may publish its new desktop windows asynchronously.
			SetTimer(hWnd, TIMER_DESKTOP_REFRESH, 750, NULL);
			SetTimer(hWnd, TIMER_DESKTOP_WATCHDOG, 1000, NULL);
		}
	}
	// Catch wallpaper/work-area changes without reacting to every system setting.
	else if (uMsg == WM_SETTINGCHANGE && IsDesktopSettingChange(wParam, lParam))
	{
		if (g_plugin.m_bDesktopMode)
			SetTimer(hWnd, TIMER_DESKTOP_REFRESH, 500, NULL);
	}
	// Catch monitor/resolution changes after Windows has settled the new layout.
	else if (uMsg == WM_DISPLAYCHANGE)
	{
		if (g_plugin.m_bDesktopMode)
			SetTimer(hWnd, TIMER_DESKTOP_REFRESH, 500, NULL);
	}
	// Execute the refresh after Explorer has had time to rebuild its desktop.
	else if (uMsg == WM_TIMER && wParam == TIMER_DESKTOP_REFRESH)
	{
		KillTimer(hWnd, TIMER_DESKTOP_REFRESH);
		if (g_plugin.m_bDesktopMode)
		{
			g_plugin.RefreshDesktopMode(hWnd);
		}
	}
	else if (uMsg == WM_TIMER && wParam == TIMER_DESKTOP_WATCHDOG)
	{
		if (!g_plugin.m_bDesktopMode)
		{
			StopDesktopModeTimers(hWnd);
		}
		else
		{
			// WorkerW may arrive after TaskbarCreated, or be replaced without it.
			g_plugin.RefreshDesktopMode(hWnd);
			// Retry registration while Explorer finishes rebuilding its tray.
			UpdateTrayIconForDesktopMode();
		}
	}

	switch (uMsg)
	{
	case WM_HOTKEY:
		if (wParam == BEATDROP_HOTKEY_DESKTOP_MODE)
		{
			HandleShiftW(hWnd);
			return 0;
		}
		break;

	case WM_ERASEBKGND:
		if (g_plugin.m_bDesktopMode || g_plugin.m_bUpdatingDesktopPlacement)
			return 1;
		// Repaint window when song is paused and image needs to be repainted:
		if (m_lpDX && m_lpDX->m_lpDevice && GetFrame() > 0)
		{
			m_lpDX->m_lpDevice->Present(NULL,NULL,NULL,NULL);
			return 0;
		}
		break;

	case WM_WINDOWPOSCHANGING:
		if (m_lpDX && m_lpDX->m_ready && m_lpDX->m_current_mode.m_skin)
			m_lpDX->SaveWindow();
		break;

	case WM_CREATE:
		InitializeTrayIcon(hWnd);
		break;

	case WM_CLOSE:
		StopDesktopModeTimers(hWnd);
		RemoveTrayIcon();
		break;

	case WM_DESTROY:
		StopDesktopModeTimers(hWnd);
		// note: don't post quit message here if the window is being destroyed
		// and re-created on a switch between windowed & FAKE fullscreen modes.
		if (!m_lpDX->TempIgnoreDestroyMessages())
		{
			// this is a final exit, and not just destroy-then-recreate-the-window.
			// so, flag DXContext so it knows that someone else
			// will take care of destroying the window!
			m_lpDX->OnTrulyExiting();
			RemoveTrayIcon();
			PostQuitMessage(0);
		}
		return FALSE;
		break;

	case WM_USER + 1: // Our custom tray message
		if (lParam == WM_LBUTTONUP) // Left click
		{
			if (renderWindowHidden)
			{
				HWND rendererWindow = GetPluginWindow();
				ShowWindow(rendererWindow, SW_SHOW);
				RestoreRenderWindowIcon(rendererWindow);
				UpdateTrayIconForShownWindow();
				SetForegroundWindow(rendererWindow);
				SetFocus(rendererWindow);
			}
			else if (g_plugin.m_bDesktopMode)
			{
				g_plugin.m_mouseDown = 0;
				g_plugin.ToggleDesktopMode(GetPluginWindow());
			}
		}
	else if (lParam == WM_RBUTTONUP)
		BeginTrayContextMenu(hWnd);
	break;

	case WM_TRAY_MENU_COMMAND:
		ExecuteTrayMenuCommand(hWnd, static_cast<UINT>(wParam), lParam);
	return 0;

	// benski> a little hack to get the window size correct. it seems to work
	case WM_USER+555:
		if (!g_plugin.m_bDesktopMode && !g_plugin.m_bUpdatingDesktopPlacement && m_lpDX && m_lpDX->m_ready && !m_resizing)
		{
			OnUserResizeWindow();
			m_lpDX->SaveWindow();
		}
		break;

	case WM_SIZE:

		// clear or set activity flag to reflect focus
		if (m_lpDX && m_lpDX->m_ready && !m_resizing)
		{
			m_hidden = (SIZE_MAXHIDE==wParam || SIZE_MINIMIZED==wParam) ? TRUE : FALSE;
			if (g_plugin.m_bDesktopMode || g_plugin.m_bUpdatingDesktopPlacement)
				break;
			// SPOUT DEBUG
			// Allow restore from minimize without reset of the window
			if (SIZE_MAXIMIZED==wParam || SIZE_RESTORED==wParam) // the window has been maximized or restored
			// if (SIZE_MAXIMIZED == wParam ) // the window has been maximized
				OnUserResizeWindow();
		}

		break;

	case WM_ENTERSIZEMOVE:
		m_resizing = 1;
		break;

	case WM_EXITSIZEMOVE:
		// SPOUT
		// Find out whether the window has been resized or just moved
		// GetClientRect(hWnd, &rect);
		if (!g_plugin.m_bDesktopMode && m_lpDX && m_lpDX->m_ready)
			OnUserResizeWindow();
		m_resizing = 0;
		break;

	case WM_GETMINMAXINFO:
	    {
		    // don't let the window get too small
		    MINMAXINFO* p = (MINMAXINFO*)lParam;
		    if (p->ptMinTrackSize.x < 64)
			    p->ptMinTrackSize.x = 64;
		    p->ptMinTrackSize.y = p->ptMinTrackSize.x*3/4;
	    }
	    return 0;

	case WM_SETFOCUS:
		// note: this msg never comes in when embedwnd is used, but that's ok, because that's only
		// in Windowed mode, and m_lost_focus only makes us sleep when fullscreen.
		m_lost_focus = 0;
		break;

	case WM_KILLFOCUS:
		// note: this msg never comes in when embedwnd is used, but that's ok, because that's only
		// in Windowed mode, and m_lost_focus only makes us sleep when fullscreen.
		m_lost_focus = 1;
		break;

	case WM_COMMAND: {
	    // then allow the plugin to override any command:
	    if (MyWindowProc(hWnd, uMsg, wParam, lParam) == 0)
		    return 0;
		}
		break;

	case WM_SYSCHAR:
		if ((wParam=='k' || wParam=='K'))
		{
			OnAltK();
			return 0;
		}
		break;

	case WM_MOUSEWHEEL:
		if (!m_show_help) return MyWindowProc(hWnd, uMsg, wParam, lParam);
		if (!m_helpPages.empty())
		{
			const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
			if (delta < 0 && m_helpPage + 1 < m_helpPages.size()) ++m_helpPage;
			if (delta > 0 && m_helpPage > 0) --m_helpPage;
		}
		return 0;

	case WM_CHAR:
		// if playlist is showing, steal p/j keys from the plugin:
		if (m_show_playlist)
		{
			/* resync m_playlist_pos */
		}

		// then allow the plugin to override any keys:
		if (MyWindowProc(hWnd, uMsg, wParam, lParam) == 0)
			return 0;

		switch (wParam)
		{
			// WINAMP PLAYBACK CONTROL KEYS:
		case 'x':
		case 'X':
			/* play */
			return 0;
		case 'c':
		case 'C':
			/* pause */
			return 0;
		case 'v':
		case 'V':
			/* stop */
			return 0;
		case 'b':
		case 'B':
			/* next */
			return 0;
		case 's':
		case 'S':
			/* shuffle */
			return 0;
		case 'r':
		case 'R':
			/* repeat */
			return 0;
		}

		return 0;

	case WM_KEYUP:

		// allow the plugin to override any keys:
		if (MyWindowProc(hWnd, uMsg, wParam, lParam) == 0)
			return 0;

		return 0;
		break;

	case WM_KEYDOWN:

		if (m_show_help)
		{
			switch (wParam)
			{
			case VK_ESCAPE: m_show_help = 0; return 0;
			case VK_LEFT: case VK_PRIOR:
				if (m_helpPage > 0) --m_helpPage;
				return 0;
			case VK_RIGHT: case VK_NEXT:
				if (m_helpPage + 1 < m_helpPages.size()) ++m_helpPage;
				return 0;
			case VK_HOME: m_helpPage = 0; return 0;
			case VK_END:
				if (!m_helpPages.empty()) m_helpPage = m_helpPages.size() - 1;
				return 0;
			}
		}

		// SPOUT DEBUG : BeatDrop help changed from F12
		// Special case to pass the key code on to plugin
		// so that the ui mode is set back to regular
		// and any existing mode is cancelled and text is cleared
		if (wParam == VK_F1) {
			MyWindowProc(hWnd, uMsg, wParam, lParam);
			return 0;
		}

		if (m_show_playlist)
		{
			switch (wParam)
			{
			case VK_UP:
			{
				int nRepeat = lParam & 0xFFFF;
				if (GetKeyState(VK_SHIFT) & mask)
					m_playlist_pos -= 10*nRepeat;
				else
					m_playlist_pos -= nRepeat;
			}
			return 0;

			case VK_DOWN:
			{
				int nRepeat = lParam & 0xFFFF;
				if (GetKeyState(VK_SHIFT) & mask)
					m_playlist_pos += 10*nRepeat;
                else
					m_playlist_pos += nRepeat;
			}
			return 0;

			case VK_HOME:
				m_playlist_pos = 0;
				return 0;

			case VK_END:
				return 0;

			case VK_PRIOR:
				if (GetKeyState(VK_SHIFT) & mask)
					m_playlist_pageups += 10;
				else
					m_playlist_pageups++;
				return 0;

			case VK_NEXT:
				if (GetKeyState(VK_SHIFT) & mask)
					m_playlist_pageups -= 10;
				else
					m_playlist_pageups--;
				return 0;

			case VK_RETURN:
                /* set playlist selection, and play */
				return 0;
			}
		}

		// allow the plugin to override any keys:
		// Note from plugin.cpp
		// handle non - character keys(virtual keys) and return 0.
		//         if we don't handle them, return 1, and the shell will
		//         (passing some to the shell's key bindings, some to Winamp,
		//          and some to DefWindowProc)
		if (MyWindowProc(hWnd, uMsg, wParam, lParam) == 0)
			return 0;

		switch (wParam)
		{
			// leadedge/Lynn Jarvis
			// SPOUT : hide/show render window
			// Incubo_ - The show render window is moved to WM_USER + 1, the custom system tray message handler
			case 'w':
			case 'W':
			{
				const bool controlDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
				const bool shiftDown = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
				// When global Ctrl+Shift+W registration succeeded, WM_HOTKEY performs
				// that action. Consume the focused event to avoid toggling twice.
				if (controlDown && shiftDown && desktopModeHotkeyRegistered)
					return 0;

				if (controlDown && shiftDown)
					HandleShiftW(GetPluginWindow());
				else if (controlDown)
					HandleCtrlW(GetPluginWindow());
				return 0;
			}

		    case VK_ESCAPE:
			    return 0;

		    case VK_LEFT:
		    case VK_RIGHT:
		    {
                /* rewind 5 seconds, ff 5 seconds */
		    }
		    return 0;
		}
		return 0;
	}

	if (uMsg == WM_WINDOWPOSCHANGING || uMsg == WM_WINDOWPOSCHANGED)
		return DefWindowProc(hWnd, uMsg, wParam, lParam);

	return MyWindowProc(hWnd, uMsg, wParam, lParam);
}

void CPluginShell::AdvanceHelp()
{
    if (!m_show_help)
    {
        m_helpPage = 0;
        m_show_help = 1;
    }
    else if (m_helpPage + 1 < m_helpPages.size()) ++m_helpPage;
    else m_show_help = 0;
}

LRESULT CALLBACK CPluginShell::DesktopWndProc(HWND hWnd, unsigned uMsg, WPARAM wParam, LPARAM lParam)
{
    CPluginShell* p = (CPluginShell*)GetWindowLongPtr(hWnd,GWLP_USERDATA);
	if (p)
		return p->PluginShellDesktopWndProc(hWnd, uMsg, wParam, lParam);
	else
		return DefWindowProc(hWnd, uMsg, wParam, lParam);
}

LRESULT CPluginShell::PluginShellDesktopWndProc(HWND hWnd, unsigned uMsg, WPARAM wParam, LPARAM lParam)
{
	switch (uMsg)
	{
	case WM_KEYDOWN:
	case WM_KEYUP:
	case WM_CHAR:
	case WM_SYSCHAR:
	case WM_SYSKEYDOWN:
	case WM_SYSKEYUP:
		//PostMessage(GetPluginWindow(), uMsg, wParam, lParam);
		PluginShellWindowProc(GetPluginWindow(), uMsg, wParam, lParam);
		return 0;
		break;
	}

	return DefWindowProc(hWnd, uMsg, wParam, lParam);
}

void CPluginShell::AlignWaves()
{
	// align waves, using recursive (mipmap-style) least-error matching
	// note: NUM_WAVEFORM_SAMPLES must be between 32 and 576.

	int align_offset[2] = { 0, 0 };

#if (NUM_WAVEFORM_SAMPLES < 576) // [don't let this code bloat our DLL size if it's not going to be used]

	int nSamples = NUM_WAVEFORM_SAMPLES;

#define MAX_OCTAVES 10

	int octaves = (int)floorf(logf((float)(576-nSamples))/logf(2.0f));
	if (octaves < 4)
		return;
	if (octaves > MAX_OCTAVES)
		octaves = MAX_OCTAVES;

	for (int ch=0; ch<2; ch++)
	{
		// only worry about matching the lower 'nSamples' samples
		float temp_new[MAX_OCTAVES][576];
		float temp_old[MAX_OCTAVES][576];
		static float temp_weight[MAX_OCTAVES][576];
		static int   first_nonzero_weight[MAX_OCTAVES];
		static int   last_nonzero_weight[MAX_OCTAVES];
		int spls[MAX_OCTAVES];
		int space[MAX_OCTAVES];

		memcpy(temp_new[0], m_sound.fWaveform[ch], sizeof(float)*576);
		memcpy(temp_old[0], &m_oldwave[ch][m_prev_align_offset[ch]], sizeof(float)*nSamples);
		spls[0] = 576;
		space[0] = 576 - nSamples;

		// potential optimization: could reuse (instead of recompute) mip levels for m_oldwave[2][]?
		for (int octave=1; octave<octaves; octave++)
		{
			spls[octave] = spls[octave-1]/2;
			space[octave] = space[octave-1]/2;
			for (int n=0; n<spls[octave]; n++)
			{
				temp_new[octave][n] = 0.5f*(temp_new[octave-1][n*2] + temp_new[octave-1][n*2+1]);
				temp_old[octave][n] = 0.5f*(temp_old[octave-1][n*2] + temp_old[octave-1][n*2+1]);
			}
		}

		if (!m_align_weights_ready)
		{
			m_align_weights_ready = 1;
			for (octave=0; octave<octaves; octave++)
			{
				int compare_samples = spls[octave] - space[octave];
				for (int n=0; n<compare_samples; n++)
				{
					// start with pyramid-shaped pdf, from 0..1..0
					if (n < compare_samples/2)
						temp_weight[octave][n] = n*2/(float)compare_samples;
					else
						temp_weight[octave][n] = (compare_samples-1 - n)*2/(float)compare_samples;

					// TWEAK how much the center matters, vs. the edges:
					temp_weight[octave][n] = (temp_weight[octave][n] - 0.8f)*5.0f + 0.8f;

					// clip:
					if (temp_weight[octave][n]>1) temp_weight[octave][n] = 1;
					if (temp_weight[octave][n]<0) temp_weight[octave][n] = 0;
				}

				n = 0;
				while (temp_weight[octave][n] == 0 && n < compare_samples)
					n++;
				first_nonzero_weight[octave] = n;

				n = compare_samples-1;
				while (temp_weight[octave][n] == 0 && n >= 0)
					n--;
				last_nonzero_weight[octave] = n;
			}
		}

		int n1 = 0;
		int n2 = space[octaves-1];
		for (octave = octaves-1; octave>=0; octave--)
		{
			// for example:
			//  space[octave] == 4
			//  spls[octave] == 36
			//  (so we test 32 samples, w/4 offsets)
			int compare_samples = spls[octave]-space[octave];

			int lowest_err_offset = -1;
			float lowest_err_amount = 0;
			for (int n=n1; n<n2; n++)
			{
				float err_sum = 0;
				//for (int i=0; i<compare_samples; i++)
				for (int i=first_nonzero_weight[octave]; i<=last_nonzero_weight[octave]; i++)
				{
					float x = (temp_new[octave][i+n] - temp_old[octave][i]) * temp_weight[octave][i];
					if (x>0)
						err_sum += x;
					else
						err_sum -= x;
				}

				if (lowest_err_offset == -1 || err_sum < lowest_err_amount)
				{
					lowest_err_offset = n;
					lowest_err_amount = err_sum;
				}
			}

			// now use 'lowest_err_offset' to guide bounds of search in next octave:
			//  space[octave] == 8
			//  spls[octave] == 72
			//     -say 'lowest_err_offset' was 2
			//     -that corresponds to samples 4 & 5 of the next octave
			//     -also, expand about this by 2 samples?  YES.
			//  (so we'd test 64 samples, w/8->4 offsets)
			if (octave > 0)
			{
				n1 = lowest_err_offset*2  -1;
				n2 = lowest_err_offset*2+2+1;
				if (n1 < 0) n1=0;
				if (n2 > space[octave-1]) n2 = space[octave-1];
			}
			else
				align_offset[ch] = lowest_err_offset;
		}
	}
#endif
	memcpy(m_oldwave[0], m_sound.fWaveform[0], sizeof(float)*576);
	memcpy(m_oldwave[1], m_sound.fWaveform[1], sizeof(float)*576);
	m_prev_align_offset[0] = align_offset[0];
	m_prev_align_offset[1] = align_offset[1];

	// finally, apply the results: modify m_sound.fWaveform[2][0..576]
	// by scooting the aligned samples so that they start at m_sound.fWaveform[2][0].
	for (ch=0; ch<2; ch++)
		if (align_offset[ch]>0)
		{
			for (int i=0; i<nSamples; i++)
				m_sound.fWaveform[ch][i] = m_sound.fWaveform[ch][i+align_offset[ch]];
			// zero the rest out, so it's visually evident that these samples are now bogus:
			memset(&m_sound.fWaveform[ch][nSamples], 0, (576-nSamples)*sizeof(float));
		}
}

LRESULT CALLBACK CPluginShell::VJModeWndProc(HWND hWnd, unsigned uMsg, WPARAM wParam, LPARAM lParam)
{
  CPluginShell* p = (CPluginShell*)GetWindowLongPtr(hWnd,GWLP_USERDATA);
	if (p)
		return p->PluginShellVJModeWndProc(hWnd, uMsg, wParam, lParam);
	else
		return DefWindowProc(hWnd, uMsg, wParam, lParam);
}

LRESULT CPluginShell::PluginShellVJModeWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_KEYDOWN:
	case WM_KEYUP:
	case WM_CHAR:
	case WM_SYSKEYDOWN:
	case WM_SYSKEYUP:
	case WM_SYSCHAR:
		// pass keystrokes on to plugin!
		return PluginShellWindowProc(GetPluginWindow(),message,wParam,lParam);

	case WM_ERASEBKGND:
		// Repaint window when song is paused and image needs to be repainted:
		if (m_vjd3d9_device && GetFrame() > 0)    // WM_USER/104 return codes: 1=playing, 3=paused, other=stopped
		{
			m_vjd3d9_device->Present(NULL,NULL,NULL,NULL);
			return 0;
		}
		break;

	case WM_CLOSE:
		// if they close the VJ window (by some means other than ESC key),
		// this will make the graphics window close, too.
		m_exiting = 1;
		if (GetPluginWindow())
			PostMessage(GetPluginWindow(), WM_CLOSE, 0, 0);
		break;

	case WM_GETMINMAXINFO:
	{
		// don't let the window get too small
		MINMAXINFO* p = (MINMAXINFO*)lParam;
		if (p->ptMinTrackSize.x < 64)
			p->ptMinTrackSize.x = 64;
		p->ptMinTrackSize.y = p->ptMinTrackSize.x*3/4;
	}
	return 0;

	case WM_SIZE:
		// clear or set activity flag to reflect focus
		if (m_vjd3d9_device && !m_resizing_textwnd)
		{
			m_hidden_textwnd = (SIZE_MAXHIDE==wParam || SIZE_MINIMIZED==wParam) ? TRUE : FALSE;

			if (SIZE_MAXIMIZED==wParam || SIZE_RESTORED==wParam) // the window has been maximized or restored
				OnUserResizeTextWindow();
		}
		break;

	case WM_ENTERSIZEMOVE:
		m_resizing_textwnd = 1;
		break;

	case WM_EXITSIZEMOVE:
		if (m_vjd3d9_device)
			OnUserResizeTextWindow();
		m_resizing_textwnd = 0;
		break;
	}

	return DefWindowProc(hwnd, message, wParam, lParam);
}
