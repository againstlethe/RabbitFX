<p align="center">
  <img src="docs/logo.svg" width="128" height="128" alt="RabbitFX Logo" />
</p>

<h1 align="center">RabbitFX</h1>

<p align="center">
  <strong>Native Anime Compositing &amp; Cinematic Lighting Plugin for VTubers in OBS Studio (Windows x64 · Zero External Software)</strong>
</p>

<p align="center">
  <strong>English</strong> | <a href="README.zh-CN.md">简体中文</a>
</p>

<p align="center">
  <a href="https://github.com/againstlethe/RabbitFX/releases/latest"><strong>Download Releases (EN &amp; ZH)</strong></a>
  &nbsp;·&nbsp;
  <a href="docs/PRESET_PACK_SPEC.en.md">Preset &amp; Cloud Layer Spec (EN)</a>
  &nbsp;·&nbsp;
  <a href="docs/PRESET_PACK_SPEC.md">预设与云端多图层规范 (中文)</a>
</p>

---

**RabbitFX** is an OBS Studio scene compositing &amp; lighting plugin **built specifically for VTubers** (Live2D, 3D avatars, VTube Studio, Warudo, PNGTubers, and virtual streamers). It blends your VTuber model seamlessly into any livestream background with real-time Japanese anime photography (**アニメ撮影 / Anime Compositing**) — delivering background light wrap, directional rim lighting, cast shadows, circular-iris depth-of-field, dual-stage anime diffusion, film halation, theatrical followspot, live stage lighting, 2.5D breathing parallax, cloud multi-layer scenes, and one-click smart scene harmonization **directly inside OBS, with zero external apps and no Spout2 relay needed**.

> **Disclaimer:** `OBS`, `OBS Studio`, and `Open Broadcaster Software` are registered trademarks of Wizards of OBS LLC. RabbitFX is an independent third-party open-source plugin for OBS Studio and is not affiliated with or endorsed by the OBS Project.

---

## Bilingual Editions (English & 简体中文)

RabbitFX ships in **two native language editions** — and **both editions include the full bilingual engine**:

| Edition | Installer File | Default Language | Live Switching |
| :--- | :--- | :--- | :--- |
| **English Edition** | `RabbitFX-v1.4.0-Setup-x64-en-US.exe` | English (`en-US`) | Click **`中文`** anytime in the installer or Dock top bar (instant, no restart) |
| **Chinese Edition (简体中文版)** | `RabbitFX-v1.4.0-Setup-x64-zh-CN.exe` | 简体中文 (`zh-CN`) | Click **`EN`** anytime in the installer or Dock top bar (instant, no restart) |
| **Portable Bundle (EN / ZH)** | `RabbitFX-v1.4.0-Portable-x64.zip` | Follows OBS locale (`zh*` → 中文, others → English) | Instant **`中文 / EN`** pill in the Dock top bar |

Your language preference is saved automatically in `%LOCALAPPDATA%\rabbitfx\language.txt` and stays in sync across OBS restarts.

---

## Core Features

- **Zero External Software & Automatic Scene Layer Splitting**
  Attach **RabbitFX (Anime Compositing Filter)** to any OBS Scene, pick your VTuber / Character source(s) in the Workbench Dock, and RabbitFX automatically splits the scene on the GPU into:
  - **BG Layer** (below character): Circular Iris Optical Bokeh DoF, Cast Shadow (`落ち影`), Aerial Haze, Ambient Light Map, Per-Layer Blur & Brightness
  - **Character Layer** (selected subject): 100% sharp focus + Background-Driven Light Wrap, Directional Rim Light (with adjustable edge softness & opacity), Auto Color-Trace, Black-Level Lift, Highlight & Face/White-Hair Protection
  - **FG Layer** (above character): Independent Foreground Bokeh DoF & 2.5D Breathing Parallax
  - **Per-Layer Controls & Split Exemptions**:
    - **Independent Per-Layer Blur, Brightness (`-3.00 ~ +2.00 EV`) & Mosaic (`0–64 px`)**: Fine-tune optical blur, physical linear exposure, and anti-flicker square pixel mosaic on any individual OBS layer (BG, Character, FG, Browser, Window, or HUD), preserving every OBS blend mode
    - **No-FX UI / HUD Layer**: Chat, alerts, and overlays completely bypass color grading, bloom, and lens distortion
    - **Sharp Focus Layer**: Keeps selected props or foreground elements razor-sharp while still sharing the scene's lighting & grade
