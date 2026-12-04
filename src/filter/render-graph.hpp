/*
 * RabbitFX v0.9 - Mega-Fusion 2-Pass Full-Res Linear HDR Render Graph
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include "../lut/cube-lut.hpp"
#include "fx-params.hpp"
#include "scene-splitter.hpp"

#include <graphics/graphics.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <string>

namespace ovfx {

struct TransitionFxState {
	float motion_vx = 0.0f;    // Directional motion blur UV velocity X
	float motion_vy = 0.0f;    // Directional motion blur UV velocity Y
	float zoom_blur = 0.0f;    // Radial zoom motion blur intensity (0..1)
	float extra_dof_px = 0.0f; // Rack-focus extra bokeh radius (px)
	float flash = 0.0f;        // Anamorphic light-leak streak intensity (0..1.5)
	float dip = 0.0f;          // Soft dark-velvet cinema dip (0..1)
	float ca_boost = 0.0f;     // Extra edge CA boost during whip pan (0..1.5)
	float dolly_breath = 0.0f; // Subtle 2.5D zoom breath during preset/scene transition
	float pan_breath_x = 0.0f; // Subtle 2.5D horizontal parallax glide during preset/scene transition
	float cont_pan_x = 0.0f;   // Per-shot continuous motion Pan X offset
	float cont_pan_y = 0.0f;   // Per-shot continuous motion Pan Y offset
	float cont_zoom_add = 0.0f; // Per-shot continuous motion Zoom offset
	float cont_roll_deg = 0.0f; // Per-shot continuous motion Roll/Spin angle (deg)
	bool steady_spin_overscan = false; // Constant diagonal BG overscan during 360-deg spin

	bool active() const
	{
		return std::abs(motion_vx) > 1e-4f || std::abs(motion_vy) > 1e-4f || zoom_blur > 1e-4f ||
		       extra_dof_px > 0.01f || flash > 1e-4f || dip > 1e-4f || ca_boost > 1e-4f ||
		       std::abs(dolly_breath) > 1e-4f || std::abs(pan_breath_x) > 1e-4f ||
		       std::abs(cont_pan_x) > 1e-4f || std::abs(cont_pan_y) > 1e-4f ||
		       std::abs(cont_zoom_add) > 1e-4f || std::abs(cont_roll_deg) > 1e-3f || steady_spin_overscan;
	}
};

class RenderGraph {
public:
	RenderGraph() = default;
	~RenderGraph();

	RenderGraph(const RenderGraph &) = delete;
	RenderGraph &operator=(const RenderGraph &) = delete;

	// Must be called inside OBS graphics context
	bool init_effects();
	void destroy();

	bool is_ready() const { return effects_loaded_; }
	gs_effect_t *bokeh_effect() const { return eff_bokeh_; }

	// Executes the Mega-Fusion Linear HDR compositing graph (only 2 full-res passes on normal presets!)
	// and draws the final frame directly to OBS's active render target.
	float render(const SceneBucketTextures &buckets, uint32_t width, uint32_t height, const FxParams &params,
		     float elapsed_time_sec, const TransitionFxState &trans_fx = {});

	// Called during zero-cost passthrough bypass so unused RTs reclaim VRAM after ~3 seconds
	void tick_passthrough_reclaim();

	// Captures current BG & FG textures for silky linear-light layer crossfade when preset layers swap
	// (Character stays 100% live 60fps with ZERO ghosting!). Must be called inside obs_enter_graphics().
	void snapshot_layers_for_crossfade(gs_texture_t *bg_tex, gs_texture_t *fg_tex, uint32_t width, uint32_t height,
					   float duration_sec);
	bool is_crossfading() const { return xfade_active_; }

	// GPU-accelerated 32x18 live scene analyzer: reads actual BG + Character textures
	// and computes punchy, grounded, non-gray cinema integration parameters automatically.
	bool analyze_scene_for_auto_adapt(const SceneBucketTextures &buckets, const FxParams &base_params,
					  FxParams &out_adapted, std::string &out_summary);

private:
	static constexpr int kBloomLevels = 5; // 1/2, 1/4, 1/8, 1/16, 1/32 (1/32 Cinema-only; Up stops at 1/4 in Standard/Lite)
	static constexpr int kDiffLevels = 3;  // Starts at 1/4 res (1/4 -> 1/8 -> 1/16 -> 1/8 -> 1/4) in 4B/px R10G10B10A2!
	static constexpr int kEnvLevels = 2;   // 1/8 -> 1/16 in 4B/px R10G10B10A2 (sampled directly with bilinear!)
	static constexpr uint64_t kIdleReclaimFrames = 180; // ~3s at 60fps

	struct ManagedRT {
		gs_texrender_t *rt = nullptr;
		uint64_t last_frame = 0;

		gs_texrender_t *acquire(enum gs_color_format fmt, uint64_t frame)
		{
			last_frame = frame;
			if (!rt)
				rt = gs_texrender_create(fmt, GS_ZS_NONE);
			return rt;
		}
		void destroy()
		{
			if (rt) {
				gs_texrender_destroy(rt);
				rt = nullptr;
			}
			last_frame = 0;
		}
		void reclaim_if_idle(uint64_t frame, uint64_t max_idle)
		{
			if (rt && frame > last_frame && (frame - last_frame) >= max_idle)
				destroy();
		}
	};

	struct PrepParams {
		gs_eparam_t *image = nullptr;
		gs_eparam_t *layer_bg = nullptr;
		gs_eparam_t *layer_char = nullptr;
		gs_eparam_t *layer_fg = nullptr;
		gs_eparam_t *xfade_alpha = nullptr;
		gs_eparam_t *cam_bg_m = nullptr;
		gs_eparam_t *cam_bg_t = nullptr;
		gs_eparam_t *cam_ch_m = nullptr;
		gs_eparam_t *cam_ch_t = nullptr;
		gs_eparam_t *cam_fg_m = nullptr;
		gs_eparam_t *cam_fg_t = nullptr;
	};

	struct BokehParams {
		gs_eparam_t *image = nullptr;
		gs_eparam_t *texel_size = nullptr;
		gs_eparam_t *blur_radius = nullptr;
		gs_eparam_t *bokeh_boost = nullptr;
		gs_eparam_t *kawase_offset = nullptr;
		gs_eparam_t *cam_m = nullptr;
		gs_eparam_t *cam_t = nullptr;
		gs_eparam_t *cam_zero_oob = nullptr;
		gs_eparam_t *input_is_srgb = nullptr;
	};

	struct SceneLitParams {
		gs_eparam_t *bg_tex = nullptr;
		gs_eparam_t *char_tex = nullptr;
		gs_eparam_t *fg_tex = nullptr;
		gs_eparam_t *bg_env = nullptr;
		gs_eparam_t *texel_size = nullptr;
		gs_eparam_t *light_dir = nullptr;
		gs_eparam_t *light_color = nullptr;
		gs_eparam_t *shadow_color = nullptr;

		gs_eparam_t *has_bg_layer = nullptr;
		gs_eparam_t *has_char_layer = nullptr;
		gs_eparam_t *has_fg_layer = nullptr;
		gs_eparam_t *has_bg_env = nullptr;
		gs_eparam_t *bg_is_linear = nullptr;
		gs_eparam_t *fg_is_linear = nullptr;
		gs_eparam_t *need_bg_lit = nullptr;
		gs_eparam_t *need_char_lit = nullptr;
		gs_eparam_t *cam_bg_m = nullptr;
		gs_eparam_t *cam_bg_t = nullptr;
		gs_eparam_t *cam_ch_m = nullptr;
		gs_eparam_t *cam_ch_t = nullptr;
		gs_eparam_t *cam_fg_m = nullptr;
		gs_eparam_t *cam_fg_t = nullptr;
		gs_eparam_t *mosaic_bg_px = nullptr;
		gs_eparam_t *mosaic_char_px = nullptr;

		gs_eparam_t *bg_exposure_ev = nullptr;
		gs_eparam_t *char_exposure_ev = nullptr;
		gs_eparam_t *bg_ambient_dim = nullptr;
		gs_eparam_t *char_ambient_dim = nullptr;
		gs_eparam_t *char_dir_shade = nullptr;
		gs_eparam_t *key_pool_strength = nullptr;
		gs_eparam_t *key_pool_radius = nullptr;
		gs_eparam_t *key_pool_center = nullptr;
		gs_eparam_t *shadow_depth_tint = nullptr;

		gs_eparam_t *cast_shadow_strength = nullptr;
		gs_eparam_t *cast_shadow_offset = nullptr;
		gs_eparam_t *cast_shadow_blur = nullptr;
		gs_eparam_t *aerial_haze_strength = nullptr;
		gs_eparam_t *aerial_haze_gradient = nullptr;
		gs_eparam_t *aerial_haze_color = nullptr;
		gs_eparam_t *dust_back_strength = nullptr;
		gs_eparam_t *dust_time = nullptr;
		gs_eparam_t *aspect_ratio = nullptr;

		gs_eparam_t *light_wrap_strength = nullptr;
		gs_eparam_t *light_wrap_width = nullptr;
		gs_eparam_t *light_wrap_bg_tint = nullptr;
		gs_eparam_t *rim_strength = nullptr;
		gs_eparam_t *rim_width = nullptr;
		gs_eparam_t *rim_softness = nullptr;
		gs_eparam_t *rim_opacity = nullptr;
		gs_eparam_t *rim_bg_modulate = nullptr;
		gs_eparam_t *rim_color = nullptr;
		gs_eparam_t *color_trace_strength = nullptr;
		gs_eparam_t *edge_soften = nullptr;
		gs_eparam_t *black_lift = nullptr;
		gs_eparam_t *shadow_tint_strength = nullptr;
		gs_eparam_t *bg_color_match = nullptr;

		gs_eparam_t *followspot_enabled = nullptr;
		gs_eparam_t *followspot_center = nullptr;
		gs_eparam_t *followspot_radius = nullptr;
		gs_eparam_t *followspot_softness = nullptr;
		gs_eparam_t *followspot_aspect = nullptr;
		gs_eparam_t *followspot_darkness = nullptr;
		gs_eparam_t *followspot_intensity = nullptr;
		gs_eparam_t *followspot_color = nullptr;
	};

	struct KawaseParams {
		gs_eparam_t *image = nullptr;
		gs_eparam_t *texel_size = nullptr;
		gs_eparam_t *kawase_offset = nullptr;
		gs_eparam_t *bloom_threshold = nullptr;
		gs_eparam_t *bloom_soft_knee = nullptr;
	};

	struct UberLensParams {
		gs_eparam_t *image = nullptr;
		gs_eparam_t *char_tex = nullptr;
		gs_eparam_t *bloom_tight_tex = nullptr;
		gs_eparam_t *bloom_mid_tex = nullptr;
		gs_eparam_t *bloom_wide_tex = nullptr;
		gs_eparam_t *diffusion_tex = nullptr;
		gs_eparam_t *orig_srgb = nullptr;
		gs_eparam_t *bg_bypass_srgb = nullptr;
		gs_eparam_t *ui_srgb = nullptr;
		gs_eparam_t *lut_tex = nullptr;

		gs_eparam_t *texel_size = nullptr;
		gs_eparam_t *aspect_ratio = nullptr;
		gs_eparam_t *time_sec = nullptr;
		gs_eparam_t *cam_ch_m = nullptr;
		gs_eparam_t *cam_ch_t = nullptr;

		gs_eparam_t *trans_motion_vec = nullptr;
		gs_eparam_t *trans_zoom_blur = nullptr;
		gs_eparam_t *trans_flash = nullptr;
		gs_eparam_t *trans_dip = nullptr;
		gs_eparam_t *trans_ca_boost = nullptr;

		gs_eparam_t *need_glow = nullptr;
		gs_eparam_t *has_char_layer = nullptr;
		gs_eparam_t *bloom_strength = nullptr;
		gs_eparam_t *bloom_wide_veil = nullptr;
		gs_eparam_t *bloom_tint_strength = nullptr;
		gs_eparam_t *bloom_tint_color = nullptr;
		gs_eparam_t *diffusion_strength = nullptr;
		gs_eparam_t *diffusion_softlight = nullptr;
		gs_eparam_t *face_guard_strength = nullptr;
		gs_eparam_t *halation_strength = nullptr;
		gs_eparam_t *halation_color = nullptr;

		gs_eparam_t *need_atmos = nullptr;
		gs_eparam_t *light_dir = nullptr;
		gs_eparam_t *light_elevation = nullptr;
		gs_eparam_t *light_color = nullptr;
		gs_eparam_t *para_warm_strength = nullptr;
		gs_eparam_t *para_warm_color = nullptr;
		gs_eparam_t *para_cool_strength = nullptr;
		gs_eparam_t *para_cool_color = nullptr;
		gs_eparam_t *god_rays_strength = nullptr;
		gs_eparam_t *god_rays_spread = nullptr;
		gs_eparam_t *dust_front_strength = nullptr;
		gs_eparam_t *dust_time = nullptr;
		gs_eparam_t *spot_center = nullptr;

		gs_eparam_t *stage_enabled = nullptr;
		gs_eparam_t *stage_beam_strength = nullptr;
		gs_eparam_t *stage_beam_count = nullptr;
		gs_eparam_t *stage_beam_width = nullptr;
		gs_eparam_t *stage_sweep_speed = nullptr;
		gs_eparam_t *stage_spotlight = nullptr;
		gs_eparam_t *stage_floor_glow = nullptr;
		gs_eparam_t *stage_pulse = nullptr;
		gs_eparam_t *stage_color_a = nullptr;
		gs_eparam_t *stage_color_b = nullptr;

		gs_eparam_t *followspot_haze = nullptr;
		gs_eparam_t *followspot_pos = nullptr;
		gs_eparam_t *followspot_rad = nullptr;
		gs_eparam_t *followspot_asp = nullptr;
		gs_eparam_t *followspot_col = nullptr;

		gs_eparam_t *ca_strength = nullptr;
		gs_eparam_t *ca_center_guard = nullptr;
		gs_eparam_t *vignette_strength = nullptr;
		gs_eparam_t *vignette_softness = nullptr;
		gs_eparam_t *vignette_color = nullptr;
		gs_eparam_t *grain_strength = nullptr;
		gs_eparam_t *grain_size = nullptr;
		gs_eparam_t *sharpen_strength = nullptr;

		gs_eparam_t *exposure_ev = nullptr;
		gs_eparam_t *contrast = nullptr;
		gs_eparam_t *toe_crush = nullptr;
		gs_eparam_t *saturation = nullptr;
		gs_eparam_t *temperature = nullptr;
		gs_eparam_t *tint = nullptr;
		gs_eparam_t *filmic_rolloff = nullptr;
		gs_eparam_t *shadow_color = nullptr;
		gs_eparam_t *shadow_depth_tint = nullptr;
		gs_eparam_t *highlight_tint_strength = nullptr;
		gs_eparam_t *highlight_tint_color = nullptr;
		gs_eparam_t *lift_rgb = nullptr;
		gs_eparam_t *gamma_rgb = nullptr;
		gs_eparam_t *gain_rgb = nullptr;
		gs_eparam_t *lut_strength = nullptr;
		gs_eparam_t *lut_size = nullptr;
		gs_eparam_t *master_strength = nullptr;
		gs_eparam_t *need_orig = nullptr;
		gs_eparam_t *has_bg_bypass = nullptr;
		gs_eparam_t *has_ui_layer = nullptr;
		gs_eparam_t *ab_enabled = nullptr;
		gs_eparam_t *ab_split_pos = nullptr;

		gs_eparam_t *fx_enabled = nullptr;
		gs_eparam_t *fx_fisheye = nullptr;
		gs_eparam_t *fx_crt_curvature = nullptr;
		gs_eparam_t *fx_scanlines = nullptr;
		gs_eparam_t *fx_glitch = nullptr;
		gs_eparam_t *fx_signal_wave = nullptr;
		gs_eparam_t *fx_flicker = nullptr;
		gs_eparam_t *fx_mosaic_px = nullptr;
	};

	void cache_effect_params();
	void handle_resize(uint32_t width, uint32_t height);
	void destroy_buffers();
	void reclaim_idle_buffers();

	static bool begin_pass(gs_texrender_t *rt, uint32_t w, uint32_t h);
	static void end_pass(gs_texrender_t *rt, gs_effect_t *eff, const char *tech, uint32_t w, uint32_t h);

	static void set_vec2(gs_eparam_t *p, float x, float y);
	static void set_vec3(gs_eparam_t *p, float x, float y, float z);
	static void set_vec4(gs_eparam_t *p, float x, float y, float z, float w);
	static void set_vec3_color(gs_eparam_t *p, const Color3 &c, bool to_linear);
	static void set_float(gs_eparam_t *p, float v);
	static void set_tex(gs_eparam_t *p, gs_texture_t *tex);

	static Color3 srgb_color_to_linear(const Color3 &c);

	// Only 5 compact GPU shaders loaded (Atmosphere fused into ovfx_lens_grade!)
	gs_effect_t *eff_prep_ = nullptr;
	gs_effect_t *eff_bokeh_ = nullptr;
	gs_effect_t *eff_scene_lit_ = nullptr;
	gs_effect_t *eff_kawase_ = nullptr;
	gs_effect_t *eff_lens_ = nullptr;
	bool effects_loaded_ = false;

	PrepParams prep_p_{};
	BokehParams bokeh_p_{};
	SceneLitParams scene_p_{};
	KawaseParams kawase_p_{};
	UberLensParams lens_p_{};

	// Ultra-lean VRAM pool: ONLY 1 full-res RGBA16F RT (merged_lin_) on normal scenes!
	uint32_t width_ = 0;
	uint32_t height_ = 0;
	uint64_t frame_counter_ = 0;

	ManagedRT orig_srgb_;  // Lazy GS_RGBA (only when A/B compare or master_strength < 1.0)
	ManagedRT dof_pre_;    // Shared lazy half-res RGBA16F pre-filter for buttery anti-aliased iris aperture blur
	ManagedRT bg_dof_;     // Lazy half-res/full-res RGBA16F (only when bg_blur_radius > 0)
	ManagedRT fg_dof_;     // Lazy half-res/full-res RGBA16F (only when fg_blur_radius > 0)
	ManagedRT merged_lin_; // THE single full-res RGBA16F scene buffer (16 MB @1080p)
	ManagedRT pre_warp_;   // Lazy RGBA16F ONLY when geometric UV warp (Fisheye/CRT/Glitch/Wave) + Glow/Atmos active

	// Lazy BG & FG linear-light crossfade buffers (allocated ONLY during layer swaps, reclaimed after 3s idle!)
	ManagedRT xfade_prev_bg_;
	ManagedRT xfade_prev_fg_;
	ManagedRT xfade_blended_bg_;
	ManagedRT xfade_blended_fg_;
	bool xfade_active_ = false;
	bool xfade_has_prev_bg_ = false;
	bool xfade_has_prev_fg_ = false;
	float xfade_duration_ = 0.90f;
	std::chrono::steady_clock::time_point xfade_start_{};

	// Compact 4B/px R10G10B10A2 ambient env down chain (1/8 -> 1/16, ~0.16 MB total!)
	std::array<ManagedRT, kEnvLevels> bg_env_down_{};

	// HDR Bloom pyramid (lazy RGBA16F; stops up-chain at 1/4 in Lite/Standard!)
	std::array<ManagedRT, kBloomLevels> bloom_down_{};
	std::array<ManagedRT, kBloomLevels - 1> bloom_up_{};

	// Compact 4B/px R10G10B10A2 1/4-res Diffusion pyramid (1/4 -> 1/8 -> 1/16 -> 1/8 -> 1/4, ~0.8 MB total!)
	std::array<ManagedRT, kDiffLevels> diff_down_{};
	std::array<ManagedRT, kDiffLevels - 1> diff_up_{};

	CubeLutTexture lut_;
	gs_texture_t *dummy_black_tex_ = nullptr;

	// Tiny 32x18 GPU-to-CPU probe buffers for Smart Auto-Adapt (lazy + auto-reclaimed)
	ManagedRT probe_rt_;
	gs_stagesurf_t *probe_stage_ = nullptr;
	uint64_t probe_last_frame_ = 0;
};

} // namespace ovfx
