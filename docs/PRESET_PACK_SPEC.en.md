# RabbitFX — Preset & Multi-Layer S3 Cloud Scene Specification (`v2`)

> **English** | [简体中文](PRESET_PACK_SPEC.md)

RabbitFX supports an open, creator-friendly ecosystem of **single-file presets (`.ovfxpreset` / `.rfxpreset`)** and **bundled preset packs (`.ovfxpack` / `.rfxpack` / `.zip`)**.

Starting with `v0.8.0` (and enhanced in `v1.0.0`), RabbitFX supports **cloud S3 / Cloudflare R2 / CDN multi-layer background, foreground, and UI-overlay auto-fetching & one-click OBS scene assembly**. Creators can deliver a **few-kilobyte `.ovfxpreset` / `.rfxpreset` file** that automatically:

1. Downloads remote image / looping video assets asynchronously via native Windows WinHTTP and **caches them permanently** in `%LOCALAPPDATA%\rabbitfx\cache\`, making subsequent switches instant with zero bandwidth usage.
2. Creates or updates managed `[OVFX]` sources in the user's active OBS scene in exact Z-order:
   - **`bg` Background Layers (unlimited)**: automatically placed directly **below** the user's character/VTuber source(s);
   - **`fg` Foreground Layers (unlimited)**: automatically placed directly **above** the character source(s) and **below** UI/chat exemption layers;
   - **`ui` UI Overlay Layers (unlimited)**: automatically placed at the **top** of the scene with No-FX filter/distortion exemption enabled.
3. Applies each layer's **fit mode (`cover` / `contain` / `stretch` / `none`), blend mode (`normal` / `add` / `screen` / `multiply` / `lighten` / `darken`), looping, per-layer optical bokeh blur (`blur`)**, and the full anime compositing, lighting, stage, and FX parameter set.
4. When switching presets or clicking **Clear Layers**, **only plugin-managed `[OVFX]` layers are touched** — the user's own VTuber model, camera, chat, alerts, and existing OBS sources are never modified or deleted.

> **No manual JSON required**: Click **Create Multi-Layer Scene** directly inside the RabbitFX Workbench Dock to add background/foreground/UI layers visually (or capture from the current OBS scene), paste S3/CDN URLs, and export a ready-to-share `.ovfxpreset`.

---

## 1. Multi-Layer Cloud Scene Preset Example (`.ovfxpreset`)

UTF-8 JSON file with `"schema": "rabbitfx/preset/v2"` (fully backward-compatible with `obs-vtuber-fx/preset/v1` / `v2`):

```json
{
  "schema": "rabbitfx/preset/v2",
  "id": "sakura_shrine_night_v1",
  "name": "Sakura Night Shrine - Multi-Layer Scene",
  "author": "Your Studio Name",
  "pack": "Spring Shrine Collection",
  "category": "Multi-Layer Scene",
  "description": "Distant starry sky + animated shrine loop + falling sakura foreground + lantern glow, paired with warm golden backlight compositing.",
  "version": "2.0",
  "store_url": "https://your-shop-link.example",
  "assets": {
    "layers": [
      {
        "name": "Starry Night Sky",
        "placement": "bg",
        "type": "image",
        "url": "https://cdn.example.com/sakura/bg_sky.png",
        "fit": "cover",
        "blend": "normal",
        "blur": 6.0
      },
      {
        "name": "Shrine Main Loop",
        "placement": "bg",
        "type": "video",
        "url": "https://cdn.example.com/sakura/bg_shrine_loop.mp4",
        "fit": "cover",
        "blend": "normal",
        "loop": true,
        "blur": 2.5
      },
      {
        "name": "Foreground Sakura Petals",
        "placement": "fg",
        "type": "video",
        "url": "https://cdn.example.com/sakura/fg_petals_alpha.webm",
        "fit": "cover",
        "blend": "normal",
        "loop": true,
        "blur": 3.5
      },
      {
        "name": "Foreground Fireflies Glow",
        "placement": "fg",
        "type": "video",
        "url": "https://cdn.example.com/sakura/fg_fireflies.mp4",
        "fit": "cover",
        "blend": "add",
        "loop": true,
        "blur": 1.5
      },
      {
        "name": "Crisp Corner Frame",
        "placement": "ui",
        "type": "image",
        "url": "https://cdn.example.com/sakura/ui_frame.png",
        "fit": "cover",
        "blend": "normal",
        "blur": 0.0
      }
    ]
  },
  "params": {
    "master_strength": 1.0,
    "light_angle_deg": 32.0,
    "light_elevation": 0.75,
    "light_color": "#FFB870",
    "shadow_color": "#261B4A",
    "lut_path": "",
    "lut_strength": 0.0
  }
}
```

### `assets.layers[]` Field Reference

| Field | Type | Required | Default | Description |
| :--- | :--- | :--- | :--- | :--- |
| `name` | string | Recommended | `"Preset Layer N"` | Display name (created in OBS as `[OVFX] <name>`) |
| `placement` | string | Recommended | `"bg"` | `"bg"` (below character), `"fg"` (above character / below UI), `"ui"` (topmost with No-FX exemption) |
| `type` | string | Optional | `"auto"` | `"auto"` (inferred from extension), `"image"` (PNG/JPG/WebP), `"video"` (MP4/WebM/MOV/MKV/GIF) |
| `url` | string | Either `url` or `path` | `""` | Direct `https://` URL on S3 / Cloudflare R2 / OSS / CDN (supports public & signed URLs, follows 301/302 redirects) |
| `path` | string | Either `url` or `path` | `""` | Local or relative path (for offline `.ovfxpack` bundles, resolved relative to the `.ovfxpreset` file's directory) |
| `filename` | string | Optional | Auto-derived | Custom cache filename (recommended when signed URLs omit file extensions, e.g. `"fg_petals.webm"`) |
| `sha256` | string | Optional | `""` | Lowercase 64-hex SHA-256 checksum; verifies download integrity and invalidates cache automatically when updated |
| `fit` | string | Optional | `"cover"` | `"cover"` (aspect-fill crop, recommended), `"contain"` (fit inside), `"stretch"`, `"none"` (custom `pos_x/pos_y/scale_x/scale_y`) |
| `blend` | string | Optional | `"normal"` | OBS blend mode: `"normal"`, `"add"` (great for black-background FX videos), `"screen"`, `"multiply"`, `"lighten"`, `"darken"` |
| `loop` | bool | Optional | `true` | Enables seamless hardware-decoded video looping |
| `visible` | bool | Optional | `true` | Initial layer visibility when loaded |
| `blur` | number | Optional | `0.0` | Per-layer optical bokeh blur radius (`0.0 ~ 36.0 px`), synced automatically with the Layers panel |
| `brightness` | number | Optional | `0.0` | Per-layer linear brightness exposure (`-3.00 ~ +2.00 EV`, `0.0` = original), synced automatically with the Layers panel |

> **Stacking Order**: Within the same `"bg"` or `"fg"` group, `layers[]` are stacked **from bottom to top** in array order. Legacy single-object `assets.background` / `assets.foreground` fields are also supported.

---

## 2. Path Resolution & Safety Rules

- **Offline / Cloud Dual Mode**: If both `path` and `url` are specified on a layer, the local file is used when present; otherwise RabbitFX downloads `url` into `%LOCALAPPDATA%\rabbitfx\cache\<preset_id>\`.
- **Never Overwrites User Scene Bindings**: `character_sources`, user-selected `ui_bypass_sources`, quality tier, and A/B wipe state are preserved across preset switches.
- **Color Values**: Accepts either `"#RRGGBB"` hex strings or `[r, g, b]` float arrays (`0.0 ~ 1.0`).

---

## 3. Multi-Preset Collection Packs (`.ovfxpack` / `.rfxpack` / `.zip`)

Package multiple `.ovfxpreset` / `.rfxpreset` files (cloud-lightweight or offline-bundled with custom `.cube` 3D LUTs) into a standard ZIP archive and optionally rename the extension to `.ovfxpack` or `.rfxpack`:

```text
Spring_Shrine_Vol1.ovfxpack
├── pack.json                         # Optional pack metadata
├── 01_shrine_morning_s3.ovfxpreset   # Lightweight S3 multi-layer scene
├── 02_shrine_sunset_s3.ovfxpreset    # Lightweight S3 multi-layer scene
├── 03_shrine_night_s3.ovfxpreset     # Lightweight S3 multi-layer scene
└── luts/
    └── shrine_film.cube              # Bundled custom 3D LUT
```

Users simply click **Import Pack** in the RabbitFX Dock to extract into `%LOCALAPPDATA%\rabbitfx\presets\packs\<pack_name>\`, grouped automatically by `pack` with a **`☁ N Layers`** badge.
