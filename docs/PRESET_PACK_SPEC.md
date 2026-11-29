# RabbitFX — 预设 & 多图层 S3 云端场景交付规范 (`v2`)

> [English](PRESET_PACK_SPEC.en.md) | **简体中文**

RabbitFX（原 OBS VTUBER FX）支持开放且对商业创作者友好的 **单文件预设 (`.ovfxpreset` / `.rfxpreset`)** 与 **打包预设包 (`.ovfxpack` / `.rfxpack` / `.zip`)** 生态。

从 **`v0.8.0`** 起，支持 **云端 S3 / R2 / CDN 多图层背景 + 前景 + UI 置顶层自动拉取与 OBS 场景一键装配**！你只需交付一个 **几 KB 的 `.ovfxpreset` / `.rfxpreset` 文件**，买家导入后点击卡片即可：
1. 后台异步通过 Windows 原生 WinHTTP 下载你的 S3 静态图 / 循环视频素材，并**永久缓存到本地** (`%LOCALAPPDATA%\rabbitfx\cache\`)，第二次切换秒开零流量；
2. 自动在买家的 OBS 场景中新建或更新带 `[OVFX]` 标签的图层，严格按照 Z 轴顺序排布：
   - **`bg` 背景层（支持无限多层）**：自动插入到买家角色/皮套图层**正下方**；
   - **`fg` 前景层（支持无限多层）**：自动插入到买家角色/皮套图层**正上方**、弹幕/UI 豁免层**下方**；
   - **`ui` UI 置顶层（支持无限多层）**：自动插入到场景**最顶层**并自动开启滤镜/畸变豁免；
3. 自动应用每层的**铺满模式 (`cover`/`contain`/`stretch`/`none`)、混合模式 (`normal`/`add`/`screen`/`multiply`/`lighten`/`darken`)、循环播放、独立光学散景模糊 (`blur`)**，以及全套动画摄影打光与舞台/特效参数；
4. 切换预设或点「清图层」时，**仅清理插件自动管理的 `[OVFX]` 图层**，绝不触碰买家自己的皮套、摄像头、弹幕或 OBS 现有源。

> **零手写 JSON**：你可以直接在 OBS 工作台点击 **「制作多图层场景」**，可视化添加任意多层背景/前景（或一键「从当前 OBS 场景抓取」），粘贴 S3 链接后直接导出 `.ovfxpreset` 交付文件！

---

## 1. 多图层 S3 云端场景预设示例 (`.ovfxpreset`)

UTF-8 JSON 文件，`"schema": "rabbitfx/preset/v2"`（完全向下兼容 `obs-vtuber-fx/preset/v1` / `v2`）：

```json
{
  "schema": "rabbitfx/preset/v2",
  "id": "sakura_shrine_night_v1",
  "name": "樱花夜祭 · 多图层完整场景",
  "author": "你的工作室名称",
  "pack": "春日神社商业场景包",
  "category": "多图层场景",
  "description": "含远景夜空 + 神社主景 + 飘落樱花前景 + 发光灯笼光效，一键拉取并套用暖金逆光影调。",
  "version": "2.0",
  "store_url": "https://your-shop-link.example",
  "assets": {
    "layers": [
      {
        "name": "远景星夜天空",
        "placement": "bg",
        "type": "image",
        "url": "https://cdn.example.com/sakura/bg_sky.png",
        "fit": "cover",
        "blend": "normal",
        "blur": 6.0
      },
      {
        "name": "神社主景动态循环",
        "placement": "bg",
        "type": "video",
        "url": "https://cdn.example.com/sakura/bg_shrine_loop.mp4",
        "fit": "cover",
        "blend": "normal",
        "loop": true,
        "blur": 2.5
      },
      {
        "name": "前景飘落樱花",
        "placement": "fg",
        "type": "video",
        "url": "https://cdn.example.com/sakura/fg_petals_alpha.webm",
        "fit": "cover",
        "blend": "normal",
        "loop": true,
        "blur": 3.5
      },
      {
        "name": "前景萤火虫叠光",
        "placement": "fg",
        "type": "video",
        "url": "https://cdn.example.com/sakura/fg_fireflies.mp4",
        "fit": "cover",
        "blend": "add",
        "loop": true,
        "blur": 1.5
      },
      {
        "name": "清晰角标边框",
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

### `assets.layers[]` 字段说明

| 字段 | 类型 | 必填 | 默认值 | 说明 |
| :--- | :--- | :--- | :--- | :--- |
| `name` | string | 推荐 | `"预设图层N"` | 图层显示名（在 OBS 场景中自动命名为 `[OVFX] <name>`） |
| `placement` | string | 推荐 | `"bg"` | `"bg"`（角色下方背景）、`"fg"`（角色上方/UI下方前景）、`"ui"`（最顶层并自动豁免滤镜与畸变） |
| `type` | string | 可选 | `"auto"` | `"auto"`（按后缀自动识别）、`"image"`（PNG/JPG/WebP）、`"video"`（MP4/WebM/MOV/MKV/GIF） |
| `url` | string | 二选一 | `""` | S3 / Cloudflare R2 / OSS / CDN 的 `https://` 直链（支持公开链与签名 URL，自动跟随 301/302 重定向） |
| `path` | string | 二选一 | `""` | 本地/相对路径（用于离线 `.ovfxpack` 打包，相对当前 `.ovfxpreset` 所在目录解析） |
| `filename` | string | 可选 | 自动推导 | 自定义本地缓存文件名（当签名 URL 不带扩展名时建议填写，如 `"fg_petals.webm"`） |
| `sha256` | string | 可选 | `""` | 小写 64 位 SHA-256 校验值；若填写，下载后校验完整性，且未来替换同名文件时更新此值即可触发客户端重新拉取 |
| `fit` | string | 可选 | `"cover"` | `"cover"`（等比铺满裁剪，推荐）、`"contain"`（等比完整容纳）、`"stretch"`（拉伸填满）、`"none"`（按 `pos_x/pos_y/scale_x/scale_y` 自由摆放） |
| `blend` | string | 可选 | `"normal"` | OBS 图层混合模式：`"normal"`、`"add"`（黑底光效视频常用）、`"screen"`、`"multiply"`、`"lighten"`、`"darken"` |
| `loop` | bool | 可选 | `true` | 视频图层是否开启硬件解码无缝循环 |
| `visible` | bool | 可选 | `true` | 载入时是否默认显示该图层 |
| `blur` | number | 可选 | `0.0` | 该图层的独立光学散景模糊半径（`0.0 ~ 36.0 px`），自动同步到「图层设置」面板 |
| `brightness` | number | 可选 | `0.0` | 该图层的独立物理线性明暗曝光（`-3.00 ~ +2.00 EV`，`0.0` 为原始亮度），自动同步到「图层设置」面板 |

> **叠放顺序说明**：同为 `"bg"` 或同为 `"fg"` 的多个图层，按 `layers` 数组**从前到后 = OBS 场景从底到顶**依次叠放。也兼容简化写法 `assets.background` / `assets.foreground` 单对象字段。

---

## 2. 路径解析与安全原则

- **离线 / 云端双轨**：若某层同时填写 `path` 与 `url`，本地文件存在时优先使用本地文件，否则自动拉取 `url` 并缓存至 `%LOCALAPPDATA%\rabbitfx\cache\<preset_id>\`。
- **绝不覆盖买家场景绑定**：`character_sources`、买家自己的 `ui_bypass_sources`、画质档位与 A/B 对比状态不会因切换预设被破坏。
- **颜色字段**：支持 `"#RRGGBB"` 十六进制字符串或 `[r, g, b]` 浮点数组 (`0.0 ~ 1.0`)。

---

## 3. 多预设商业合集包 (`.ovfxpack` / `.rfxpack` / `.zip`)

将多个 `.ovfxpreset` / `.rfxpreset`（无论是 S3 云端轻量化预设，还是附带离线素材/自定义 `.cube` 3D LUT 的完整包）放入文件夹打包为 `.zip`，改名为 `.ovfxpack` 或 `.rfxpack`（`.zip` 同样直接支持）：

```text
Spring_Shrine_Vol1.ovfxpack
├── pack.json                         # 可选包元信息
├── 01_shrine_morning_s3.ovfxpreset   # 轻量化 S3 云端多图层场景
├── 02_shrine_sunset_s3.ovfxpreset    # 轻量化 S3 云端多图层场景
├── 03_shrine_night_s3.ovfxpreset     # 轻量化 S3 云端多图层场景
└── luts/
    └── shrine_film.cube              # 附带自定义 3D LUT
```

买家在工作台点击 **「导入预设包」** 即可一键解压至 `%LOCALAPPDATA%\rabbitfx\presets\packs\<包名>\`，自动按 `pack` 名称归类展示，带 **`☁ N层`** 专属云端多图层徽章！
