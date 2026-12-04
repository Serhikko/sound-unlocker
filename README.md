# SoundUnlocker — Windows System-Wide 600% Audio Booster

[![Build & Test (Windows x64)](https://github.com/Serhikko/sound-unlocker/actions/workflows/build.yml/badge.svg)](https://github.com/Serhikko/sound-unlocker/actions/workflows/build.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

Unlock Windows audio beyond the standard 100% OS limit — up to **600% (+15.6 dB)** — across **all Windows applications** (Spotify, YouTube, Chrome, VLC, Discord, movies, and games). Inspired by the 600% browser volume extension, built as a fast, lightweight, native 64-bit Windows C++20 desktop app with zero runtime dependencies.

## Screenshots

| Boost & Live Stereo Meter | 3-Band EQ & Per-App Mixer | Engine Setup & Safety |
| :---: | :---: | :---: |
| ![Boost Tab](assets/screenshots/boost.png) | ![EQ and Mixer Tab](assets/screenshots/eq-mixer.png) | ![Engine and Setup Tab](assets/screenshots/engine-setup.png) |

## Features

- **0% – 600% System-Wide Volume Boost**: Smooth Direct2D slider with a magnetic `100%` unity detent, mouse-wheel fine control, quick presets (`100%`, `150%`, `200%`, `300%`, `450%`, `600%`), and live dB badge.
- **Built-In Anti-Clip Speaker Protection (`SoundUnlockerDSP.dll`)**:
  - **Safe Limiter** *(recommended)*: Custom 64-bit 3.5 ms lookahead stereo-linked brickwall limiter that amplifies quiet audio up to 6× while holding loud transients cleanly under `-0.3 dBFS` instead of crackling.
  - **Soft Clip**: Zero-latency warm analog-style `tanh` saturation for maximum perceived loudness.
  - **Raw Boost**: Unmodified digital gain.
- **Dual System-Wide Engines**:
  1. **Equalizer APO Mode *(Recommended — ~0 ms latency)***: Integrates directly into Windows' native audio pipeline (`audiodg.exe`) via [Equalizer APO](https://sourceforge.net/projects/equalizerapo/) and our custom 64-bit VST2 plugin `SoundUnlockerDSP.dll` (or native Equalizer APO preamp/filters).
  2. **Virtual Cable WASAPI Mode**: Built-in real-time low-latency WASAPI audio router (captures from VB-Cable / VoiceMeeter → runs our DSP booster + limiter → plays directly to your headphones or speakers).
- **3-Band Musical Equalizer**: Low-shelf Bass (`110 Hz`), peaking Vocal/Mid (`1.8 kHz`), and high-shelf Treble (`7.5 kHz`) with 6 presets (`Flat`, `Music`, `Bass`, `Movies`, `Voice`, `Night`).
- **Live Stereo VU Meter & Per-App Volume Mixer**: Real-time L/R output peak meters via passive WASAPI loopback, Windows Master Volume sync, built-in `▶ Test Boost` stereo chord preview, and per-application volume/mute sliders.
- **System Tray & Global Hotkeys** (works inside any app or game):
  - `Ctrl + Alt + Up` — Boost `+25%`
  - `Ctrl + Alt + Down` — Lower `-25%`
  - `Ctrl + Alt + 0` — Reset to `100%`
  - `Ctrl + Alt + B` — Toggle Boost ON / Bypass

## Quick Start

1. Download **`SoundUnlocker-win64.zip`** from the [Releases](https://github.com/Serhikko/sound-unlocker/releases) page (or build from source below) and extract it.
2. Run **`SoundUnlocker.exe`**.
3. Open the **Engine & Setup** tab (or click the status indicator at the top):
   - **Recommended (~0 ms latency — Equalizer APO)**:
     1. Click **Install Now** to download & install Equalizer APO, then tick your Headphones / Speakers in its Configurator.
     2. Click **Fix Access** (adds `Include: soundunlocker.txt` to `config.txt` while elevated and grants **only your Windows account** modify access to `soundunlocker.txt`, leaving Equalizer APO's `config\` folder and `config.txt` admin-only) and **Install VST** (installs `SoundUnlockerDSP.dll` into Equalizer APO's `VSTPlugins` folder as read-only).
     3. Restart audio/PC once if prompted by Equalizer APO, then click **Re-check**.
   - **Alternative (VB-Cable Direct Mode)**:
     1. Install [VB-Cable](https://vb-audio.com/Cable/) and set Windows default playback to `CABLE Input`.
     2. Switch to **Virtual Cable (WASAPI)** in the Engine tab, select `CABLE Output` → your Headphones/Speakers, and click **Start**.
4. Drag the **Volume Boost** slider up to **600%** — every app on Windows gets boosted cleanly.

> **Ear & Speaker Safety Note**: Pushing small laptop speakers or sensitive headphones to 600% can cause physical distortion or hearing fatigue. Keep **Safe Limiter** enabled, or toggle **Ear safety cap (300%)** under *Engine & Setup → Preferences & Safety*.

## Building From Source

Requires Windows 10/11 (x64) and [MSYS2 UCRT64](https://www.msys2.org/) `g++`:

```powershell
.\build.ps1 -Clean -Test
```

This compiles fully standalone 64-bit binaries (zero third-party runtime DLLs) into `build\`:
- `build\SoundUnlocker.exe` — Native Direct2D + WASAPI + System Tray GUI
- `build\SoundUnlockerDSP.dll` — Custom 64-bit VST2 Limiter & Boost plugin
- `build\setup-engine.ps1` — One-click Equalizer APO setup helper

## Project Structure

```text
sound-unlocker/
├── src/
│   ├── dsp/dsp_core.hpp          # Stereo 600% gain, 3.5 ms lookahead brickwall limiter, 3-band biquad EQ
│   ├── vst/vst2_plugin.cpp       # 64-bit VST 2.4 C ABI plugin (SoundUnlockerDSP.dll)
│   ├── audio/eqapo_backend.*     # Equalizer APO auto-detection & atomic config manager
│   ├── audio/wasapi_engine.*     # WASAPI loopback VU meter, per-app mixer, Virtual Cable router, test synth
│   ├── core/settings.*           # Persistent settings & Start-with-Windows helper
│   ├── ui/main_window.*          # Hardware-accelerated Direct2D/DirectWrite dark UI, tray & global hotkeys
│   └── main.cpp                  # Entry point, DPI awareness, single-instance guard, --self-test
├── scripts/
│   ├── setup-engine.ps1          # Elevated setup helper for Equalizer APO permissions & VST installation
│   └── generate-icon.ps1         # Multi-resolution .ico generator
├── tests/
│   └── test_soundunlocker.cpp    # Automated DSP, live VST2 LoadLibrary host, and Equalizer APO config tests
└── build.ps1                     # One-command build & test script
```

## Security & Verifying Releases

- **Least-privilege setup:** `setup-engine.ps1` never grants `BUILTIN\Users` or `Everyone` write access to `Program Files\EqualizerAPO\config`. While elevated, it appends `Include: soundunlocker.txt` to `config.txt`, grants modify rights **only to the invoking user's SID** on the single file `soundunlocker.txt`, and installs `SoundUnlockerDSP.dll` read-only (`ReadAndExecute`). *(Note: Equalizer APO itself parses `VSTPlugin:` paths from included configs inside `audiodg.exe`, which is why write access is strictly scoped to your own account rather than all local users.)*
- **Zero telemetry / offline-only:** SoundUnlocker makes no background network connections (the only external links open Equalizer APO's or VB-Cable's official download pages in your browser when you click their setup buttons).
- **Verifying CI releases:** Tagged releases (`v*`) are compiled directly by GitHub Actions (with commit-SHA-pinned workflows) alongside `SHA256SUMS.txt` and a signed GitHub build provenance attestation:
  ```powershell
  Get-FileHash .\SoundUnlocker-win64.zip -Algorithm SHA256
  gh attestation verify .\SoundUnlocker-win64.zip -R Serhikko/sound-unlocker
  ```
  *(Binaries are not Authenticode-signed with a paid EV certificate, so Windows SmartScreen may show an "Unknown publisher" warning — you can always inspect the source and build locally with `.\build.ps1 -Clean -Test`.)*

## License

[MIT](LICENSE)
