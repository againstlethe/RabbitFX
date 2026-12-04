<p align="center">
  <img src="docs/logo.svg" width="128" height="128" alt="RabbitFX Logo" />
</p>

<h1 align="center">RabbitFX</h1>

<p align="center">
  <strong>专为 VTuber / VUP 虚拟主播打造的 OBS Studio 原生动画摄影与融合打光插件（Windows x64 · 零外部软件）</strong>
</p>

<p align="center">
  <a href="README.md">English</a> | <strong>简体中文</strong>
</p>

<p align="center">
  <a href="https://github.com/againstlethe/RabbitFX/releases/latest"><strong>下载中文版 / 英文版安装包</strong></a>
  &nbsp;·&nbsp;
  <a href="docs/PRESET_PACK_SPEC.md">预设与云端多图层规范 (中文)</a>
  &nbsp;·&nbsp;
  <a href="docs/PRESET_PACK_SPEC.en.md">Preset &amp; Cloud Layer Spec (EN)</a>
</p>

---

**RabbitFX** 是一款 **专为 VTuber / VUP 虚拟主播设计** 的 **OBS Studio** 原生画面融合与动画摄影后期插件（完美兼容 VTube Studio、Warudo、Live2D、3D 模型与 PNGTuber）。它把实时日式动画摄影（**アニメ撮影 / 动画摄影**）直接做进 OBS —— 帮你一键消除「皮套像贴纸一样浮在背景上」的割裂感，无需启动任何外部独立滤镜软件、无需 Spout2 中转，即可在 OBS 内实时实现背景环境光包裹、可调软硬度定向轮廓光、背景落地投影、圆形光圈光学景深、双阶动漫柔焦、胶片红晕、舞台追光灯、2.5D 呼吸视差、云端多图层直播背景装配与一键智能融合。

> **商标声明：** `OBS`、`OBS Studio` 与 `Open Broadcaster Software` 为 Wizards of OBS LLC 的注册商标。RabbitFX 是面向 OBS Studio 的独立第三方开源插件，与 OBS 项目官方无隶属或背书关系。

---

## 中文版 & 英文版双版本说明

RabbitFX 提供**中文版**与**英文版**两套独立安装包，并且**两套版本内置完整双语内核，均可随时一键热切换**：

| 版本 | 安装包文件名 | 默认界面语言 | 实时热切换 |
| :--- | :--- | :--- | :--- |
| **简体中文版** | `RabbitFX-v1.4.0-Setup-x64-zh-CN.exe` | 简体中文 (`zh-CN`) | 安装器及 OBS 工作台右上角随时点 **`EN`** 秒切英文（免重启） |
| **English Edition（英文版）** | `RabbitFX-v1.4.0-Setup-x64-en-US.exe` | English (`en-US`) | 安装器及 OBS 工作台右上角随时点 **`中文`** 秒切中文（免重启） |
| **免安装便携包 (中英双语)** | `RabbitFX-v1.4.0-Portable-x64.zip` | 自动跟随 OBS 系统语言（中文→中文，其他→英文） | OBS 工作台右上角 **`中文 / EN`** 一键热切换 |

您的语言偏好会自动持久化保存至 `%LOCALAPPDATA%\rabbitfx\language.txt`，下次打开 OBS 自动沿用。

---

## 核心特性

- **零外部软件 · 自动场景智能分层**
  将 **`RabbitFX（动画摄影滤镜）`** 挂载到任意 OBS 场景，在工作台勾选您的虚拟形象/角色源，插件即在 GPU 上自动将画面拆分为：
  - **背景层 (BG)**（角色下方）：圆形光圈光学散景景深、背景落地投影（落ち影）、空气透视薄雾、环境色贴图、单图层独立虚化与明暗
  - **角色层 (Character)**（选中主体）：100% 锐利对焦 + 背景采样环境光包裹、定向轮廓边缘光（支持边缘柔化与不透明度精细调节）、自动色迹线融合、暗部黑位提亮、人脸/白发清晰度保护
  - **前景层 (FG)**（角色上方）：独立前景散景虚化与 2.5D 呼吸视差
  - **逐图层精细控制 & 分层豁免**：
    - **单图层独立模糊、明暗（`-3.00 ~ +2.00 EV`）与马赛克打码（`0~64 px`）**：任意背景、角色、前景、浏览器或窗口图层均可独立调节镜头光圈模糊、物理线性空间明暗与抗闪烁正方形像素马赛克（支持勾选指定图层或单层独立块大小），完整保留各层透明通道与 OBS 混合模式
    - **免特效层 (UI / HUD)**：弹幕、礼物栏、角标等完全绕过调色、辉光与镜头畸变，保持 100% 原始清晰
    - **仅保持清晰层 (Sharp Focus)**：指定道具/前景不参与景深虚化，但仍与场景共享统一影调与打光
