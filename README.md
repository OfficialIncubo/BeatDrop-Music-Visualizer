[![Build Status](https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer/actions/workflows/build.yml/badge.svg?branch=master)](https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer/actions/workflows/build.yml)
[![Alternate Build Status](https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer/actions/workflows/build_alt.yml/badge.svg?branch=master)](https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer/actions/workflows/build_alt.yml)
[![vcpkg Version](https://img.shields.io/github/v/release/microsoft/vcpkg?label=vcpkg&color=blue)](https://github.com/microsoft/vcpkg)
[![CMake Version](https://img.shields.io/github/v/release/Kitware/CMake?label=CMake&color=blue)](https://cmake.org)
[![projectM-eval Version](https://img.shields.io/github/v/release/projectM-visualizer/projectm-eval?label=projectM-eval&color=blue)](https://github.com/projectM-visualizer/projectm-eval)
[![FFmpeg Version](https://img.shields.io/github/v/tag/FFmpeg/FFmpeg?label=FFmpeg&color=blue)](https://ffmpeg.org)

![Discord Shield](https://discord.com/api/guilds/1041603212798599168/widget.png?style=shield) [Chat with us on Discord!](https://discord.gg/rp5cBDtGuM)

[![Twitter](https://upload.wikimedia.org/wikipedia/commons/thumb/6/6f/Logo_of_Twitter.svg/20px-Logo_of_Twitter.svg.png)](https://twitter.com/BeatDropVis) [@BeatDropVis](https://twitter.com/BeatDropVis)

![BeatDrop Logo](https://github.com/OfficialIncubo/The-Improved-and-Modified-Version-of-BeatDrop-Music-Visualizer/raw/master/Logos/BeatDrop%20New%20Logo%20GitGub%20ver.png) (logo design by Incubo_)

[![BeatDrop Version](https://img.shields.io/github/v/release/OfficialIncubo/BeatDrop-Music-Visualizer?label=BeatDrop%20Version&color=8A2BE2)](https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer/releases/latest)
[![Latest Release Downloads](https://img.shields.io/github/downloads/OfficialIncubo/BeatDrop-Music-Visualizer/latest/total?label=Latest%20Release%20Downloads&color=8A2BE2)](https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer/releases/latest)
[![Total Downloads](https://img.shields.io/github/downloads/OfficialIncubo/BeatDrop-Music-Visualizer/total?label=Total%20Downloads&color=8A2BE2)](https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer/releases)
[![License](https://img.shields.io/github/license/OfficialIncubo/BeatDrop-Music-Visualizer?label=License&color=8A2BE2)](https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer/blob/master/LICENSE)
[![Total Stars](https://img.shields.io/github/stars/OfficialIncubo/BeatDrop-Music-Visualizer?style=flat&label=Stars&color=yellow)](https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer/stargazers)
[![Support my hard work on Ko-fi!](https://img.shields.io/badge/Ko--fi-Support-8A2BE2?style=flat&logo=ko-fi&logoColor=white)](https://ko-fi.com/officialincubo_)

# BeatDrop Music Visualizer

BeatDrop Music Visualizer is a continued development of the [original inactive repository fork](https://github.com/mvsoft74/BeatDrop), a nostalgia-modern fused standalone music visualization based of the [custom MilkDrop2 engine](https://www.geisswerks.com/milkdrop/) for [Winamp](https://winamp.com) that aims to add better features and bug fixes/optimizations for versatility, usability and amazing. This is also considered as an improvement of it.

Highlights:
- Based of the [Original MilkDrop2 Plug-in](https://www.geisswerks.com/milkdrop/), compatible with all the MilkDrop presets (.milk).
- 10k+ bundled presets - nostalgic and modern!
- Perfectly adjusted beat detection for better audio reaction (also configurable)
- New waveforms and transitions
- 16 custom shapes and waves limit
- Drag, Drop & Load MilkDrop preset
- Shader Precaching or Caching for Instant Preset Loading
- Fully supported Pixel Shader 4 (Shader Model 3) presets for AMD/ATI processor/graphic cards
- FFT and Wave functions accessible via shaders!
- Real-time system time and date variables/functions
- Real-time song information and time
- Desktop Mode (SHIFT + W)
- 32-bit and 64-bit architecture support
- 100% portable: no DirectX runtime installation needed. Required FFmpeg DLLs stay in `BeatDrop Resources\dlls`, not beside the executable.
- [Spout](https://spout.zeal.co) integration
- [Discord RPC](https://docs.discord.com/developers/topics/rpc) support
- Webcam support
- HDR support
- [projectM-eval](https://github.com/projectM-visualizer/projectm-eval) library integration
- Preset variables `q1`-`q64`, custom wave and shape variables `t1`-`t16`, and wave feedback variables `w1`-`w16`.
- Toggleable Speaker and Microphone Audio Source Modes
- Synchronized LRC lyrics with a built-in timestamp editor, local cache and smooth line transitions
- User-defined custom HLSL transitions
- [BeatDrop-loopback](https://matthewvaneerde.wordpress.com/2008/12/16/sample-wasapi-loopback-capture-record-what-you-hear/) captures speaker and microphone audio with low latency, supports Hi-Res audio, and automatically recovers from glitches or device changes.
- Interact presets with Mouse and Keyboard (CTRL + Arrow Keys)
- GIF, Video and [Spout](https://spout.zeal.co) Input support for sprites and textures
- Extended preset, texture, transition and noise generation randomization limit using [Mersenne Twister Pseudo-Random Number Generator](https://www.math.sci.hiroshima-u.ac.jp/m-mat/MT/emt.html)
- Engine fixes: preset state, custom wave samples, etc.
- Hard Cut Modes, Transparency Mode, Playback Controls, Startup Preset etc.
- And so much more!

See the [preset authoring guide](<BeatDrop/BeatDrop Resources/docs/milkdrop_preset_authoring.html#3e>) for how values move through the equations.

# FOR MACOS USERS

Sorry, I have not tested running BeatDrop on a MacOS, but you can try running it with [Parallels Desktop](https://www.parallels.com) or [similar virtualization tools](https://www.youtube.com/watch?v=dHnw-K1-Ui8), such as [UTM (known as Universal Turing Machine)](https://mac.getutm.app)

...or check the [MacOS Port fork](https://github.com/padresb/BeatDrop-Music-Visualizer-MacOS)

# FEATURES

## +9 ADDITIONAL SIMPLE WAVEFORMS!
Enjoy these new simple waveforms with most crazy and fascinating patterns! Made by community, made for you.

![BeatDropNewWaveformsDemo](https://github.com/user-attachments/assets/ad90e429-f556-4d27-8dc7-fb26f3dfc02e)

---------------------------------------------------------------------------------------------------------------------------------------------
## UP TO 16 CUSTOM WAVES AND SHAPES!
Now you have more possibilities to create/edit some custom waves or shapes with up to 16 slots! This will get much chaotic than before.

![BeatDrop16ShapesMilkDrop2077Demo](https://github.com/user-attachments/assets/81ddcd0e-754a-466a-9749-120ac0aaf8b7)

---------------------------------------------------------------------------------------------------------------------------------------------
## EXTENDED PRESET EQUATION VARIABLES

- `q1`-`q64` carry values from preset initialization through per-frame equations to per-vertex, custom wave, custom shape, and shader code. Shaders can also read the grouped banks `_qa`-`_qp`.
- `t1`-`t16` belong to each custom wave or shape. They carry values from its initialization to per-frame code, and from a wave's per-frame code to its per-point code.
- `w1`-`w16` start at zero on preset load. When Custom Wave 1 runs, BeatDrop takes `q1`-`q16` from the last point it processes. The values become `w1`-`w16` on the next frame. For example, setting `q16` in Wave 1's per-point code makes that value available as `w16` in the preset's next per-frame evaluation. An explicit assignment to a `w` variable uses the local value in that equation context.

---------------------------------------------------------------------------------------------------------------------------------------------
## INTEGRATED WITH [SPOUT](https://spout.zeal.co/) FOR SHARING VISUALS EVERYWHERE!
Now you can send the BeatDrop's Visual Renderer via Spout to [OBS](https://obsproject.com) ([plug-in](https://obsproject.com/forum/resources/obs-spout-bi-directional-video-sharing-with-obs-studio-from-any-spout-program.1384) needed), [Resolume](https://www.resolume.com/software), [NestDrop](https://nestimmersion.ca/nestdrop.php), [TouchDesigner](https://derivative.ca), [MadMapper](https://madmapper.com), [Unity](https://unity.com) ([KlakSpout](https://github.com/keijiro/KlakSpout) needed), [HeavyM](https://www.heavym.net) and so much more that it supports. Simply press CTRL + Z and you're good to go!

List of available apps here: https://spout.zeal.co

![BeatDropSpoutDemo](https://github.com/user-attachments/assets/5abf19b8-d064-4a4f-b756-d1936fdc88dc) ![BeatDropSpoutResolumeArenaDemo](https://github.com/user-attachments/assets/63ef3d28-4244-40d7-88a4-848cd3751cf3)

---------------------------------------------------------------------------------------------------------------------------------------------
## GIF, VIDEO AND SPOUT INPUT SUPPORT FOR SPRITE AND TEXTURES

### GIF and Video sprites

The sprite handler is now smart and can hybridly invoke GIF, Video and Image sprites. Simply open the image ini file (beatdrop_img.ini), find an empty digit slot or modify the existing one, easily pass an image, video or GIF path and write some code! Then in a visualizer, press K to change to sprite mode, type 2 digits corresponding to your image ini file you have provided, then you'll see some magic.

<video controls autoplay loop muted playsinline src="https://github.com/user-attachments/assets/eea26915-fc52-48c7-af66-77ed30825f7b" alt="BeatDrop GIF and Video Sprite Support Demo" width="100%" height="auto"></video>

### GIF and Video textures

Presets can now load GIF, video and image textures in a simple way. It detects a file name from sampler and then hybridly shows static or animated textures.

<video controls autoplay loop muted playsinline src="https://github.com/user-attachments/assets/6dd2d72a-008f-4fa1-91d9-c3ce35107b57" alt="BeatDrop GIF and Video Sprite Support Demo" width="100%" height="auto"></video>

Supported animated/static media formats: gif, webp, webm, mkv, flv, vob, ogv, mng, avi, mts, m2ts, ts, mov, qt, wmv, yuv, rm, rmvb, viv, asf, amv, mp4, m4p, mp2, mpe, mpv, mpg, mpeg, m2v, m4v, svi, 3gp, 3g2, mxf, roq, nsv, f4v, f4p, f4a, f4b

### Spout Input Sprites

You can also invoke sprites using [Spout](https://spout.zeal.co)! It's the same steps, but you need to pass `Spout` or `Spout/` prefixes and the Spout receiver name to your image path.

An example of how it invoked: OBS's Browser Source with [Spout Plug-in as sender filter](https://github.com/Off-World-Live/obs-spout2-plugin) and invoked a Spout sprite with `Spout/SpoutSB` with digit noº 18.

<video controls autoplay loop muted playsinline src="https://github.com/user-attachments/assets/ff60f37a-9fda-47a5-a03b-e621799b562c" alt="BeatDrop Spout Input Sprite Demo" width="100%" height="auto"></video>

You can also do some epic/crazy feedback by self-invoking the visual renderer using a Spout Input sprite. Pass `Spout/BeatDrop`, write some sprite code and enjoy beautiful feedback effects!

<video controls autoplay loop muted playsinline src="https://github.com/user-attachments/assets/8f1abd9c-4bfc-49a8-bf90-541b882e56a6" alt="BeatDrop Spout Input Feedback Tricks Demo" width="100%" height="auto"></video>

---------------------------------------------------------------------------------------------------------------------------------------------
## SCREEN-DEPENDENT RENDER MODE & PRESET PATCH FIXES
Bring back the nostalgia from 2000s by fixing some old MilkDrop 1 presets behavior with Screen-Dependent Render Mode, making the visual way better. You are free to turn it off if you don't want.

I've also manually patch fixed all the bugged presets to look very/almost identical to MilkDrop 1/2.0.

![BeatDropScreenDependentRenderModeDemo](https://github.com/user-attachments/assets/85b93017-178b-4b13-8be4-1998872784fd)

---------------------------------------------------------------------------------------------------------------------------------------------
## SHADER PRECACHING/CACHING
Getting in stress if the visual is freezing while the shaders are compiling? Don't worry. I've got you! BeatDrop now supports shader precaching/caching for instant loading presets. Now you can experience 0 seconds compile time when you load the same preset that contains shaders! ;)

Here is the comparison below!

![BeatDropShaderCacheComparison](https://github.com/user-attachments/assets/16bcc5a4-e9b2-4bb1-a511-c85f63648465)

---------------------------------------------------------------------------------------------------------------------------------------------
## BORDERLESS MODE
Need any media players that needs a music visualizer on top? Of course! Just run BeatDrop, press F2, adjust or fit to any part of the window in your needs and you're good to relax! You can also start BeatDrop with this feature on by modifying the .ini setting file (beatdrop.ini).

<img width="1493" height="751" alt="BeatDropBorderlessModeDemo" src="https://github.com/user-attachments/assets/48e4d8c0-45a9-4589-8a20-2f3aa7866e3d" /> <img width="1376" height="889" alt="BeatDropBorderlessModeOnSpotifyDemo" src="https://github.com/user-attachments/assets/4ae6cd0c-646c-487f-bbac-19ebce42d7d5" />

---------------------------------------------------------------------------------------------------------------------------------------------
## PIXEL SHADER VERSION 4 PRESETS SUPPORT FOR [AMD/ATI]((https://www.amd.com/en.html)) PROCESSOR/GRAPHIC CARD
After 20 years of the bug when using any Pixel Shader Version 4 presets that cause stutters/freezes on one of the shaders, We have researched to fix this bug & making it support for AMD/ATI cards. Now you don't worry about the shader bottleneck.

<img width="1920" height="1080" alt="BeatDropAMDATISupportV2" src="https://github.com/user-attachments/assets/c29cc402-0854-495d-a143-df385f6c9840" />

(not affiliated with Advanced Micro Devices, Inc. or ATI Technologies Inc.)

---------------------------------------------------------------------------------------------------------------------------------------------
## HI-RES AUDIO SUPPORT (96kHz, 192kHz and beyond)
7 years ago, BeatDrop had it's issue that it resulted a loss of frequency response or a complete non-reaction when you set the sample rate above 44100Hz or 48000Hz. So, I've made support for higher sample rates (from 96000Hz to beyond) by downsampling it to the visual-preferred one, because MilkDrop is designed for 44100Hz sample rate.

![hi-res-audio-sound-waves](https://github.com/user-attachments/assets/7b80210c-a7c4-4c84-9cb4-8bfbc3eca8ea)

---------------------------------------------------------------------------------------------------------------------------------------------
## FFT AND WAVE AUDIO DATA SHADER VARIABLES

[MilkDrop3](https://milkdrop3.com) introduced FFT shader variables months ago, which I was very excited about. Firstly, ported to [Milkwave](https://github.com/IkeC/Milkwave) and then ported to this visualizer itself with some hard-tweaks, RMS normalization (thanks, martin a.k.a. Nitorami, the preset legend), smooth decay/attack transition and a high-quality full-range audio processing by me.

I've also made support for Wave shader functions, but maybe the it should support for [MilkDrop3]((https://milkdrop3.com)) in the next version too ;)

Please refer the [new functions/variables documentation](https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer/blob/master/resources/Milkdrop2/docs/ADDED%20SHADER%20VARIABLES%20AND%20FUNCTIONS.txt) how to use them.

![BeatDropFFTWaveShaderVarsDemo](https://github.com/user-attachments/assets/c2a4b761-3eb2-448e-ae51-25db77500cc7)

You can also adjust FFT shader's attack or decay via preset editor! Press "M" and you'll see `fft shader attack/decay` option. Both attack and decay ranges from 0 to 1.

![BeatDropFFTAttackDecaySettings](https://github.com/user-attachments/assets/5d6185a2-3cf9-4b28-b063-4e23cc6ffe00)

---------------------------------------------------------------------------------------------------------------------------------------------
## SYSTEM TIME AND DATE VARIABLES

Now you can use system time and date variables on init, per-frame or in shaders. Some presets can see what time is it in real-time!

For use in init or in per-frame code: some new variables are written when you open the preset editor (`M`) and you hover the cursor (it should see in right-down corner). Some variables added: year, month, day, weekday, hour, minute, second, milliseconds, totalseconds.

For shaders: Please refer [new functions/variables documentation](https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer/blob/master/resources/Milkdrop2/docs/ADDED%20SHADER%20VARIABLES%20AND%20FUNCTIONS.txt) in `System time shader variables` section.

https://github.com/user-attachments/assets/abcfadf4-282a-429e-87d6-10233db1d210

---------------------------------------------------------------------------------------------------------------------------------------------
## CONTROL PRESETS BY USING A MOUSE AND A KEYBOARD
To make BeatDrop more and more interactive, Me & [MilkDrop2077/Serge Blanc](https://x.com/MilkDrop2077) have made support for controlling presets by just using a mouse! Preset authors can now use the mouse variables in a simple way. Just pass them to init, per-frame, per-vertex or shaders, use a mouse and look how it goes! For more information about this, you can read it from docs folder.

Oh, and you can also control presets with CTRL + arrow keys, but you need to pass `ctrllt`, `ctrlrt`, `ctrlup` and `ctrldn` in order to do that.

![BeatDropMouseSupportDemo](https://github.com/user-attachments/assets/8ebc5843-7100-49c0-91e6-aa9182d03319)

---------------------------------------------------------------------------------------------------------------------------------------------
## OPEN PRESETS FROM WINDOWS EXPLORER

Use **Register .milk files** in BeatDrop's context menu to add **Open with BeatDrop** to the Explorer context menu for `.milk` files. On Windows 11, look under **Show more options**. You can also choose BeatDrop from the standard **Open with** menu or set it as the default in Windows. When BeatDrop is the associated app, Explorer lists the file type as **MilkDrop Preset**. Registration applies to your Windows account.

BeatDrop loads the file as its first preset on startup or opens it in a running instance of the same executable. Opening a file this way leaves your preset folder and startup preset settings in place. You can also pass a quoted preset path directly, such as `BeatDrop_x64.exe "C:\Presets\My Preset.milk"`.

Register again if you move the portable package or want a different BeatDrop executable to handle presets. Use **Remove .milk registration** to remove BeatDrop's association entries and its Explorer context menu command.

---------------------------------------------------------------------------------------------------------------------------------------------
## USER-DEFINED HLSL TRANSITIONS

![BeatDrop custom HLSL transition preview](website/assets/screenshots/custom-hlsl-transition.gif)

A custom HLSL transition is a small shader that decides how the outgoing preset turns into the incoming one during a soft cut. You can make a wipe, zoom, dissolve, or distortion and watch it run between live presets.

1. Save a `.bdtrans` file in `BeatDrop Resources/transitions`.
2. Right-click the visualizer and open **Transition type**. Choose **Custom** to use custom shaders or **Hybrid** to mix them with the built-in patterns. **Normal** uses the built-in patterns.
3. Choose your shader under **Transition pattern**, then press **Space** to try it on the next preset with a soft cut.

Open the included **BeatDrop Custom Transition Editor** (`BeatDropTransitionEditor.exe`) to create or edit a transition. Load an existing file or start with a blank shader. Click **Compile** or press **F5**, then play, loop, or scrub the preview using two test images. Turn on **Auto-Recompile** to preview edits after a pause in typing. Save the finished file to the transitions folder and reopen BeatDrop's context menu to refresh the list.

In shader code, `mainOld` is the outgoing image, `mainNew` is the incoming image, and `progressLinear` runs from 0 to 1. Write the blended pixel to `ret`. The [transition shader guide](resources/Milkdrop2/docs/USER-DEFINED%20TRANSITION%20SHADER%20DOCUMENTATION.txt) covers the other inputs, easing curves, and samplers.

---------------------------------------------------------------------------------------------------------------------------------------------
## REAL-TIME SONG INFORMATION
Now it can get the song information from any media players using SMTC, sending it to visualizer. You can also show/hide this on the bottom-left corner by pressing F8.

![BeatDropRealTimeSongInfoDemo](https://github.com/user-attachments/assets/6cc5cb3d-f82e-4526-b686-94670e3483b8)

## Discord Rich Presence

![BeatDrop Rich Presence card in Discord](.github/assets/discord-rich-presence.png)

Press **Ctrl+Q** to share BeatDrop activity through the running [Discord](https://discord.com) desktop app on Windows 10 or later. Pressing it again could disable it. Enable activity sharing in [Discord](https://discord.com) to let others see the card.

The card shows the current preset, its lock and rating, the number of presets loaded this session, the build version, and elapsed time since sharing began. The standard Windows build also shows the current artist and song from SMTC when available. The artwork, preset line, and **Visit official BeatDrop website** button open the official site.

## SYNCHRONIZED LYRICS

![BeatDropLyricsDemo](https://github.com/user-attachments/assets/15221da4-d6ca-4c6f-8a3c-b96cbc577259)

### Overview

Press `CTRL + L` to enable or disable lyrics. On the standard Windows 10+ build, BeatDrop uses the same [SMTC](https://learn.microsoft.com/en-us/uwp/api/windows.media.systemmediatransportcontrols) playback position, seek state and duration shown by the song-time overlay to select the active `.lrc` line. Matching synchronized lyrics are fetched in the background from [LRCLIB](https://lrclib.net), then cached under `%LOCALAPPDATA%\BeatDrop\Lyrics` as `Artist - Title.lrc`. Cached files include BeatDrop's LRC metadata header and remain available locally.

![BeatDropLyricsEditorScreenshot](https://github.com/user-attachments/assets/17ed5ef7-16b8-4fab-9fae-7144f6975654)

Press `CTRL + SHIFT + E` to open the timed lyrics editor. It supports importing an LRC, capturing the current playback timestamp (`Space`), seeking to a selected line, inserting silence, line reordering, and a 100-step undo/redo history. It also features lyrics cache clear if you want to free some memory. Local cached lyrics are stored offline. Doing this cannot be undone.

Hotkeys:
- `Ctrl + Shift + E` — Open Lyrics Editor
- `Space` — Capture the current playback timestamp for the selected lyric line, then move to the next line
- `Delete` — Remove the timestamp from the selected parsed line
- `Ctrl + Z` — Undo
- `Ctrl + Y` — Redo

### LRCLIB upload

Click `Upload to LRCLIB` to publish plain lyrics, synchronized lyrics, or a mixture of both. Review the artist, title, album and duration in the confirmation dialog first. For mixed lyrics, all lines are included as plain text; only timestamped lines are included as synchronized lyrics. LRC metadata tags supply track details and are excluded from the lyric text.

The upload runs in a separate background process using the confirmed lyrics and metadata. Changing tracks, closing the editor, closing the music player or exiting BeatDrop does not stop it. A result popup appears even when the editor or visualizer is closed. Success popups include the track and artist; the editor status reads `Lyrics uploaded to LRCLIB`.

While BeatDrop prepares the upload and solves [LRCLIB](https://lrclib.net)'s publishing challenge, the button reads `Cancel upload`. Cancellation may wait for the current network request to finish, but prevents the lyrics from being submitted. Once the final request starts, the button reads `Publishing...` and cannot be cancelled: LRCLIB may already be accepting the submission. The button returns to `Upload to LRCLIB` when the job finishes or cancellation completes.

Cancellation before publishing submits no partial lyrics. A connection failure during publishing can leave the outcome unknown, so check [LRCLIB](https://lrclib.net) before retrying. Closing the editor is not a cancellation; while BeatDrop is still running, reopen the editor to cancel a job still in preparation. Windows shutdown or forcibly ending the upload process can interrupt it. Uploads are public and cannot be retracted with the Cancel button.

### Customization

The lyric overlay is font-only: its default is `Times New Roman`, Italic in `RGB(180, 0, 255)`, independent from the song-title renderer. Customize it in `beatdrop.ini` with `szFontFace6`, `bFontBold6`, `bFontItalic6`, `nFontSize6`, `bFontAA6`, plus `nFontColorR6`, `nFontColorG6`, and `nFontColorB6` (each color channel is clamped to `0`–`255`).

### Compatibility

The `Release_OldOS` builds remain compatible with Windows Vista through Windows 11: the editor, local LRC cache, and independent Direct3D 9 renderer are retained without WinRT. The post-install launcher uses the standard executable on Windows 10 and later, and prefers it on Windows 8.1 when that executable is included in the package; otherwise, it uses the OldOS build. BeatDrop currently uses `GlobalSystemMediaTransportControlsSessionManager` for system now-playing metadata, playback position and seeking; Microsoft lists that global-session API as Windows 10, version 1809 or later. Windows 8.1 has the earlier system media controls API, but it is not the global-session API BeatDrop uses.
For Windows Vista, 7 and 8, use the matching `BeatDrop_OldOS_x86.exe` or `BeatDrop_OldOS_x64.exe` build. Automatic global SMTC metadata, timeline and seek support requires Windows 10 version 1809 or later.

## BUILT-IN VISUAL RECORDING

BeatDrop now support the built-in visual recording without a need of any third party software, such as OBS, Bandicam etc and does provide smooth, really cool HDR processing, clean and very high-quality audio and video in just Hybrid MP4 output; it writes recoverable fragments during recording and finalizes them into a standard seekable MP4 on a normal stop.
See it in action: https://www.youtube.com/watch?v=AbkkOiuZay8

### How to use it

Press `Shift + X` or right-click and choose **Start visual recording**, directly below **Save screenshot**. Use the same shortcut or **Stop visual recording** to finish. BeatDrop saves the MP4 in `BeatDrop Resources\recordings` beside the executable. Closing BeatDrop also finishes the recording.

### How the recording process work

Recording follows the current speaker or microphone. Stereo AAC targets 320 kbps. BeatDrop selects 44.1 or 48 kHz from the active device when recording starts and resamples later device changes to that rate. Use `Ctrl + D` to switch during a take. Gaps in capture are silent. Video follows the visualizer’s frame timing throughout the recording. If encoding falls behind, BeatDrop skips frames to keep audio and video in sync. The MP4 keeps the starting resolution, rounded up to even dimensions. The x64 build supports native 4K and up to 8K UHD (7680 x 4320) when the renderer, available memory and encoder allow it. The x86 build scales large frames to fit 9.4 megapixels. Resizing or switching modes keeps the picture proportional and adds black bars where needed. During a display reset the last image holds until rendering resumes. The help screen and menus stay out of the recording.

Each recording finishes as one MP4. SDR-only recordings stay SDR. Once BeatDrop captures HDR, the whole take is saved as 10-bit HEVC (BT.2020/PQ), even if you switch back to SDR. SDR scenes keep their normal brightness range. HDR recording requires supported Direct3D 12 hardware. If HDR setup fails, BeatDrop warns you and continues in SDR.

If you start in SDR and switch to HDR, BeatDrop keeps temporary files while recording. When you stop, it converts the opening SDR footage and copies the HDR video and audio into the final MP4. Allow extra time and disk space for this step. Closing BeatDrop waits for it to finish. A crash or failed conversion can leave separate recovery files.

Use the HDR original on platforms that support HDR. If you need an SDR copy, right-click and choose **Convert a video to SDR MP4...**, then select the HDR recording. Upload the resulting `-SDR-Share.mp4` file. This tone-mapped Rec.709 H.264 copy keeps the recording resolution at up to 60 FPS and retains the original AAC audio. The HDR original stays beside it. BeatDrop uses the built-in [minih264](https://github.com/lieff/minih264) encoder and the bundled FFmpeg libraries.

The bundled FFmpeg libraries encode direct SDR recordings as limited-range Rec.709 MPEG-4 Part 2 with stereo AAC. Builds with libx264 use H.264. Both live recording and SDR conversion use Hybrid MP4. BeatDrop writes short fragments as it goes and finalizes a standard, seekable MP4 when it finishes. After a crash, completed fragments may still play or be recoverable by remuxing. The last fragment, or a very short recording, can be lost.

## WEBCAM

Blend a live camera into a preset to put yourself, a performance, or the view from your camera inside the visuals. BeatDrop fills the visualizer with the camera image and crops the edges as needed to keep its proportions.

![Webcam footage blended into Geiss's Octopus Blue preset](website/assets/screenshots/webcam-octopus-blue.png)

*Geiss - Octopus Blue*. Also see [shifter - feathers (wings)](website/assets/screenshots/webcam-feathers.png) and [Se7enSlasher + Gemini - Laser Show (Random Texture Spin Trip Remix)](website/assets/screenshots/webcam-laser-show.png).

1. Right-click the visualizer or the BeatDrop tray icon. Open **Webcam/camera devices** and choose your camera. You can choose a device while capture is disabled.
2. Open **Webcam modes (layers)** and choose a mode. **Top** is a good starting point because it blends the camera over the finished preset. Try a Deep mode to let the preset warp the camera image.
3. Open **Webcam mode opacities...** and adjust the slider for your mode. The preview updates as you drag. Each mode saves its own value, and **Reset** sets that slider to 50%. Start low with burn enabled because the camera can build up in the trails.

| Mode | What you see |
| --- | --- |
| **Deep (no burn)** | The camera shows through dark areas and moves with the preset's warps. Camera frames stay out of the trail history. |
| **Deep (with burn)** | The camera also feeds into the next frame, so movement can leave trails. The length and strength depend on the preset and opacity. |
| **Top** | The camera blends over the finished preset, above its effects and below sprites, song titles and lyrics. |
| **Disabled** | Turns off capture and releases the camera. |

![Webcam mode opacities dialog with separate sliders and Reset buttons for the three modes](website/assets/screenshots/webcam-opacity-settings.png)

Press **W** to cycle through the modes or **Shift + W** to select the next camera. BeatDrop starts with the camera off. If capture fails, check that the camera is connected and that Windows allows desktop apps to use it, then choose a mode again. Spout output includes the blended visual. The opacity values are saved in `beatdrop.ini` when BeatDrop closes.

---------------------------------------------------------------------------------------------------------------------------------------------
## HDR output

These screenshots are original Ultra HDR JPEGs. To see the extra highlight brightness, open an image in a browser or photo app that supports Ultra HDR gain maps on an HDR-capable phone or monitor. Enable HDR in your device settings if needed. Other viewers show the JPEG's SDR image. If the GitHub preview looks like SDR, open or download the original file and try it in an HDR-capable viewer. [About Ultra HDR images](https://developer.android.com/media/grow/ultra-hdr/display)

[<img src="website/assets/screenshots/hdr-liquid-arrows.jpg" width="320" alt="Martin - liquid arrows in Ultra HDR">](website/assets/screenshots/hdr-liquid-arrows.jpg)
[<img src="website/assets/screenshots/hdr-displacement-beacon.jpg" width="320" alt="bdrv + al - temporary displacement beacon...1a (Stahl’s music response mix spiralingling) in Ultra HDR">](website/assets/screenshots/hdr-displacement-beacon.jpg)
[<img src="website/assets/screenshots/hdr-fractal-pumpkin.jpg" width="320" alt="YoheiNishitsuji - Martin - MilkDrop2077 - Fractal Pumpkin2 in Ultra HDR">](website/assets/screenshots/hdr-fractal-pumpkin.jpg)
[<img src="website/assets/screenshots/hdr-lights-in-the-sky.jpg" width="320" alt="Goody - Lights in the Sky in Ultra HDR">](website/assets/screenshots/hdr-lights-in-the-sky.jpg)
[<img src="website/assets/screenshots/hdr-trichromatic-mind-games.jpg" width="320" alt="Goody&#x27;s Trichromatic Mind Games in Ultra HDR">](website/assets/screenshots/hdr-trichromatic-mind-games.jpg)

*Preset credits*

- [Martin - liquid arrows](website/assets/screenshots/hdr-liquid-arrows.jpg)
- [bdrv + al - temporary displacement beacon...1a (Stahl’s music response mix spiralingling)](website/assets/screenshots/hdr-displacement-beacon.jpg)
- [YoheiNishitsuji - Martin - MilkDrop2077 - Fractal Pumpkin2](website/assets/screenshots/hdr-fractal-pumpkin.jpg)
- [Goody - Lights in the Sky](website/assets/screenshots/hdr-lights-in-the-sky.jpg)
- [Goody's Trichromatic Mind Games](website/assets/screenshots/hdr-trichromatic-mind-games.jpg)

Press **Ctrl+H** or select **HDR output** in either context menu. HDR is session-only and starts disabled. Menu toggles are silent; Ctrl+H displays the enabled/disabled notification. Errors and fallback messages remain visible. HDR presentation follows the player device's VSync/presentation interval instead of forcing unsynchronized output. The existing FPS limiter remains shared by HDR and SDR; explicitly unsynchronized device modes are still supported. Enable Windows HDR first on a compatible display. Unsupported systems, disabled HDR, unsupported modes, or GPU failures fall back to SDR.

HDR uses an FP16 scRGB display swap chain. **Warp feedback and blur textures retain their original formats in both modes.** Enabling HDR does not replace those textures, reset their history, or change the preset's feedback clipping. Preset shader source is not rewritten or injected. Shader-only final composites render into an FP16 display target, preserving over-range values without feeding them back into the preset. Legacy fixed-function composites use a private temporary target with the original SDR backbuffer format; gamma/echo and Brighten, Darken, Solarize and Invert retain their original per-pass clamping and rounding. During a mixed classic/shader transition, only the classic pass uses that normalized target; it is copied back to FP16 before the shader pass blends into it. This preserves native shader highlight headroom in both transition directions instead of clamping the entire transition to SDR. The completed legacy image is copied to the HDR display target before webcam top mode, sprites, animated titles and lyrics. The temporary target is never used as preset feedback or a blur input. Legacy composite operations retain their normalized color range and original filter behavior. After those operations, the display transfer can expand bright highlights into HDR; it does not recover clipped detail.

A separate display shader decodes the legacy renderer's sRGB-range colors, matches Windows SDR reference white, and compresses over-white highlights towards the display's reported peak without a fixed 1000-nit cap. Over-range legacy colors use a continuous linear extension of the sRGB decode curve; this avoids exponentiating large artistic shader values into extreme highlights. Negative and non-finite color channels are discarded. The mapping preserves linear RGB ratios through the highlight shoulder, with no automatic exposure. After webcam top mode and user sprites, before titles, lyrics and information overlays, display-only highlight expansion lifts bright preset luminance smoothly above SDR white. This works for classic presets and normalized shader composites as well as over-range shaders. Linear luminance at or below 0.5 is unchanged, and a common RGB gain preserves linear color ratios. The existing highlight-strength setting controls expansion; zero disables it, and it is bypassed when the display has no headroom. Classic-only composites fuse this operation into their existing transfer unless top webcam mode or sprite slots are active; mixed classic/shader transitions defer expansion until both passes have been blended; those layers defer expansion until after camera and sprite blending so the displayed image is processed once; sprite burn-in retains its original feedback path; shader composites use a reusable FP16 temporary and two full-screen copies. That additional display work can reduce FPS.

Animated song titles and lyrics use a dedicated glyph shader while HDR is active. Glyph RGB is decoded before applying the separately configured title or lyric brightness multiplier (default 1.5), then passed through the bounded HDR output mapping. Fade alpha and the title shadow pass are not brightened. The animated title uses an explicit HDR vertex shader for its XYZ mesh, preserving the existing world/view/projection transforms and supplying glyph color/UV coordinates directly; graphics state is restored after the title draw. The binding checks the active display surface, so title burn-in and preset feedback retain their original rendering. With HDR disabled, both renderers retain their original SDR path. Top webcam mode and user sprites share the preset highlight expansion, applied once after their display blending. Information overlays remain at Windows reference white; titles and lyrics use their separate brightness controls. Disabling HDR restores ordinary SDR presentation. No pixel-comparison mask is used to guess which pixels are text.

Press **Ctrl+X** or choose **Save screenshot** to capture the visualizer. With HDR active, BeatDrop saves an Ultra HDR JPEG with a tone-mapped SDR base and an embedded HDR gain map in `BeatDrop Resources/screenshots`. Gain-map-aware viewers can show HDR on supported displays. Other viewers show the SDR base. With HDR off, screenshots use ordinary SDR PNG. The HDR screenshot uses the completed frame before the informational UI without advancing preset feedback. HDR presentation fallback continues to use a tone-mapped SDR copy. Spout continues to use a separate SDR export.

This is real floating-point HDR **presentation**, with native highlight headroom where the final composite supplies it. A legacy preset that already clips its colors, or generates everything in its normalized warp/feedback stage, can have its displayed highlights expanded but does not acquire new highlight detail or a wider gamut. Preserving those presets' feedback behavior takes priority over forcing all internal render targets to float. The final composite may reveal previously clipped highlights, and legacy blending still follows the preset's existing color conventions; this is not a complete scene-linear rewrite of MilkDrop. GPU sharing and the FP16 display target can lower FPS. Visual verification on an HDR display is still required.

Implementation guidance: [Microsoft: Advanced Color and HDR](https://learn.microsoft.com/en-us/windows/win32/direct3darticles/high-dynamic-range) (scRGB, SDR reference white, display capability changes and tone mapping). Display changes invalidate the presenter and restore SDR; GPU transfer queries and the copy shader are reused while the presenter is active.

Initial supported scope: ordinary windowed/borderless presentation on one HDR monitor. Cropped/stretch canvases, VJ text-window mode, transparency, and exclusive fullscreen fall back to SDR. Monitor/HDR changes fall back to SDR; re-enable after moving to a suitable monitor. The existing SDR path remains available on Windows 7/8/8.1. This does not add Windows HDR output to those systems.

### Renderer: Direct3D 11 or Direct3D 9

BeatDrop draws through its own layer in `vis_milk2/dx11`, which keeps the Direct3D 9 drawing model MilkDrop was written for and runs it on Direct3D 11 (the default) or on Direct3D 9. Set `nRenderer=11` or `nRenderer=9` under `[settings]` in `beatdrop.ini`, or start BeatDrop with `-dx11` or `-dx9`; the choice applies at start-up. If the chosen renderer cannot create a device, the other one is tried. HDR output needs the Direct3D 11 renderer.

The two renderers are separate paths:

- **Direct3D 11** compiles shaders with `d3dcompiler_47.dll`, loads images through WIC (with its own readers for TGA and DDS) and caches compiled shaders as `.dx11shader9`. Preset shaders written for the old compiler are adjusted on the fly where newer HLSL is stricter (reserved words such as `line` and `point`, a variable read in its own initialiser, a variable named like a built-in function), and `sqrt`, `log`, `pow`, `asin`, `acos` and division by zero follow the Direct3D 9 rules, so a preset that relies on them does not turn black.
- **Direct3D 9** is the legacy path: the portable `d3dx9_43.dll` and `d3dx9_31.dll` from `BeatDrop Resources/dlls`, preset shaders compiled unchanged by the legacy D3DX compiler and cached as `.shader`, and images loaded by D3DX. If the D3DX libraries cannot be loaded it still runs, compiling with `d3dcompiler_47.dll` instead (cached as `.dx9shader3`).

Text is drawn through GDI on both. Building needs the legacy DirectX SDK (June 2010) for the D3DX headers, `d3dx9.lib` and the redistributable cabinets, through `DXSDK_DIR`.

### Portable HDR dependencies

HDR loads `d3d11.dll` and `dxgi.dll` from Windows only. These core runtime DLLs are not bundled or overridden. The shader compiler is loaded from Windows first; if unavailable, BeatDrop tries `BeatDrop Resources/dlls/x86/d3dcompiler_47.dll` or `dlls/x64/d3dcompiler_47.dll`, matching the executable. MSBuild's portable packaging step copies this optional compiler from the installed Windows SDK's `Redist/D3D` folder when available. Use that redistributable, not a copy from System32. No new startup imports are added; missing graphics components leave HDR unavailable and preserve the SDR fallback. This does not add HDR output to Windows 7, 8 or 8.1. Cross-version runtime compatibility still requires testing on those systems.

### HDR calibration

Open **HDR calibration...** from either context menu. Each setting has a slider and an editable number box. Dragging a slider updates its number; entering a valid number updates the slider without rounding the typed value. Brightness/curve sliders use 0.001 steps; luminance sliders use 1-nit steps, while the number boxes also accept fractional nits. The modeless window allows normal rendering and menus to continue. Valid slider and number-box changes preview immediately. **Apply** validates all boxes and saves; **Close** saves the last accepted preview values. Incomplete/out-of-range typing and inconsistent reference-white/peak pairs do not affect rendering. **Reset defaults** immediately restores and saves defaults.

| Control | Default | Meaning |
|---|---|---|
| Reference white | 0 (automatic) | Windows reference white; override in nits, up to 1000 |
| Display peak | 0 (automatic) | Reported monitor peak; override up to 10000 nits, at least reference white |
| Highlight strength | 1 | 0-4; expands bright preset luminance and controls over-white highlights (0 disables expansion) |
| Highlight compression | 1 | 0.25-4; higher values compress highlights more strongly |
| Title brightness | 1.5 | 0.1-4 linear RGB multiplier for visible title glyphs |
| Lyrics brightness | 1.5 | 0.1-4 linear RGB multiplier for lyric glyphs |

The corresponding `[settings]` INI entries are `fHdrPaperWhiteNits`, `fHdrPeakNits`, `fHdrHighlightStrength`, `fHdrCompression`, `fHdrTitleBrightness`, and `fHdrLyricsBrightness`. No automatic scene exposure is used. The settings affect display conversion and SDR exports only; HDR-off rendering, preset shader source, feedback/blur formats, and title burn-in retain their existing paths. Defaults follow Windows and monitor metadata; a peak override is a calibration choice, not a measurement of the display.

---------------------------------------------------------------------------------------------------------------------------------------------
## INTEGRATED WITH [PROJECTM-EVAL](https://github.com/projectM-visualizer/projectm-eval) FOR OPTIMIZATION
BeatDrop now features [projectM Expression Evaluation Library](https://github.com/projectM-visualizer/projectm-eval), which replaces [Nullsoft Expression Evaluation Library](https://github.com/projectM-visualizer/milkdrop2/tree/master/src/ns-eel2) for portability, compile time + speed optimization and assembly-free.

---------------------------------------------------------------------------------------------------------------------------------------------
## NO AUDIO CUTOFF WHILE AUDIO OUTPUT DEVICE CHANGE, SAMPLE RATE CHANGE OR DISCONNECTION
To not break the listening sessions or DJ sessions, BeatDrop will no longer interrupts the audio reaction while the audio device is changed, sample rate is changed or the device disconnection happens. Also no need to restart. ;)

# BEFORE COMPILING THE CODE

* First of all, [Visual Studio 2022 or above](https://visualstudio.microsoft.com/vs) is now required.
* Workloads required before compiling:
![Workloads required to use with Visual Studio 2022](https://github.com/user-attachments/assets/3eeeccb3-c23a-4580-9315-7e1062cbc2ef)

![DesktopDevOptionalSettings](https://github.com/user-attachments/assets/a1d9955a-867c-4a92-87d4-0526a4b54d3b) ![GameDevOptionalSettings](https://github.com/user-attachments/assets/94b79e4d-ed6c-4b78-9bce-611b005f7414) ![NETDesktopDevOptionalSettings](https://github.com/user-attachments/assets/cc532fd5-af19-4413-86ff-74820b4f265d)

* CMake is now obligatory to install! Look at the name from Desktop development with C++ category below and check this box. [projectM-eval](https://github.com/projectM-visualizer/projectm-eval) library is now integrated in.

![CMake optional library checked](https://github.com/user-attachments/assets/219d03a0-3c16-42ef-a05d-1374ae7ee3a8)

* After that, please change from debug to release and build it.

# HOW TO COMPILE THE CODE AND UPDATE/INTEGRATE PROJECTM-EVAL LIBRARY CORRECTLY

BeatDrop now uses [projectM-eval](https://github.com/projectM-visualizer/projectm-eval) library, a drop-in replacement of Nullsoft Expression Evaluation Library, which it's assembly-free and it uses much faster instructions than i386 instructions that achieves preset compilation performance optimization. [projectM-eval](https://github.com/projectM-visualizer/projectm-eval) also performs a few compile-time optimizations like replacing larger constant expressions with a simple value.

Steps on how to compile BeatDrop with [projectM-eval](https://github.com/projectM-visualizer/projectm-eval) library:

## Known-good build steps for video support

BeatDrop's video support uses FFmpeg through vcpkg. These steps are the shortest reproducible path for a working executable.

1. Install Visual Studio 2022 or higher with the Desktop development with C++ workload, CMake tools, and the Windows 10/11 SDK.
2. Make sure the `vcpkg package manager` is checked on any workflows.
3. Vcpkg's manifest mode is enabled by default. Install dependencies for the architecture you are building: `vcpkg install --triplet x86-windows` or `vcpkg install --triplet x64-windows`.
4. Make sure `lib\projectM_eval.lib` and `lib\projectM_ns-eel2.lib` exist. If they are missing, build/copy them using the projectM-eval steps below.
5. Open `BeatDrop.sln` in Visual Studio and select one of these configurations:

   | Configuration | Platform | Executable |
   | --- | --- | --- |
   | `Release_x86` | `Win32` | `BeatDrop_x86.exe` |
   | `Release_OldOS_x86` | `Win32` | `BeatDrop_OldOS_x86.exe` |
   | `Release_x64` | `x64` | `BeatDrop_x64.exe` |
   | `Release_OldOS_x64` | `x64` | `BeatDrop_OldOS_x64.exe` |

   Or build from a Developer PowerShell:
```
msbuild BeatDrop.sln /m /p:Configuration=Release_x86 /p:Platform=Win32
msbuild BeatDrop.sln /m /p:Configuration=Release_OldOS_x86 /p:Platform=Win32
msbuild BeatDrop.sln /m /p:Configuration=Release_x64 /p:Platform=x64
msbuild BeatDrop.sln /m /p:Configuration=Release_OldOS_x64 /p:Platform=x64
```
6. Each configuration writes to its own directory under `vis_milk2`, then copies its executable to `BeatDrop`. Required DLLs are placed in `BeatDrop Resources\dlls\x86` or `BeatDrop Resources\dlls\x64`. Build and run one architecture at a time locally. GitHub Actions produces separate, self-contained artifacts for each architecture.
7. Run the matching executable from the `BeatDrop` folder. It automatically loads the DLLs for its own architecture from `BeatDrop Resources\dlls`.

⚠️  Please note that disabling vcpkg manifest mode will give you some errors or missing libraries, so you need to manually install libraries with the command line.

### Source lines in crash reports

The crash dialog reports the module, address, offset, and BeatDrop version. Both GitHub build workflows also embed a compact table of instruction ranges, filenames, and line numbers for BeatDrop's own code. The PDB and build tool stay in the runner's temporary directory, outside the uploaded package.

Local builds can opt in to embedding the same table. From Developer PowerShell:

```powershell
msbuild BeatDrop.sln /t:Rebuild /p:Configuration=Release_x64 /p:Platform=x64 /p:BeatDropEmbedCrashLines=true
```

For Visual Studio, set the option before opening the solution, then choose **Rebuild Solution**:

```powershell
$env:BeatDropEmbedCrashLines = 'true'
devenv BeatDrop.sln
```

The build embeds the table before the normal post-build packaging step. The PDB and helper stay under `%LOCALAPPDATA%\BeatDrop\PrivateSymbols` by default. Override the private folder with the `BeatDropCrashSymbolDir` MSBuild property if needed. Sign the executable after embedding.

The ordinary build still reports the module and offset if the table is absent. External DLLs report their own module and offset.

## First method: Using [vcpkg](https://vcpkg.io)

1. Vcpkg options from the project configuration are enabled by default. If you want to disable them for building as local files, look at the second method.
2. First update your baseline by clicking View -> Terminal, then type vcpkg x-update-baseline.
3. Compile your code. Vcpkg automatically generates the projectM-eval library using CMake.
4. It will receive an error about one of the libraries: `Invalid or corrupt file: cannot read at 0x536E` (projectM_ns-eel2.lib).
5. The generated files are in `vcpkg_installed\<triplet>\lib`. Copy both libraries for the architecture you are building, then paste them into the `lib` folder from the main source code folder.
6. (Optional) Copy the ns-eel header from the same step from 5., but in include\projectm-eval\ns-eel2, then paste it to ns-eel-shim folder, still from the main source code folder.
7. Now build/compile the code and you are ready to go. If you see that your output gives "1 up to date", clean the selected configuration and compile it again.
8. Check the generated executable in its matching `vis_milk2\Release_*` directory; the post-build step copies it into the `BeatDrop` folder.

## Second method: Using [CMake](https://cmake.org) (for latest version build)

Before this, [Git](https://git-scm.com) is required for cloning repositories.

1. Make sure you have disabled the vcpkg feature (if you want). First go to Project from toolbar, click properties, then go to Configuration Properties -> vcpkg, then turn the first two options off. It should look like this:
<img width="786" height="544" alt="image" src="https://github.com/user-attachments/assets/f1351a8b-e03c-4379-a13b-ae3804fd9c3b" />

If you want to turn back on, do the same step, then change them to "Yes".

2. Use [Visual Studio](https://visualstudio.microsoft.com/vs)'s terminal (View from toolbar -> Terminal) or PowerShell. Clone the repository as a local package.
```
git clone https://github.com/projectM-visualizer/projectm-eval.git
cd projectm-eval
git fetch --all (if needed)
```
3. Go to your main code folder -> projectm-eval -> CMakeLists.txt, look at BUILD_NS_EEL_SHIM option, then turn it on.

For example: `option(BUILD_NS_EEL_SHIM "Build and install the ns-eel2 compatibility API shim." ON)`

4. Build and install the projectM-eval library using CMake.
```
mkdir your_build_folder
cd your_build_folder
cmake -A Win32 ..
# Use `cmake -A x64 ..` when building the x64 projectM-eval libraries.
cmake --build . --config "Release" --parallel
cmake --install . --prefix your-installation-folder-name-here.
```
5. Now do the same steps as step 4 and 5, but look at your main code folder -> projectm-eval -> your build folder -> your CMake installation folder you provided, then there are include headers and library files installed in. If you want to copy only header or library files, then look at them inside.
6. Now build/compile and it should be working. Again, look at the step 8 from the first method after you built/compiled.

If you have problems, ask me on Discord, Twitter or Instagram.

# BEFORE YOU RUN BEATDROP

BeatDrop uses the Direct3D 11, Direct3D 9 and shader compiler components that are part of Windows, so no DirectX runtime or SDK has to be installed.

Microsoft Visual C++ 2015-2022 Redistributable is also required to run. You can get it from [system requirements](https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer#system-requirements) category.

BeatDrop now has a Spout integration! It's now supported to route the visual to any apps, such as [NestDrop](https://nestimmersion.ca/nestdrop.php), [Resolume Arena](https://www.resolume.com/software/avenue-arena), [OBS](https://obsproject.com) ([as plug-in](https://github.com/Off-World-Live/obs-spout2-plugin)) and so much more.

Download Spout: https://spout.zeal.co

# HOW TO USE BEATDROP

1. Easily run BeatDrop!
2. Open [YouTube](https://www.youtube.com), [Spotify](https://open.spotify.com), [AIMP](https://www.aimp.ru) or any media players/audio sources and let them play! (Yes! It reacts to all the audio sources)
3. Watch them react and enjoy! 👌🪩

Get started by pressing F1 to get a list of hotkeys and functionalities.

# USAGE

You can use BeatDrop for parties, karaoke, music videos, DJ mixes and so on, but you must credit this repo if you used this! I am not even angry anymore if you didn't credit this, but use #beatdrop, #beatdropmusicvisualizer or BeatDrop as tags, then I'll look at them.

# MILKDROP MEGAPACK - GET ALL THE MILKDROP PRESETS

If you want to have all the MilkDrop presets in your own, just download [this MegaPack](https://drive.google.com/file/d/1DlszoqMG-pc5v1Bo9x4NhemGPiwT-0pv/view), then extract them to your BeatDrop folder (ex: to BeatDrop Resources folder).

# FEATURED WEBSITES

[![Softpedia](https://upload.wikimedia.org/wikipedia/commons/f/f4/Softpedia_logo.svg)](https://www.softpedia.com/get/Multimedia/Audio/Other-AUDIO-Tools/BeatDrop-Music-Visualizer.shtml)

[![AlternativeTo](https://alternativeto.net/static/icons/a2/org-icon.png)](https://alternativeto.net/software/beatdrop/about/)
[<img src="https://vjun.io/uploads/organization/profile_image/1/aa1adb2e-fff9-4492-9544-7f15dd17152e.png" alt="VJ Union" style="width:20%; height:auto;">](https://vjun.io/vdmo/beatdrop-music-visualiser-with-spout-1hof)
[![iTechGuides](https://www.itechguides.com/wp-content/themes/itg-prime/assets/favicon-192.png)](https://www.itechguides.com/products/beatdrop-music-visualizer/)

[The Audio File](https://audio-file.org/2023/10/13/beatdrop-music-visualizer/)

[Spout Open-Source Projects](https://leadedge.github.io/spout-projects.html#OfficialIncubo)

[Opensource-DVD](https://www.opensource-dvd.de/programme/beatdrop.htm)

[Never Complete Only Abandoned](https://publish.obsidian.md/xybre/permalink/73b8a0f5-2464-4404-929b-42a5d3c451fd)

# FOLLOW ME ON ANY SOCIAL NETWORKS

[<img src="https://static.vecteezy.com/system/resources/previews/042/148/611/non_2x/new-twitter-x-logo-twitter-icon-x-social-media-icon-free-png.png" alt="X" style="width:10%; height:75%;">](https://x.com/BeatDropVis)
[<img src="https://static.vecteezy.com/system/resources/previews/018/930/718/non_2x/discord-logo-discord-icon-transparent-free-png.png" alt="Discord (Join server)" style="width:10%; height:75%;">](https://discord.gg/rp5cBDtGuM)

# STAR HISTORY

<a href="https://star-history.dera.page/#OfficialIncubo/BeatDrop-Music-Visualizer&Date">
 <picture>
   <source media="(prefers-color-scheme: dark)" srcset="https://star-history.dera.page/svg?repos=OfficialIncubo/BeatDrop-Music-Visualizer&type=date&theme=dark" />
   <source media="(prefers-color-scheme: light)" srcset="https://star-history.dera.page/svg?repos=OfficialIncubo/BeatDrop-Music-Visualizer&type=date" />
   <img alt="Star History Chart" src="https://star-history.dera.page/svg?repos=OfficialIncubo/BeatDrop-Music-Visualizer&type=date" />
 </picture>
</a>

# ☕ SUPPORT THE DEVELOPMENT

BeatDrop Music Visualizer is free and open-source software built with dedication and hard work. If you find this project useful, consider supporting its ongoing maintenance, performance optimizations, and future feature development on Ko-fi!

[![Support my hard work on Ko-fi!](https://img.shields.io/badge/Ko--fi-Support%20me!-8A2BE2?style=flat&logo=ko-fi&logoColor=white)](https://ko-fi.com/officialincubo_)

*Every contribution helps keep the project active and continuously updated.*

**Supporters:**
- hatecubed - first supporter, 10$

---------------------------------------------------------------------------------------------------------------------------------------------

# ORIGINAL REPOSITORY DESCRIPTION

BeatDrop is a stand-alone implementation of the amazing Milkdrop2 Winamp plug-in.
It lets you experience the stunning visual 2D effects with your music player of choice. No additional configuration steps needed! Just start BeatDrop and play your music.
Use BeatDrop with your favourite:

* Music player:
  [foobar2000](https://www.foobar2000.org/),
  [VLC media player](https://www.videolan.org/vlc/index.html),
  [Clementine](https://www.clementine-player.org/),
  [AIMP](https://www.aimp.ru/),
  ...
* Web-based player:
  [SoundCloud](https://soundcloud.com/),
  [YouTube](https://www.youtube.com/),
  [Vimeo](https://vimeo.com/),
  ...
* Internet Radio station:
  [SomaFM](https://somafm.com/),
  [DI.FM](https://www.di.fm/),
  [RauteMusik.FM](https://www.rm.fm/),
  ...

# System Requirements
* OldOS build (without SMTC): Windows Vista, Windows 7, Windows 8, Windows 8.1, Windows 10, Windows 11
* Normal build: Windows 8.1, Windows 10, Windows 11; automatic global SMTC session features require Windows 10 version 1809 or later
* Minimum 2GB of RAM required
* WASAPI - compatible sound card
* [DXVK](https://github.com/doitsujin/dxvk) for Vulkan, DirectX 9 or higher - compatible GPU
* Windows includes Direct3D 11 and Direct3D 9, so the DirectX End-User Runtime is not required.
* [Microsoft Visual C++ 2015-2022 Redistributable](https://www.microsoft.com/en-us/download/details.aspx?id=52685) ([Mirror](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist?view=msvc-170)) or [Microsoft Visual C++ Redistributable All-in-One](https://www-techpowerup-com.cdn.ampproject.org/v/s/www.techpowerup.com/download/visual-c-redistributable-runtime-package-all-in-one/?amp=&amp_gsa=1&amp_js_v=a9&usqp=mq331AQIUAKwASCAAgM%3D#amp_tf=De%20la%20%251%24s&aoh=17542342520002&referrer=https%3A%2F%2Fwww.google.com&ampshare=https%3A%2F%2Fwww.techpowerup.com%2Fdownload%2Fvisual-c-redistributable-runtime-package-all-in-one%2F) (optional)

# Acknowledgements
Special thanks to:

* Ryan Geiss & Rovastar (John Baker) - Original [MilkDrop](https://www.geisswerks.com/milkdrop/) visualization plug-in for [Winamp](https://winamparchive.org/) [(Source Code)](https://sourceforge.net/projects/milkdrop2/)
* [oO-MrC-Oo](https://github.com/oO-MrC-Oo) - [XBMC Plug-in](https://github.com/oO-MrC-Oo/Milkdrop2-XBMC)
* Casey Langen ([@clangen](https://github.com/clangen)) - [milkdrop2-musikcube](https://github.com/clangen/milkdrop2-musikcube)
* Matthew van Eerde ([@mvaneerde](https://github.com/mvaneerde)) - [loopback-capture](https://github.com/mvaneerde/blog)
* projectM Team ([Kai Blaschke](https://github.com/kblaschke)) - [projectM-eval](https://github.com/projectM-visualizer/projectm-eval), contributor
* Lynn Jarvis ([@leadedge](https://github.com/leadedge)) - [BeatDrop for Spout](https://github.com/leadedge/BeatDrop), [Spout](https://spout.zeal.co), contributor
* Patrick Pomerleau @ Nest Immersion ([@nestdome](https://www.instagram.com/nestdome)) - helper, contributor, feature integrations to NestDrop
* [IkeC](https://github.com/IkeC) - contributor, [Milkwave](https://github.com/IkeC/Milkwave) Developer
* [MilkDrop2077](https://github.com/milkdrop2077) - contributor and much inspiration from him, [MilkDrop 3](https://milkdrop3.com) developer
* [thnikkaman (Goury on Discord)](https://github.com/thnikkaman) - very good guy, contributor
* Me, [u/Decent-Tangerine4998](https://www.reddit.com/user/Decent-Tangerine4998) and [martin (Nitorami)](https://forums.winamp.com/member/252823-nitorami) - Tester
* [martin (Nitorami)](https://forums.winamp.com/member/252823-nitorami) - the preset legend, tested the FFT shader audio processing and suggested me with a helpful RMS normalization & self-implemented to it
* [wb-harvey](https://github.com/wb-harvey) - contributor
* ...and all the preset authors and contributors!

# License

[license]: #license

This repository is licensed under the 3-Clause BSD License ([LICENSE](LICENSE) or [https://opensource.org/licenses/BSD-3-Clause](https://opensource.org/licenses/BSD-3-Clause)) with the exception of where otherwise noted.

Although the original Matthew van Eerde's [loopback-capture](https://github.com/mvaneerde/blog) project didn't explicitly state the license, the author has been kind enough to provide the [license clarification](
https://blogs.msdn.microsoft.com/matthew_van_eerde/2014/11/05/draining-the-wasapi-capture-buffer-fully/)

> ## Sunny March 29, 2015 at 11:06 pm
> Hi. Just wondering is this open source? I'm looking for something like this for my school project.
>
> ## Maurits [MSFT] March 30, 2015 at 8:35 am
> @Sunny do with the source as you like.

All changes in this repository to the original Matthew's code are published either under the terms of BSD license or the license provided by original author.

# Contributions

Unless you explicitly state otherwise, any contribution intentionally submitted for inclusion in the work by you, shall be licensed as above.
