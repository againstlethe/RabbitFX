/*
 * RabbitFX v3 - Native Anime Photography Scene Filter for OBS Studio
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include <obs.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace ovfx {

struct Color3 {
	float r = 1.0f;
	float g = 1.0f;
	float b = 1.0f;

	static Color3 from_hex(uint32_t rgb)
	{
		return {
			((rgb >> 16) & 0xFF) / 255.0f,
			((rgb >> 8) & 0xFF) / 255.0f,
			(rgb & 0xFF) / 255.0f,
		};
	}

	uint32_t to_hex() const
	{
		auto c = [](float v) -> uint32_t {
			return static_cast<uint32_t>(std::clamp(std::lround(v * 255.0f), 0L, 255L));
		};
		return (c(r) << 16) | (c(g) << 8) | c(b);
	}

	static Color3 from_obs_color(uint32_t abgr)
	{
		return {
			(abgr & 0xFF) / 255.0f,
			((abgr >> 8) & 0xFF) / 255.0f,
			((abgr >> 16) & 0xFF) / 255.0f,
		};
	}

	uint32_t to_obs_color() const
	{
		auto c = [](float v) -> uint32_t {
			return static_cast<uint32_t>(std::clamp(std::lround(v * 255.0f), 0L, 255L));
		};
		return 0xFF000000u | (c(b) << 16) | (c(g) << 8) | c(r);
	}
};

enum class QualityTier : int {
	Lite = 0,
	Standard = 1,
	Cinema = 2,
};

enum class CamTransitionStyle : int {
	SmoothDolly = 0,      // 丝滑推拉 (C2 quintic ease + subtle 180-deg velocity blur)
	WhipPan = 1,          // 电影甩镜 (Punchy S-curve + strong directional/zoom motion blur + edge CA)
	RackFocus = 2,        // 失焦转场 (Organic lens defocus breath mid-cut + crisp settle)
	ElasticOvershoot = 3, // 弹性推镜 (Anime ~7% spring overshoot & soft settle)
	LightLeak = 4,        // 眩光扫镜 (Warm/key-light anamorphic streak kiss in linear HDR)
	CinemaDip = 5,        // 柔和暗幕 (Dark-velvet exposure dip + 2.5D parallax dolly)
};

enum class CamMotionMode : int {
	Static = 0,         // 静止（无持续运镜）
	PanHorizontal = 1,  // 水平往返平移（丝滑 2.5D 横移）
	PanVertical = 2,    // 垂直往返升降（摇臂升降）
	ZoomBreathe = 3,    // 呼吸推拉（缓慢推近/拉远）
	OrbitDrift = 4,     // 环绕漂移（圆形 2.5D 轨道运镜）
	PendulumRoll = 5,   // 摇摆旋转（轻柔荷兰角摆动）
	ContinuousSpin = 6, // 持续旋转（360° 匀速自转）
	CinemaPush = 7,     // 电影推轨（单程缓慢推进）
};

struct FxParams {
	// --- Global & Layer Binding ---
	std::string character_sources;
	std::string ui_bypass_sources;    // 免特效图层（跳过光影、调色、聚光灯、鱼眼/CRT/故障等特效）
	std::string blur_bypass_sources;      // 免模糊图层（跳过全局背景/前景虚化及单层模糊，100%保持清晰）
	std::string mosaic_sources;           // 马赛克指定图层（当马赛克范围选「仅指定图层」时生效）
	std::string layer_blur_overrides;     // Per-layer lens bokeh blur: "SourceName=12.5\n..."
	std::string layer_exposure_overrides; // Per-layer brightness (EV): "SourceName=-0.65\n..."
	std::string layer_mosaic_overrides;   // Per-layer independent mosaic block size (px): "SourceName=18\n..."
	float master_strength = 1.0f;
	int quality_tier = static_cast<int>(QualityTier::Standard);
	bool ab_compare_enabled = false;
	float ab_split_pos = 0.5f;
	std::string active_preset_id;
	float morph_duration = 0.90f;

	// --- V3 Beginner Quick Macro Controls (直觉宏观控制：小白第一眼就能调准！) ---
	float char_exposure = -0.35f;    // -2.0 .. +1.0 EV: 直接控制人物明暗！
	float bg_exposure = -0.45f;      // -2.5 .. +1.0 EV: 直接控制背景明暗！
	float integration_mix = 1.0f;    // 0.0 .. 1.8: 逆光与边缘融合总倍率
	float atmosphere_mix = 1.0f;     // 0.0 .. 1.8: 柔光、辉光与氛围总倍率

	// --- Unified Master Light Rig (统一主光源) ---
	float light_angle_deg = 42.0f;
	float light_elevation = 0.72f;
	Color3 light_color = {1.0f, 0.84f, 0.60f};
	Color3 shadow_color = {0.14f, 0.12f, 0.24f};

	// --- Module 1: Chiaroscuro Lighting Sculpture (影调明暗雕塑) ---
	bool sculpture_enabled = true;
	float bg_ambient_dim = 0.52f;
	float char_ambient_dim = 0.34f;
	float char_dir_shade = 0.52f;
	float key_pool_strength = 0.58f;
	float key_pool_radius = 0.48f;
	float key_pool_x = 0.50f;
	float key_pool_y = 0.44f;
	float shadow_depth_tint = 0.68f;

	// --- Module 2: Depth, Optics & Multi-plane Parallax ---
	bool depth_enabled = true;
	float bg_blur_radius = 6.0f;
	float bg_bokeh_boost = 0.65f;
	float fg_blur_radius = 8.0f;
	float fg_bokeh_boost = 0.50f;
	float aerial_haze_strength = 0.14f;
	float aerial_haze_gradient = 0.65f;
	Color3 aerial_haze_color = {0.65f, 0.78f, 1.0f};
	bool parallax_enabled = false;
	float parallax_amount = 0.45f;
	float parallax_speed = 0.55f;

	// --- Module 3: Character Integration (角色融合与逆光) ---
	bool integration_enabled = true;
	float light_wrap_strength = 0.52f;
	float light_wrap_width = 20.0f;
	float light_wrap_bg_tint = 0.80f;

	float rim_strength = 0.72f;
	float rim_width = 6.5f;
	float rim_softness = 0.52f;
	float rim_opacity = 1.0f; // 0.0 .. 1.0: 逆光图层透明度
	float rim_bg_modulate = 0.50f;
	Color3 rim_color = {1.0f, 0.88f, 0.68f};
	bool rim_use_master_light = true;

	float color_trace_strength = 0.34f;
	float edge_soften = 0.22f;

	float black_lift = 0.008f;
	float shadow_tint_strength = 0.34f;
	float bg_color_match = 0.24f;

	float cast_shadow_strength = 0.34f;
	float cast_shadow_offset = 20.0f;
	float cast_shadow_blur = 14.0f;

	// --- Module 4: Multi-Scale Glare, Line-Melt Diffusion & Atmosphere ---
	bool light_fx_enabled = true;
	float bloom_strength = 0.42f;
	float bloom_threshold = 0.68f;
	float bloom_soft_knee = 0.50f;
	float bloom_radius = 1.25f;
	float bloom_wide_veil = 0.60f;
	float bloom_tint_strength = 0.52f;
	Color3 bloom_tint_color = {1.0f, 0.52f, 0.28f};

	float diffusion_strength = 0.28f;
	float diffusion_softlight = 0.26f;
	float face_guard_strength = 0.52f;

	float halation_strength = 0.32f;
	Color3 halation_color = {1.0f, 0.24f, 0.10f};

	float para_warm_strength = 0.24f;
	Color3 para_warm_color = {1.0f, 0.72f, 0.38f};
	float para_cool_strength = 0.26f;
	Color3 para_cool_color = {0.20f, 0.28f, 0.58f};
	bool para_use_master_light = true;

	float god_rays_strength = 0.20f;
	float god_rays_spread = 0.60f;
	float dust_back_strength = 0.14f;
	float dust_front_strength = 0.12f;
	float dust_speed = 0.34f;

	// --- Module 5: Lens Optics & Film Craft ---
	bool lens_enabled = true;
	float chromatic_aberration = 0.18f;
	float ca_center_guard = 0.38f;
	float vignette_strength = 0.38f;
	float vignette_softness = 0.55f;
	Color3 vignette_color = {0.04f, 0.04f, 0.09f};
	float grain_strength = 0.030f;
	float grain_size = 1.0f;
	float sharpen_strength = 0.0f; // 0.0 .. 1.50: AMD FidelityFX CAS 对比度自适应无白边锐化

	// --- Module 6: Cinema Color Engineering & 3D LUT ---
	bool color_enabled = true;
	float exposure = 0.0f;
	float contrast = 1.12f;
	float toe_crush = 0.30f;
	float saturation = 1.06f;
	float temperature = 0.05f;
	float tint = 0.02f;
	float filmic_rolloff = 0.88f;
	float highlight_tint_strength = 0.22f;
	Color3 highlight_tint_color = {1.0f, 0.90f, 0.76f};
	Color3 lift = {0.0f, 0.0f, 0.0f};
	Color3 gamma = {0.0f, 0.0f, 0.0f};
	Color3 gain = {1.0f, 1.0f, 1.0f};
	std::string lut_path;
	float lut_strength = 0.0f;

	// --- Module 7: Creative Lens & Signal Special FX (电视机 / 鱼眼 / 赛博信号波动) ---
	bool special_fx_enabled = false;
	float fx_fisheye = 0.0f;       // -1.0 .. +1.0 (广角鱼眼 / 枕形镜头)
	float fx_crt_curvature = 0.0f; // 0.0 .. 1.0 (CRT 显像管曲面与黑边)
	float fx_scanlines = 0.0f;     // 0.0 .. 1.0 (扫描线与荧光粉栅格)
	float fx_glitch = 0.0f;        // 0.0 .. 1.0 (赛博朋克撕裂与 RGB 错位)
	float fx_signal_wave = 0.0f;   // 0.0 .. 1.0 (信号波动扭曲与电视雪花带)
	float fx_flicker = 0.0f;       // 0.0 .. 1.0 (显像管闪烁与扫描光带)
	float fx_mosaic = 0.0f;        // 0.0 .. 64.0 px (正方形像素马赛克块大小)
	int fx_mosaic_target = 0;      // 0=全画面, 1=仅角色打码, 2=仅背景像素化, 3=仅指定图层

	// --- Module 8: Concert & Live Stage Lighting Rig (舞台打光 / 摇头光束 / 主角追光 / 地灯) ---
	bool stage_enabled = false;
	float stage_beam_strength = 0.0f; // 0.0 .. 1.8: 顶部摇头光柱强度
	float stage_beam_count = 4.0f;    // 2.0 .. 8.0: 顶部灯具光束数量
	float stage_beam_width = 0.45f;   // 0.15 .. 1.0: 光柱张角宽窄
	float stage_sweep_speed = 0.45f;  // 0.0 .. 2.0: 摇摆扫射速度
	float stage_spotlight = 0.0f;     // 0.0 .. 1.5: 中央主角追光束
	float stage_floor_glow = 0.0f;    // 0.0 .. 1.5: 底部地灯与干冰烟雾
	float stage_pulse = 0.0f;         // 0.0 .. 1.0: 舞台灯光节拍脉动
	Color3 stage_color_a = {1.0f, 0.24f, 0.62f};
	Color3 stage_color_b = {0.0f, 0.88f, 1.0f};

	// --- Module 9: Theatrical Circular Followspot (剧场圆形聚光灯 / 复古追光光斑) ---
	bool spot_enabled = false;
	float spot_x = 0.50f;                // 0.0 .. 1.0: 光圈水平位置 X
	float spot_y = 0.44f;                // 0.0 .. 1.0: 光圈垂直位置 Y
	float spot_radius = 0.36f;           // 0.10 .. 0.95: 聚光圆斑半径
	float spot_softness = 0.28f;         // 0.04 .. 0.85: 光圈边缘羽化
	float spot_aspect = 0.88f;           // 0.50 .. 1.60: 纵横比例 (1.0=正圆, <1=竖椭圆)
	float spot_outside_darkness = 0.86f; // 0.0 .. 0.98: 圈外剧场暗幕压暗
	float spot_intensity = 0.65f;        // 0.0 .. 1.60: 圈内聚光提亮与染色
	float spot_beam_haze = 0.20f;        // 0.0 .. 1.20: 顶部柔和空气光锥微雾
	Color3 spot_color = {1.0f, 0.86f, 0.64f};

	// --- Module 10: Cinema 2.5D Multi-Plane Camera & Parallax Transitions (电影视差运镜与转场) ---
	bool cam_enabled = true;
	float cam_pan_x = 0.0f;                  // -0.45 .. +0.45: 水平取景偏移 (右移取景窗 -> 人物居左)
	float cam_pan_y = 0.0f;                  // -0.45 .. +0.45: 垂直取景偏移 (负值上移 -> 特写头部)
	float cam_zoom = 1.0f;                   // 0.85 .. 2.40: 镜头推拉倍率
	float cam_roll_deg = 0.0f;               // -15.0 .. +15.0: 荷兰角旋转 (度)
	float cam_parallax = 0.65f;              // 0.00 .. 1.60: 2.5D 背景/人物/前景视差深度
	float cam_dof_rack = 0.0f;               // -8.0 .. +24.0: 机位联动背景虚化增量 (px)
	float cam_handheld = 0.0f;               // 0.00 .. 1.00: 电影手持呼吸微晃
	int cam_motion_mode = 0;                 // 0..7 (CamMotionMode: 每机位独立持续移动/旋转)
	float cam_motion_speed = 0.45f;          // -2.00 .. +2.00: 持续运镜速度（负值反向）
	float cam_motion_amp = 0.35f;            // 0.00 .. 1.50: 持续运镜幅度/角度范围
	int cam_transition_style = 0;            // 0..5 (CamTransitionStyle)
	float cam_transition_dur = 0.95f;        // 0.15 .. 3.50: 运镜与转场时长 (秒)
	bool cam_sync_preset_transition = true;  // 切换滤镜预设/场景时同步播放丝滑 2.5D 视差转场脉冲
	std::string active_camera_shot_id;       // 当前激活的镜头机位 ID
	bool cam_beat_enabled = false;           // 开启音频节拍自动切换镜头
	std::string cam_beat_audio_source = "__TRACK_0__"; // 监听音频通道（__TRACK_0__..__TRACK_5__ 或 OBS 音频源名）
	int cam_beat_group_size = 4;             // 1..16: 每节拍组拍数（默认 4 拍 = 4/4 标准小节）
	int cam_beat_switch_groups = 2;          // 1..16: 每多少个节拍组切换一次镜头
	float cam_beat_sensitivity = 0.55f;      // 0.00..1.00: 节拍检测灵敏度
	int cam_beat_order = 0;                  // 0=顺序循环, 1=智能随机, 2=往返巡航
};

void set_obs_defaults(obs_data_t *settings);
FxParams load_from_obs_data(obs_data_t *settings);
void save_to_obs_data(const FxParams &p, obs_data_t *settings);
FxParams make_neutral_reset_params();
FxParams lerp_params(const FxParams &from, const FxParams &to, float t);
float eval_camera_curve(float t, int style);
float eval_camera_velocity(float t, int style);
bool is_camera_pose_active(const FxParams &p);

std::vector<std::string> split_source_list(const std::string &raw);
std::string join_source_list(const std::vector<std::string> &items);
std::unordered_map<std::string, float> parse_layer_blur_map(const std::string &raw);
std::string serialize_layer_blur_map(const std::unordered_map<std::string, float> &map);
std::unordered_map<std::string, float> parse_layer_exposure_map(const std::string &raw);
std::string serialize_layer_exposure_map(const std::unordered_map<std::string, float> &map);
std::unordered_map<std::string, float> parse_layer_mosaic_map(const std::string &raw);
std::string serialize_layer_mosaic_map(const std::unordered_map<std::string, float> &map);

} // namespace ovfx