- **16-bit 线性 HDR 多通道渲染管线 (`GS_RGBA16F`)**
  - 保高光圆形光圈 / Vogel 盘光学散景景深（`BG` 与 `FG` 独立可控）
  - Karis 防闪烁双阶 Kawase 透光辉光（透過光）、带人脸/白发保护的双阶动漫柔焦（ディフュージョン）与胶片红晕（Halation）
  - 统一 **2D 主光源控制盘**，联动轮廓光、落地投影、双色偏光（色パラ）、丁达尔体积光柱、剧场追光灯与演唱会舞台光束
  - **AMD FidelityFX CAS 对比度自适应锐化**（让皮套眼睛与发丝更锐利，绝不起白边）、中心保护径向色散、光学 $\cos^4$ 染色暗角、防色带胶片颗粒、特种镜头滤镜（CRT / 鱼眼 / 故障 / VHS / 全息 / 分层马赛克）、电影级高光柔和滚降，并原生支持 **Adobe `.cube` 3D LUT**
- **真 2.5D 多平面电影摄像机、机位持续运镜与音频节拍自动切镜（`🎥 运镜` 专属标签页）**
  - **GPU 分层视差运镜**：支持平移、镜头缩放（`0.85×–2.40×`）、长宽比校正荷兰角（`±15°`）、机位联动光圈抽焦虚化与手持呼吸微晃 —— 运镜时**背景慢速滑移（内置自动过扫防黑边）**、**角色 1:1 锁定焦平面**、**前景大幅近景视差迎面掠过**，而 **UI/弹幕豁免层 100% 静止不动**！
  - **每机位独立持续移动 / 旋转**：可为每个机位单独绑定到达后的持续运动（*水平往返平移*、*垂直摇臂升降*、*呼吸推拉*、*2.5D 圆形环绕漂移*、*摇摆荷兰角*、*360° 匀速持续旋转*、*电影单程推轨*），支持正反向速度与幅度精细控制！
  - **音频节拍自动切镜（BPM 实时识别）**：可自由选定 **OBS 混音轨 1~6** 或 **任意单独音频源**（桌面音频、网易云/播放器、伴奏媒体源等），实时三频段节拍与 BPM 自动追踪，自由设定**每组拍数**与**每多少个节拍组切换一次镜头**（支持 *顺序循环* / *智能随机* / *往返巡航*），内置实时音频电平与节拍指示灯，关闭工作台也能在后台 60fps 精准卡点切镜！
  - **6 种影院级丝滑转场风格**：*丝滑推拉*（19 采样 IGN 余弦高斯动态模糊）、*电影甩镜*（高速动态模糊 + 边缘色散）、*失焦转场*（圆形光圈抽焦散景呼吸）、*弹性推镜*（动漫弹性回弹）、*眩光扫镜*（暖色宽银幕光斑）与 *柔和暗幕*（丝绒压暗过渡）—— 切换灯光预设与 OBS 场景时也能同步播放 2.5D 视差转场！
  - **16:9 交互式可视取景器、机位预设与 OBS 全局热键**：直接拖拽取景框平移、滚轮推拉缩放、双击丝滑回全景；内置 6 个经典 VTuber 机位（*全景机位*、*半身访谈*、*表情特写*、*左侧三分*、*右侧三分*、*戏剧特写*）+ 无限自定义机位（支持 `💾 更新` 覆盖保存、可选联动绑定灯光预设）+ **7 个 OBS 全局热键**（`RabbitFX: 运镜机位 #1–#6` 与 `运镜重置（全景）`），完美适配键盘快捷键与 Stream Deck 直播一键切镜！
- **原生 Qt6 摄影工作台 · 多场景专属预设 & 影院级丝滑过渡**
  - **多场景自动跟随 & 专属预设绑定**：实时跟随 OBS 场景切换（`🔗 跟随`），未挂滤镜场景自动浮现一键开启按钮（自动继承同名皮套与弹幕豁免），并可在「多场景专属预设」中为每个场景指定不同预设 —— 无论各场景独立挂滤镜还是嵌套共用同一滤镜，切场景都自动丝滑切换！
  - **零跳变光影过渡 & 人物零重影 BG/FG 线性溶解**：五次光学缓动曲线、线性光色彩融合、聚光灯/舞台光/轮廓光开关零位移跳变、3D LUT 双阶段淡化，切换多图层预设时背景与前景在 GPU 上线性平滑溶解，Live2D / 3D 皮套全程 60fps 实时清晰零重影！
  - 实时 GPU 画面分析器（**一键智能打光**），自动采样当前背景与角色明暗色温，一键生成自然融合的摄影参数
  - 完整撤销/重做（`Ctrl+Z`）、**双击任意滑动条一键恢复默认值**、一键复位、实时 **A/B 分屏滑杆对比**、GPU 渲染耗时实时监控
  - 顶部常驻 **`中文 / EN`** 热切换按钮，所有面板、提示与对话框即时切换