- **16-bit Linear HDR Multi-Pass Pipeline (`GS_RGBA16F`)**
  - Highlight-preserving Circular Aperture / Vogel Disk Bokeh DoF (`BG` & `FG`)
  - Karis Anti-Flicker Dual-Kawase Bloom (`透過光`), Dual-Stage Anime Diffusion (`ディフュージョン`) with Face/White-Hair Clarity Guard, and Film Halation
  - Unified **2D Master Key Light Dial** synchronizing Rim Light, Cast Shadow, Dual Color Para (`色パラ`), Volumetric God Rays, Theatrical Followspot, and Live Stage Lighting
  - **AMD FidelityFX CAS Sharpen** (halo-free perceptual contrast-adaptive sharpening), Center-Protected Radial Chromatic Aberration, Optical $\cos^4$ Tinted Vignette, Anti-Banding Film Grain, Special FX (CRT / Fisheye / Glitch / VHS / Hologram / Targeted & Per-Layer Mosaic), Filmic Highlight Roll-Off, and standard **Adobe `.cube` 3D LUT** support
- **True 2.5D Multi-Plane Cinema Camera, Continuous Motion & Audio Beat Auto-Cam (`🎥 Cam` Tab)**
  - **Depth-Separated GPU Camera**: Pan, Zoom (`0.85×–2.40×`), Aspect-Corrected Dutch Roll (`±15°`), Optical Rack-Focus BG Bokeh, and Organic Handheld Drift — where **BG moves slower (with auto-overscan so black corners never appear)**, **Character stays 1:1 focus**, **FG rushes closer with dramatic parallax**, and **UI/Chat overlays stay 100% locked**!
  - **Per-Shot Continuous Movement & 360° Spin**: Assign independent continuous motion (*Horizontal Glide*, *Vertical Crane*, *Dolly Breathe*, *2.5D Orbit Drift*, *Pendulum Roll*, *Continuous 360° Spin*, or *One-Way Cinema Push*) with reversible speed and amplitude to each camera shot!
  - **Audio Beat-Sync Auto-Cam**: Monitor any **OBS Master Audio Track (Track 1–6)** or **individual OBS audio source** (BGM, Music Player, Desktop Audio, Mic), auto-detect live multi-band beats & BPM with a live audio/LED monitor, and automatically cut between camera shots every N beat groups (*Sequential*, *Smart Shuffle*, or *Ping-Pong*) — running natively at 60fps even when the Dock is closed!
  - **6 Silky Cinema Transition Styles**: *Smooth Dolly* (19-tap IGN cosine-Gaussian velocity motion blur), *Whip Pan* (high-speed directional/zoom blur + edge CA), *Rack Focus* (creamy iris defocus breath), *Elastic Push* (anime spring overshoot), *Light Leak* (warm anamorphic streak flash), and *Cinema Dip* (dark-velvet transition) — automatically syncing with lighting preset & OBS scene switches too!
  - **Interactive 16:9 Viewfinder, Saved Camera Shots & OBS Hotkeys**: Drag to pan, scroll to zoom, double-click to reset to Wide; includes 6 built-in VTuber shots (*Wide*, *Medium*, *Close-Up*, *Left 1/3*, *Right 1/3*, *Dramatic*) + unlimited custom shots (with `💾 Update`, optional linked lighting presets) + **7 global OBS Hotkeys** (`RabbitFX: Camera Shot #1–#6` & `Reset Wide`) ready for Stream Deck or keyboard cuts.
- **Native Qt6 Workbench Dock, Per-Scene Presets & Cinema Transitions**
  - **Multi-Scene Auto-Follow & Per-Scene Presets**: Automatically follows your active OBS scene (`🔗 Auto`), lets you attach RabbitFX to any scene in 1 click (auto-carrying matching character/HUD bindings), and lets you assign a different preset to every OBS scene — working seamlessly for both dedicated per-scene filters and shared nested-scene workflows!
  - **Silky Zero-Pop Preset Morphing & Ghost-Free BG/FG Dissolve**: Quintic optical easing, linear-light color transitions, OFF→ON/ON→OFF geometry locking, 2-phase 3D LUT crossfade, and real-time GPU linear-light BG & FG layer dissolve while your live VTuber stays 100% crisp at 60fps with zero ghosting!
  - Real-time GPU scene analyzer (**Smart Auto-Adapt**) that samples live background & character frames and generates balanced integration parameters in one click
  - Full Undo/Redo history (`Ctrl+Z`), **double-click any slider to reset to default**, one-click Reset, live **A/B Split Wipe Compare**, and real-time GPU render time telemetry
  - Instant **`中文 / EN`** live language switcher in the Dock header
