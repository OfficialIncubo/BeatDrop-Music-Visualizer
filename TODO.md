# Future plans

* \[ ] ImGui support for ease-of-use: https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer/issues/35 - migrated to BeatDrop GUI/BeatDrop VJ; coming soon
* \[ ] Aero-like Effect (For example, Nomi's Video: (https://x.com/nomimugen/status/1789240101085557050))
* \[x] Spout Input as Sprites (like NestDrop's Spout Sprites): https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer/issues/26 (HIGH PRIORITY)
* \[ ] Reviving 3D toggle functionality from MilkDrop v1.04: https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer/issues/6
* \[ ] Screensaver Support: https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer/issues/16
* \[x] Desktop Mode: https://github.com/OfficialIncubo/BeatDrop-Music-Visualizer/issues/20
* \[ ] Config Panel Program (GUI based) - migrated to BeatDrop GUI/BeatDrop VJ; coming soon
* \[ ] TCP relay support + Android/iOS Remote

# For the next (or further) version of BeatDrop
(+ means next or further versions)

v2:
- [ ] Full MilkDrop 3 Double Presets support
- [ ] MilkDrop 3's Sprites in presets support (with MILKDROP_PRESET_VERSION=300 + preset sprite code)
- [ ] DirectX 11 migration (if possible)
- More to come...

v1.7 (Codename: The new horizon of visuals):
- [ ] New shader buffers: Common, Buffer A, B, C, D along with `.milk3` file format
- [ ] break, asymmetric returns, [loop], [fastopt] support (DirectX 9 HLSL isn't capable to read)
- [ ] Shadertoy-style syntax support
- [ ] 3D waves and shapes with full Z-axis support
- [ ] Search bar on preset list: search any presets based on your typing (an idea I had 3-4 years ago)
- [ ] Syntax highlighting on init, per-frame, per-vertex and shader code
- [ ] Wave thickness option: controls thickness on custom waves and simple waveform (0 to 50; 0 is classic)
- [ ] Choose where the custom waveform/shape wants to draw: normal, background (like v1.05 beta), buffer A, B, C, D, comp and top
- [ ] New custom shapes/waves loading UI, easy to choose
- [ ] New BPM detection and audio analysis variables (see MilkDrop 3's changelog)
### New Hardcut Modes (0/2):
* \[ ] BPM (1/4/8/16/32 beats)
* \[ ] Improved Kinetronix (Visikord) Hardcut Mode (with BPM Algorithm)
- [ ] New webcam shader variables (see MilkDrop 3's changelog)
- [ ] New UI, mouse friendly, easy to interact
- [ ] ASIO support

v1.6.1+:
- [ ] [Cockos/WDL EEL2](https://github.com/justinfrankel/WDL/tree/main/WDL%2Feel2) evaluation library integration (probably replacing projectM-eval or having both) ([see doc](https://www.cockos.com/EEL2/)) [NOT PLANNED]
- [ ] Window-Independent Spout Output (https://github.com/IkeC/Milkwave/commit/946698de0341e1cde4c61e4380116629282f39e0) (CAN'T DO)

v1.6 (Codename: The eye candy of DOOM):
- [x] An hybrid transition shaders and normal transitions; people can write some custom transitions using HLSL with .fx, .hlsl or .bdtrans format (choose only one) from BeatDrop Resources/transitions folder and loads it on next preset, else the MilkDrop's built-in ones. Should be in 3 modes: HLSL, Normal and Hybrid
- [x] Visual recording with SHIFT + X
- [x] Desktop Mode rework: keep in primary monitor, choose monitors, stretch monitors
- [x] Rendering fixes: shader blur offset, custom shapes/waves coordinate placement
- [x] Webcam support: enable/disable with `W` hotkey and has three layers: deep (without burn), deep (with burn) and top (with 50% webcam renderer)
- [x] ~Offer free watermark and watermarkless downloads to GH releases and itch.io (not out yet). Watermark version should be on GH releases + itch.io and should offer the watermarkless version after paying from itch.io~ (based on [a poll](https://www.reddit.com/r/milkdrop/s/QZTEtyZ63e), I'd keep it always free, but about a separate easy-to-use VJ/GUI, not sure)
- [x] A detailed crash log screen that lets you see what happened and send logs
- [x] Fix screen timeout or idle sleep on different modes; it keeps enabled when changing from monitor stretch mode to full-screen mode, for example
- [ ] Taskbar hover buttons: previous preset, lock/unlock preset, reload preset and next preset
- [x] Ability to add open .milk file with BeatDrop

# User-proposed features:
* \[ ] _madmads_ on Discord: A hotkey to disable animated song title (or real-time song title feature)
* \[x] Fumbling_Foo: Freeze/unfreeze beat detection
* \[ ] Fumbling_Foo: Enable/Disable Mashup Functionality (CAN'T DO)
* \[ ] [@MilkDrop2077](https://github.com/milkdrop2077): Add "fft" in init, per-frame and per-vertex variables, using actual FFT texture. (NOT PLANNED)

# MilkDrop BETA Feature Revival

* \[x] Revive color-based decay (decay_r, decay_g, decay_b)
* \[x] Revive tex_cx, tex_cy and tex_capture
* \[x] For more undocumented variables, check references below:
- https://forums.winamp.com/forum/visualizations/milkdrop/milkdrop-development/213770-mini-update-beta-6-1
- https://forums.winamp.com/forum/visualizations/milkdrop/milkdrop-development/208490-sound-variable
- https://forums.winamp.com/forum/visualizations/milkdrop/milkdrop-development/205085-new-version-bug-fixes-optimizations
- https://forums.winamp.com/forum/visualizations/milkdrop/milkdrop-development/205520-next-up-per-pixel-decay
- https://forums.winamp.com/forum/visualizations/milkdrop/milkdrop-development/206241-change-the-drawing-order

# BETA Features

* \[x] Drag, Drop \& Load MilkDrop preset
* \[ ] Transparency Mode Fix for Windows 7, 8 and 8.1

There are more that it's unfeatured here. Let me know if you tell some features to be added here.