- **开源核心 + 云端多图层预设生态**
  - 内置可视化 **多图层场景预设制作工坊**，支持导出包含本地或 S3 / R2 / CDN 背景、前景、UI 层的 `.ovfxpreset` / `.rfxpreset` 预设（WinHTTP 异步拉取、SHA-256 校验与 `%LOCALAPPDATA%\rabbitfx\cache\` 永久本地缓存），详见 [docs/PRESET_PACK_SPEC.md](docs/PRESET_PACK_SPEC.md)。
  - 开源仓库提供完整核心插件引擎与着色器，不预捆绑商业预设包。您可以直接使用「一键智能融合」、保存导出自己的预设，或从工作台一键导入 `.ovfxpreset` / `.rfxpreset` / `.ovfxpack` / `.rfxpack` / `.zip` 预设包至 `%LOCALAPPDATA%\rabbitfx\presets\`。

---

## 下载与安装

### 方式一：独立一键安装程序（推荐）

1. 前往 [GitHub Releases](https://github.com/againstlethe/RabbitFX/releases/latest) 下载对应语言版本：
   - **简体中文版**：`RabbitFX-v1.4.0-Setup-x64-zh-CN.exe`
   - **English Edition（英文版）**：`RabbitFX-v1.4.0-Setup-x64-en-US.exe`
2. 双击运行安装器：自动检测 OBS Studio 路径、支持一键 **关闭 OBS** / **启动 OBS**，静默安装至 `C:\ProgramData\obs-studio\plugins\rabbitfx\`，并注册标准 Windows 卸载项。
3. 启动 OBS Studio：
   1. 顶部菜单打开 **停靠窗口 → RabbitFX 摄影工作台**（英文界面为 **Docks → RabbitFX Workbench**）。
   2. 右键您的场景 → **滤镜** → 添加 **`RabbitFX（动画摄影滤镜）`**（建议置顶）。
   3. 在工作台绑定角色/皮套源，点击 **「一键智能融合」** 或导入预设包即可生效！

### 方式二：免安装便携包手动部署

下载 `RabbitFX-v1.4.0-Portable-x64.zip` 解压至 `C:\ProgramData\obs-studio\plugins\`，确保目录结构如下：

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

## 从源码编译（Windows x64）

### 编译环境要求

- Windows 10 / 11 SDK（`10.0.22621` 及以上）
- Visual Studio 2022（使用 C++ 的桌面开发）
- CMake 3.28+

### 编译 OBS 插件本体

```powershell
cmake --preset windows-x64
cmake --build --preset windows-x64-release --parallel
```

编译产物输出至 `build_x64/rundir/Release/`。

### 打包中文版 & 英文版独立安装器

```powershell
# 构建简体中文版安装器并执行 SHA-256 完整性自检
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build-installer.ps1 -Language zh-CN -RunSelfTest

# 构建英文版安装器并执行 SHA-256 完整性自检
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build-installer.ps1 -Language en-US -RunSelfTest
```

安装包将生成于 `dist/` 目录：
- `dist/RabbitFX-v1.4.0-Setup-x64-zh-CN.exe`
- `dist/RabbitFX-v1.4.0-Setup-x64-en-US.exe`

---

## 开源协议

- **RabbitFX** 全部源代码（`src/`、`data/effects/`、`data/locale/`、`cmake/`、`installer/`、`scripts/`）采用 **GNU General Public License v2.0 or later** 开源协议（详见 [LICENSE](LICENSE)）。
- 由于编译后的 Windows 二进制文件动态链接了 OBS Studio（`GPL-2.0-or-later`）与 Qt 6（`LGPLv3 / GPLv3`），分发的二进制产物适用 **GPLv3** 条款（详见 [NOTICE.md](NOTICE.md)）。
- 独立的预设文件与预设包（`.ovfxpreset` / `.rfxpreset` / `.ovfxpack` / `.rfxpack`）、`.cube` 3D LUT 与美术素材属于各自作者所有的独立创作内容。