- **Open-Source Core + Multi-Layer Cloud Preset Ecosystem**
  - Built-in **Multi-Layer Preset Studio** for authoring and exporting `.ovfxpreset` / `.rfxpreset` files with local or S3 / R2 / CDN background, foreground, and UI layers (with async WinHTTP download, SHA-256 verification, and permanent local caching in `%LOCALAPPDATA%\rabbitfx\cache\`). See [docs/PRESET_PACK_SPEC.en.md](docs/PRESET_PACK_SPEC.en.md).
  - The open-source repository ships the complete core plugin engine without pre-bundled commercial presets. Use Smart Auto-Adapt, save your own presets, or import `.ovfxpreset` / `.rfxpreset` / `.ovfxpack` / `.rfxpack` / `.zip` packs directly from the Dock into `%LOCALAPPDATA%\rabbitfx\presets\`.

---

## Download & Installation

### Option 1: Standalone One-Click Installer (Recommended)

1. Download your preferred installer from [GitHub Releases](https://github.com/againstlethe/RabbitFX/releases/latest):
   - **English**: `RabbitFX-v1.4.0-Setup-x64-en-US.exe`
   - **简体中文**: `RabbitFX-v1.4.0-Setup-x64-zh-CN.exe`
2. Run the installer. It automatically detects your OBS Studio installation, offers one-click **Close OBS** / **Launch OBS**, installs the plugin cleanly into `C:\ProgramData\obs-studio\plugins\rabbitfx\`, and registers a standard Windows uninstaller.
3. Open OBS Studio:
   1. Open **Docks → RabbitFX Workbench** (`停靠窗口 → RabbitFX 摄影工作台`).
   2. Right-click your Scene → **Filters** → add **RabbitFX (Anime Compositing Filter)** (keep it at the top of the filter list).
   3. Bind your character source(s) in the Dock and click **Smart Auto-Adapt** or import a preset pack.

### Option 2: Manual Portable Install

Extract `RabbitFX-v1.4.0-Portable-x64.zip` into `C:\ProgramData\obs-studio\plugins\` so the directory layout matches:

```text
C:\ProgramData\obs-studio\plugins\rabbitfx\
├── bin\64bit\rabbitfx.dll
├── data\effects\...
├── data\locale\...
├── data\presets\...
├── data\icon.png
├── LICENSE
└── NOTICE.md
```

---

## Building from Source on Windows (x64)

### Requirements

- Windows 10 / 11 SDK (`10.0.22621`+)
- Visual Studio 2022 (Desktop Development with C++)
- CMake 3.28+

### Build the OBS Plugin

```powershell
cmake --preset windows-x64
cmake --build --preset windows-x64-release --parallel
```

Compiled plugin output is placed in `build_x64/rundir/Release/`.

### Build Standalone Bilingual Installers

```powershell
# Build English Edition installer + SHA-256 self-test
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build-installer.ps1 -Language en-US -RunSelfTest

# Build Chinese Edition installer + SHA-256 self-test
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build-installer.ps1 -Language zh-CN -RunSelfTest
```

Outputs are generated in `dist/`:
- `dist/RabbitFX-v1.4.0-Setup-x64-en-US.exe`
- `dist/RabbitFX-v1.4.0-Setup-x64-zh-CN.exe`

---

## License

- **RabbitFX** source code (`src/`, `data/effects/`, `data/locale/`, `cmake/`, `installer/`, `scripts/`) is free and open-source software licensed under the **GNU General Public License v2.0 or later** ([LICENSE](LICENSE)).
- Because compiled Windows binaries dynamically link against OBS Studio (`GPL-2.0-or-later`) and Qt 6 (`LGPLv3 / GPLv3`), distributed binaries are governed under **GPLv3** (see [NOTICE.md](NOTICE.md)).
- Independent preset packs (`.ovfxpreset` / `.rfxpreset` / `.ovfxpack` / `.rfxpack`), `.cube` LUTs, and visual art assets are separate creative works owned by their respective authors.
