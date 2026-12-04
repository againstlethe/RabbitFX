/*
 * RabbitFX v0.9 - Mega-Fusion 2-Pass Full-Res Linear HDR Render Graph
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "render-graph.hpp"

#include "../ui/i18n.hpp"

#include <graphics/vec2.h>
#include <graphics/vec3.h>
#include <graphics/vec4.h>
#include <obs-module.h>
#include <plugin-support.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

namespace ovfx {

namespace {

constexpr float kPi = 3.14159265358979323846f;

gs_effect_t *load_effect_rel(const char *rel_path)
{
	char *full = obs_module_file(rel_path);
	if (!full) {
		obs_log(LOG_ERROR, "Shader file not found in module data: %s", rel_path);
		return nullptr;
	}
	char *err = nullptr;
	gs_effect_t *eff = gs_effect_create_from_file(full, &err);
	if (!eff) {
		obs_log(LOG_ERROR, "Failed to compile shader %s: %s", rel_path, err ? err : "(unknown error)");
	}
	if (err)
		bfree(err);
	bfree(full);
	return eff;
}

uint32_t mip_dim(uint32_t base, int level)
{
	uint32_t v = base >> level;
	return v < 2 ? 2 : v;
}

} // namespace

RenderGraph::~RenderGraph()
{
	destroy();
}

bool RenderGraph::init_effects()
{
	if (effects_loaded_)
		return true;

	eff_prep_ = load_effect_rel("effects/ovfx_prep.effect");
	eff_bokeh_ = load_effect_rel("effects/ovfx_bokeh.effect");
	eff_scene_lit_ = load_effect_rel("effects/ovfx_character.effect");
	eff_kawase_ = load_effect_rel("effects/ovfx_kawase.effect");
	eff_lens_ = load_effect_rel("effects/ovfx_lens_grade.effect");

	uint32_t zero_px = 0x00000000u;
	const uint8_t *p = reinterpret_cast<const uint8_t *>(&zero_px);
	dummy_black_tex_ = gs_texture_create(1, 1, GS_RGBA, 1, &p, 0);

	effects_loaded_ = eff_prep_ && eff_bokeh_ && eff_scene_lit_ && eff_kawase_ && eff_lens_ && dummy_black_tex_;
	if (effects_loaded_) {
		cache_effect_params();
		obs_log(LOG_INFO, "RabbitFX v0.9 Mega-Fusion shaders compiled and uniform handles cached.");
	}
	return effects_loaded_;
}

void RenderGraph::cache_effect_params()
{
	auto gp = [](gs_effect_t *e, const char *n) -> gs_eparam_t * {
		return e ? gs_effect_get_param_by_name(e, n) : nullptr;
	};

	prep_p_.image = gp(eff_prep_, "image");
	prep_p_.layer_bg = gp(eff_prep_, "layer_bg");
	prep_p_.layer_char = gp(eff_prep_, "layer_char");
	prep_p_.layer_fg = gp(eff_prep_, "layer_fg");
	prep_p_.xfade_alpha = gp(eff_prep_, "xfade_alpha");
	prep_p_.cam_bg_m = gp(eff_prep_, "cam_bg_m");
	prep_p_.cam_bg_t = gp(eff_prep_, "cam_bg_t");
	prep_p_.cam_ch_m = gp(eff_prep_, "cam_ch_m");
	prep_p_.cam_ch_t = gp(eff_prep_, "cam_ch_t");
	prep_p_.cam_fg_m = gp(eff_prep_, "cam_fg_m");
	prep_p_.cam_fg_t = gp(eff_prep_, "cam_fg_t");

	bokeh_p_.image = gp(eff_bokeh_, "image");
	bokeh_p_.texel_size = gp(eff_bokeh_, "texel_size");
	bokeh_p_.blur_radius = gp(eff_bokeh_, "blur_radius");
	bokeh_p_.bokeh_boost = gp(eff_bokeh_, "bokeh_boost");
	bokeh_p_.kawase_offset = gp(eff_bokeh_, "kawase_offset");
	bokeh_p_.cam_m = gp(eff_bokeh_, "cam_m");
	bokeh_p_.cam_t = gp(eff_bokeh_, "cam_t");
	bokeh_p_.cam_zero_oob = gp(eff_bokeh_, "cam_zero_oob");
	bokeh_p_.input_is_srgb = gp(eff_bokeh_, "input_is_srgb");

	scene_p_.bg_tex = gp(eff_scene_lit_, "bg_tex");
	scene_p_.char_tex = gp(eff_scene_lit_, "char_tex");
	scene_p_.fg_tex = gp(eff_scene_lit_, "fg_tex");
	scene_p_.bg_env = gp(eff_scene_lit_, "bg_env");
	scene_p_.texel_size = gp(eff_scene_lit_, "texel_size");
	scene_p_.light_dir = gp(eff_scene_lit_, "light_dir");
	scene_p_.light_color = gp(eff_scene_lit_, "light_color");
	scene_p_.shadow_color = gp(eff_scene_lit_, "shadow_color");

	scene_p_.has_bg_layer = gp(eff_scene_lit_, "has_bg_layer");
	scene_p_.has_char_layer = gp(eff_scene_lit_, "has_char_layer");
	scene_p_.has_fg_layer = gp(eff_scene_lit_, "has_fg_layer");
	scene_p_.has_bg_env = gp(eff_scene_lit_, "has_bg_env");
	scene_p_.bg_is_linear = gp(eff_scene_lit_, "bg_is_linear");
	scene_p_.fg_is_linear = gp(eff_scene_lit_, "fg_is_linear");
	scene_p_.need_bg_lit = gp(eff_scene_lit_, "need_bg_lit");
	scene_p_.need_char_lit = gp(eff_scene_lit_, "need_char_lit");
	scene_p_.cam_bg_m = gp(eff_scene_lit_, "cam_bg_m");
	scene_p_.cam_bg_t = gp(eff_scene_lit_, "cam_bg_t");
	scene_p_.cam_ch_m = gp(eff_scene_lit_, "cam_ch_m");
	scene_p_.cam_ch_t = gp(eff_scene_lit_, "cam_ch_t");
	scene_p_.cam_fg_m = gp(eff_scene_lit_, "cam_fg_m");
	scene_p_.cam_fg_t = gp(eff_scene_lit_, "cam_fg_t");
	scene_p_.mosaic_bg_px = gp(eff_scene_lit_, "mosaic_bg_px");
	scene_p_.mosaic_char_px = gp(eff_scene_lit_, "mosaic_char_px");

	scene_p_.bg_exposure_ev = gp(eff_scene_lit_, "bg_exposure_ev");
	scene_p_.char_exposure_ev = gp(eff_scene_lit_, "char_exposure_ev");
	scene_p_.bg_ambient_dim = gp(eff_scene_lit_, "bg_ambient_dim");
	scene_p_.char_ambient_dim = gp(eff_scene_lit_, "char_ambient_dim");
	scene_p_.char_dir_shade = gp(eff_scene_lit_, "char_dir_shade");
	scene_p_.key_pool_strength = gp(eff_scene_lit_, "key_pool_strength");
	scene_p_.key_pool_radius = gp(eff_scene_lit_, "key_pool_radius");
	scene_p_.key_pool_center = gp(eff_scene_lit_, "key_pool_center");
	scene_p_.shadow_depth_tint = gp(eff_scene_lit_, "shadow_depth_tint");

	scene_p_.cast_shadow_strength = gp(eff_scene_lit_, "cast_shadow_strength");
	scene_p_.cast_shadow_offset = gp(eff_scene_lit_, "cast_shadow_offset");
	scene_p_.cast_shadow_blur = gp(eff_scene_lit_, "cast_shadow_blur");
	scene_p_.aerial_haze_strength = gp(eff_scene_lit_, "aerial_haze_strength");
	scene_p_.aerial_haze_gradient = gp(eff_scene_lit_, "aerial_haze_gradient");
	scene_p_.aerial_haze_color = gp(eff_scene_lit_, "aerial_haze_color");
	scene_p_.dust_back_strength = gp(eff_scene_lit_, "dust_back_strength");
	scene_p_.dust_time = gp(eff_scene_lit_, "dust_time");
	scene_p_.aspect_ratio = gp(eff_scene_lit_, "aspect_ratio");

	scene_p_.light_wrap_strength = gp(eff_scene_lit_, "light_wrap_strength");
	scene_p_.light_wrap_width = gp(eff_scene_lit_, "light_wrap_width");
	scene_p_.light_wrap_bg_tint = gp(eff_scene_lit_, "light_wrap_bg_tint");
	scene_p_.rim_strength = gp(eff_scene_lit_, "rim_strength");
	scene_p_.rim_width = gp(eff_scene_lit_, "rim_width");
	scene_p_.rim_softness = gp(eff_scene_lit_, "rim_softness");
	scene_p_.rim_opacity = gp(eff_scene_lit_, "rim_opacity");
	scene_p_.rim_bg_modulate = gp(eff_scene_lit_, "rim_bg_modulate");
	scene_p_.rim_color = gp(eff_scene_lit_, "rim_color");
	scene_p_.color_trace_strength = gp(eff_scene_lit_, "color_trace_strength");
	scene_p_.edge_soften = gp(eff_scene_lit_, "edge_soften");
	scene_p_.black_lift = gp(eff_scene_lit_, "black_lift");
	scene_p_.shadow_tint_strength = gp(eff_scene_lit_, "shadow_tint_strength");
	scene_p_.bg_color_match = gp(eff_scene_lit_, "bg_color_match");

	scene_p_.followspot_enabled = gp(eff_scene_lit_, "followspot_enabled");
	scene_p_.followspot_center = gp(eff_scene_lit_, "followspot_center");
	scene_p_.followspot_radius = gp(eff_scene_lit_, "followspot_radius");
	scene_p_.followspot_softness = gp(eff_scene_lit_, "followspot_softness");
	scene_p_.followspot_aspect = gp(eff_scene_lit_, "followspot_aspect");
	scene_p_.followspot_darkness = gp(eff_scene_lit_, "followspot_darkness");
	scene_p_.followspot_intensity = gp(eff_scene_lit_, "followspot_intensity");
	scene_p_.followspot_color = gp(eff_scene_lit_, "followspot_color");

	kawase_p_.image = gp(eff_kawase_, "image");
	kawase_p_.texel_size = gp(eff_kawase_, "texel_size");
	kawase_p_.kawase_offset = gp(eff_kawase_, "kawase_offset");
	kawase_p_.bloom_threshold = gp(eff_kawase_, "bloom_threshold");
	kawase_p_.bloom_soft_knee = gp(eff_kawase_, "bloom_soft_knee");

	lens_p_.image = gp(eff_lens_, "image");
	lens_p_.char_tex = gp(eff_lens_, "char_tex");
	lens_p_.bloom_tight_tex = gp(eff_lens_, "bloom_tight_tex");
	lens_p_.bloom_mid_tex = gp(eff_lens_, "bloom_mid_tex");
	lens_p_.bloom_wide_tex = gp(eff_lens_, "bloom_wide_tex");
	lens_p_.diffusion_tex = gp(eff_lens_, "diffusion_tex");
	lens_p_.orig_srgb = gp(eff_lens_, "orig_srgb");
	lens_p_.bg_bypass_srgb = gp(eff_lens_, "bg_bypass_srgb");
	lens_p_.ui_srgb = gp(eff_lens_, "ui_srgb");
	lens_p_.lut_tex = gp(eff_lens_, "lut_tex");

	lens_p_.texel_size = gp(eff_lens_, "texel_size");
	lens_p_.aspect_ratio = gp(eff_lens_, "aspect_ratio");
	lens_p_.time_sec = gp(eff_lens_, "time_sec");
	lens_p_.cam_ch_m = gp(eff_lens_, "cam_ch_m");
	lens_p_.cam_ch_t = gp(eff_lens_, "cam_ch_t");

	lens_p_.trans_motion_vec = gp(eff_lens_, "trans_motion_vec");
	lens_p_.trans_zoom_blur = gp(eff_lens_, "trans_zoom_blur");
	lens_p_.trans_flash = gp(eff_lens_, "trans_flash");
	lens_p_.trans_dip = gp(eff_lens_, "trans_dip");
	lens_p_.trans_ca_boost = gp(eff_lens_, "trans_ca_boost");

	lens_p_.need_glow = gp(eff_lens_, "need_glow");
	lens_p_.has_char_layer = gp(eff_lens_, "has_char_layer");
	lens_p_.bloom_strength = gp(eff_lens_, "bloom_strength");
	lens_p_.bloom_wide_veil = gp(eff_lens_, "bloom_wide_veil");
	lens_p_.bloom_tint_strength = gp(eff_lens_, "bloom_tint_strength");
	lens_p_.bloom_tint_color = gp(eff_lens_, "bloom_tint_color");
	lens_p_.diffusion_strength = gp(eff_lens_, "diffusion_strength");
	lens_p_.diffusion_softlight = gp(eff_lens_, "diffusion_softlight");
	lens_p_.face_guard_strength = gp(eff_lens_, "face_guard_strength");
	lens_p_.halation_strength = gp(eff_lens_, "halation_strength");
	lens_p_.halation_color = gp(eff_lens_, "halation_color");

	lens_p_.need_atmos = gp(eff_lens_, "need_atmos");
	lens_p_.light_dir = gp(eff_lens_, "light_dir");
	lens_p_.light_elevation = gp(eff_lens_, "light_elevation");
	lens_p_.light_color = gp(eff_lens_, "light_color");
	lens_p_.para_warm_strength = gp(eff_lens_, "para_warm_strength");
	lens_p_.para_warm_color = gp(eff_lens_, "para_warm_color");
	lens_p_.para_cool_strength = gp(eff_lens_, "para_cool_strength");
	lens_p_.para_cool_color = gp(eff_lens_, "para_cool_color");
	lens_p_.god_rays_strength = gp(eff_lens_, "god_rays_strength");
	lens_p_.god_rays_spread = gp(eff_lens_, "god_rays_spread");
	lens_p_.dust_front_strength = gp(eff_lens_, "dust_front_strength");
	lens_p_.dust_time = gp(eff_lens_, "dust_time");
	lens_p_.spot_center = gp(eff_lens_, "spot_center");

	lens_p_.stage_enabled = gp(eff_lens_, "stage_enabled");
	lens_p_.stage_beam_strength = gp(eff_lens_, "stage_beam_strength");
	lens_p_.stage_beam_count = gp(eff_lens_, "stage_beam_count");
	lens_p_.stage_beam_width = gp(eff_lens_, "stage_beam_width");
	lens_p_.stage_sweep_speed = gp(eff_lens_, "stage_sweep_speed");
	lens_p_.stage_spotlight = gp(eff_lens_, "stage_spotlight");
	lens_p_.stage_floor_glow = gp(eff_lens_, "stage_floor_glow");
	lens_p_.stage_pulse = gp(eff_lens_, "stage_pulse");
	lens_p_.stage_color_a = gp(eff_lens_, "stage_color_a");
	lens_p_.stage_color_b = gp(eff_lens_, "stage_color_b");

	lens_p_.followspot_haze = gp(eff_lens_, "followspot_haze");
	lens_p_.followspot_pos = gp(eff_lens_, "followspot_pos");
	lens_p_.followspot_rad = gp(eff_lens_, "followspot_rad");
	lens_p_.followspot_asp = gp(eff_lens_, "followspot_asp");
	lens_p_.followspot_col = gp(eff_lens_, "followspot_col");

	lens_p_.ca_strength = gp(eff_lens_, "ca_strength");
	lens_p_.ca_center_guard = gp(eff_lens_, "ca_center_guard");
	lens_p_.vignette_strength = gp(eff_lens_, "vignette_strength");
	lens_p_.vignette_softness = gp(eff_lens_, "vignette_softness");
	lens_p_.vignette_color = gp(eff_lens_, "vignette_color");
	lens_p_.grain_strength = gp(eff_lens_, "grain_strength");
	lens_p_.grain_size = gp(eff_lens_, "grain_size");
	lens_p_.sharpen_strength = gp(eff_lens_, "sharpen_strength");

	lens_p_.exposure_ev = gp(eff_lens_, "exposure_ev");
	lens_p_.contrast = gp(eff_lens_, "contrast");
	lens_p_.toe_crush = gp(eff_lens_, "toe_crush");
	lens_p_.saturation = gp(eff_lens_, "saturation");
	lens_p_.temperature = gp(eff_lens_, "temperature");
	lens_p_.tint = gp(eff_lens_, "tint");
	lens_p_.filmic_rolloff = gp(eff_lens_, "filmic_rolloff");
	lens_p_.shadow_color = gp(eff_lens_, "shadow_color");
	lens_p_.shadow_depth_tint = gp(eff_lens_, "shadow_depth_tint");
	lens_p_.highlight_tint_strength = gp(eff_lens_, "highlight_tint_strength");
	lens_p_.highlight_tint_color = gp(eff_lens_, "highlight_tint_color");
	lens_p_.lift_rgb = gp(eff_lens_, "lift_rgb");
	lens_p_.gamma_rgb = gp(eff_lens_, "gamma_rgb");
	lens_p_.gain_rgb = gp(eff_lens_, "gain_rgb");
	lens_p_.lut_strength = gp(eff_lens_, "lut_strength");
	lens_p_.lut_size = gp(eff_lens_, "lut_size");
	lens_p_.master_strength = gp(eff_lens_, "master_strength");
	lens_p_.need_orig = gp(eff_lens_, "need_orig");
	lens_p_.has_bg_bypass = gp(eff_lens_, "has_bg_bypass");
	lens_p_.has_ui_layer = gp(eff_lens_, "has_ui_layer");
	lens_p_.ab_enabled = gp(eff_lens_, "ab_enabled");
	lens_p_.ab_split_pos = gp(eff_lens_, "ab_split_pos");

	lens_p_.fx_enabled = gp(eff_lens_, "fx_enabled");
	lens_p_.fx_fisheye = gp(eff_lens_, "fx_fisheye");
	lens_p_.fx_crt_curvature = gp(eff_lens_, "fx_crt_curvature");
	lens_p_.fx_scanlines = gp(eff_lens_, "fx_scanlines");
	lens_p_.fx_glitch = gp(eff_lens_, "fx_glitch");
	lens_p_.fx_signal_wave = gp(eff_lens_, "fx_signal_wave");
	lens_p_.fx_flicker = gp(eff_lens_, "fx_flicker");
	lens_p_.fx_mosaic_px = gp(eff_lens_, "fx_mosaic_px");
}

void RenderGraph::destroy_buffers()
{
	orig_srgb_.destroy();
	dof_pre_.destroy();
	bg_dof_.destroy();
	fg_dof_.destroy();
	merged_lin_.destroy();
	pre_warp_.destroy();
	xfade_prev_bg_.destroy();
	xfade_prev_fg_.destroy();
	xfade_blended_bg_.destroy();
	xfade_blended_fg_.destroy();
	xfade_active_ = false;
	xfade_has_prev_bg_ = false;
	xfade_has_prev_fg_ = false;

	for (auto &rt : bg_env_down_)
		rt.destroy();
	for (auto &rt : bloom_down_)
		rt.destroy();
	for (auto &rt : bloom_up_)
		rt.destroy();
	for (auto &rt : diff_down_)
		rt.destroy();
	for (auto &rt : diff_up_)
		rt.destroy();

	width_ = 0;
	height_ = 0;
}

void RenderGraph::reclaim_idle_buffers()
{
	orig_srgb_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	dof_pre_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	bg_dof_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	fg_dof_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	merged_lin_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	pre_warp_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	xfade_prev_bg_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	xfade_prev_fg_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	xfade_blended_bg_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	xfade_blended_fg_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);

	for (auto &rt : bg_env_down_)
		rt.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	for (auto &rt : bloom_down_)
		rt.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	for (auto &rt : bloom_up_)
		rt.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	for (auto &rt : diff_down_)
		rt.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	for (auto &rt : diff_up_)
		rt.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);

	probe_rt_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	if (probe_stage_ && frame_counter_ > probe_last_frame_ &&
	    (frame_counter_ - probe_last_frame_) >= kIdleReclaimFrames) {
		gs_stagesurface_destroy(probe_stage_);
		probe_stage_ = nullptr;
	}
}

void RenderGraph::tick_passthrough_reclaim()
{
	++frame_counter_;
	if ((frame_counter_ % 60) == 0) {
		reclaim_idle_buffers();
	}
}

void RenderGraph::snapshot_layers_for_crossfade(gs_texture_t *bg_tex, gs_texture_t *fg_tex, uint32_t width,
						uint32_t height, float duration_sec)
{
	if (!effects_loaded_ || width == 0 || height == 0 || duration_sec <= 0.01f)
		return;

	handle_resize(width, height);

	// If already mid-crossfade (rapid preset clicking), capture the current mid-dissolve output so there is zero pop!
	gs_texture_t *src_bg = bg_tex;
	gs_texture_t *src_fg = fg_tex;
	if (xfade_active_) {
		if (xfade_blended_bg_.rt) {
			if (gs_texture_t *bt = gs_texrender_get_texture(xfade_blended_bg_.rt))
				src_bg = bt;
		}
		if (xfade_blended_fg_.rt) {
			if (gs_texture_t *ft = gs_texrender_get_texture(xfade_blended_fg_.rt))
				src_fg = ft;
		}
	}

	gs_effect_t *def_eff = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_eparam_t *def_img = def_eff ? gs_effect_get_param_by_name(def_eff, "image") : nullptr;
	if (!def_eff || !def_img)
		return;

	auto copy_tex = [&](gs_texture_t *src, ManagedRT &dst) -> bool {
		if (!src)
			return false;
		gs_texrender_t *rt = dst.acquire(GS_RGBA, frame_counter_);
		if (!begin_pass(rt, width, height))
			return false;
		gs_enable_depth_test(false);
		gs_set_cull_mode(GS_NEITHER);
		while (gs_effect_loop(def_eff, "Draw")) {
			gs_effect_set_texture(def_img, src);
			gs_draw_sprite(src, 0, width, height);
		}
		gs_texrender_end(rt);
		return true;
	};

	gs_blend_state_push();
	xfade_has_prev_bg_ = copy_tex(src_bg, xfade_prev_bg_);
	xfade_has_prev_fg_ = copy_tex(src_fg, xfade_prev_fg_);
	gs_blend_state_pop();

	xfade_duration_ = std::clamp(duration_sec, 0.20f, 4.0f);
	xfade_start_ = std::chrono::steady_clock::now();
	xfade_active_ = xfade_has_prev_bg_ || xfade_has_prev_fg_;
}

void RenderGraph::destroy()
{
	destroy_buffers();
	lut_.destroy();

	if (dummy_black_tex_) {
		gs_texture_destroy(dummy_black_tex_);
		dummy_black_tex_ = nullptr;
	}
	probe_rt_.destroy();
	if (probe_stage_) {
		gs_stagesurface_destroy(probe_stage_);
		probe_stage_ = nullptr;
	}
	auto free_eff = [](gs_effect_t *&e) {
		if (e) {
			gs_effect_destroy(e);
			e = nullptr;
		}
	};
	free_eff(eff_prep_);
	free_eff(eff_bokeh_);
	free_eff(eff_scene_lit_);
	free_eff(eff_kawase_);
	free_eff(eff_lens_);
	prep_p_ = {};
	bokeh_p_ = {};
	scene_p_ = {};
	kawase_p_ = {};
	lens_p_ = {};
	effects_loaded_ = false;
}

void RenderGraph::handle_resize(uint32_t width, uint32_t height)
{
	if (width_ == width && height_ == height)
		return;
	destroy_buffers();
	width_ = width;
	height_ = height;
}

bool RenderGraph::begin_pass(gs_texrender_t *rt, uint32_t w, uint32_t h)
{
	if (!rt)
		return false;
	gs_texrender_reset(rt);
	if (gs_texrender_begin(rt, w, h)) {
		gs_ortho(0.0f, static_cast<float>(w), 0.0f, static_cast<float>(h), -100.0f, 100.0f);
		gs_enable_blending(false);
		return true;
	}
	return false;
}

void RenderGraph::end_pass(gs_texrender_t *rt, gs_effect_t *eff, const char *tech, uint32_t w, uint32_t h)
{
	while (gs_effect_loop(eff, tech)) {
		gs_draw_sprite(nullptr, 0, w, h);
	}
	gs_enable_blending(true);
	gs_texrender_end(rt);
}

void RenderGraph::set_vec2(gs_eparam_t *p, float x, float y)
{
	if (p) {
		struct vec2 v;
		vec2_set(&v, x, y);
		gs_effect_set_vec2(p, &v);
	}
}

void RenderGraph::set_vec3(gs_eparam_t *p, float x, float y, float z)
{
	if (p) {
		struct vec3 v;
		vec3_set(&v, x, y, z);
		gs_effect_set_vec3(p, &v);
	}
}

void RenderGraph::set_vec4(gs_eparam_t *p, float x, float y, float z, float w)
{
	if (p) {
		struct vec4 v;
		vec4_set(&v, x, y, z, w);
		gs_effect_set_vec4(p, &v);
	}
}

Color3 RenderGraph::srgb_color_to_linear(const Color3 &c)
{
	auto f = [](float v) -> float {
		v = std::clamp(v, 0.0f, 1.0f);
		return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
	};
	return {f(c.r), f(c.g), f(c.b)};
}

void RenderGraph::set_vec3_color(gs_eparam_t *p, const Color3 &c, bool to_linear)
{
	Color3 out = to_linear ? srgb_color_to_linear(c) : c;
	set_vec3(p, out.r, out.g, out.b);
}

void RenderGraph::set_float(gs_eparam_t *p, float v)
{
	if (p)
		gs_effect_set_float(p, v);
}

void RenderGraph::set_tex(gs_eparam_t *p, gs_texture_t *tex)
{
	if (p)
		gs_effect_set_texture(p, tex);
}

float RenderGraph::render(const SceneBucketTextures &buckets, uint32_t width, uint32_t height, const FxParams &params,
			  float elapsed_time_sec, const TransitionFxState &trans_fx)
{
	if (!effects_loaded_ || width == 0 || height == 0)
		return 0.0f;

	auto t0 = std::chrono::steady_clock::now();
	++frame_counter_;

	handle_resize(width, height);

	if (params.color_enabled && params.lut_strength > 0.001f && !params.lut_path.empty()) {
		lut_.load_if_changed(params.lut_path);
	}

	const float fw = static_cast<float>(width);
	const float fh = static_cast<float>(height);
	const float aspect = fw / std::max(fh, 1.0f);
	const float res_scale = fh / 1080.0f;

	const float rad = params.light_angle_deg * (kPi / 180.0f);
	const float light_dx = std::cos(rad);
	const float light_dy = -std::sin(rad);

	// =========================================================================
	// TRUE 2.5D MULTI-PLANE CINEMA CAMERA + PARALLAX + HANDHELD + BREATHING
	// Computes exact aspect-corrected 2x2 affine inverse UV matrices per depth plane:
	// - BG Plane: moves slower & zooms gentler, with automatic overscan guard (zero black corners!)
	// - Character Plane: 1:1 focus subject with clean OOB alpha fade
	// - FG Plane: moves faster & zooms stronger for dramatic 2.5D depth parallax
	// - UI Bypass layers remain 100% locked to screen coordinates
	// =========================================================================
	struct CamPlane2D {
		float m00 = 1.0f;
		float m01 = 0.0f;
		float m10 = 0.0f;
		float m11 = 1.0f;
		float tx = 0.0f;
		float ty = 0.0f;
	};
	auto make_cam_plane = [](float scale, float roll_rad, float tx, float ty, float asp, bool auto_overscan_cover,
				 bool steady_spin_cover = false) -> CamPlane2D {
		const float safe_asp = std::max(asp, 0.25f);
		float s = std::max(scale, 0.45f);
		const float cr = std::cos(roll_rad);
		const float sr = std::sin(roll_rad);
		if (auto_overscan_cover) {
			tx = std::clamp(tx, -0.42f, 0.42f);
			ty = std::clamp(ty, -0.42f, 0.42f);
			const float avail_x = std::max(0.08f, 0.5f - std::abs(tx));
			const float avail_y = std::max(0.08f, 0.5f - std::abs(ty));
			float min_s = 1.0f;
			if (steady_spin_cover) {
				// Constant diagonal bounding-circle cover during 360-deg spin -> zero zoom pumping & zero black corners!
				const float diag_half_y = 0.5f * std::hypot(safe_asp, 1.0f);
				const float diag_half_x = diag_half_y / safe_asp;
				min_s = std::max(diag_half_x / avail_x, diag_half_y / avail_y);
			} else {
				const float hx = 0.5f * (std::abs(cr) + std::abs(sr) / safe_asp);
				const float hy = 0.5f * (std::abs(sr) * safe_asp + std::abs(cr));
				min_s = std::max(hx / avail_x, hy / avail_y);
			}
			if (s < min_s)
				s = min_s;
		}
		const float c = cr / s;
		const float sn = sr / s;
		return {c, -sn / safe_asp, sn * safe_asp, c, tx, ty};
	};

	const bool cam_on = params.cam_enabled;
	float cam_px = cam_on ? params.cam_pan_x : 0.0f;
	float cam_py = cam_on ? params.cam_pan_y : 0.0f;
	float cam_zm = cam_on ? std::clamp(params.cam_zoom, 0.75f, 2.60f) : 1.0f;
	float cam_rl_deg = cam_on ? params.cam_roll_deg : 0.0f;
	const float cam_par = std::clamp(params.cam_parallax, 0.0f, 1.60f);

	// Per-shot continuous motion (horizontal/vertical glide, dolly breathe, orbit, pendulum roll, 360 spin, push-in)
	if (cam_on) {
		cam_px += trans_fx.cont_pan_x;
		cam_py += trans_fx.cont_pan_y;
		cam_zm = std::clamp(cam_zm + trans_fx.cont_zoom_add, 0.70f, 2.80f);
		cam_rl_deg += trans_fx.cont_roll_deg;
	}

	// Organic cinema handheld micro-drift (multi-harmonic irrational Lissajous -> zero robotic loop!)
	if (cam_on && params.cam_handheld > 0.001f) {
		const float h = std::clamp(params.cam_handheld, 0.0f, 1.0f);
		const float t = elapsed_time_sec;
		cam_px += (std::sin(t * 0.73f) * 0.55f + std::sin(t * 1.61f + 1.3f) * 0.30f +
			   std::sin(t * 2.89f + 2.7f) * 0.15f) *
			  h * 0.011f;
		cam_py += (std::cos(t * 0.61f + 0.5f) * 0.58f + std::sin(t * 1.37f + 2.1f) * 0.28f +
			   std::cos(t * 2.43f + 0.8f) * 0.14f) *
			  h * 0.0085f;
		cam_rl_deg += (std::sin(t * 0.53f + 1.1f) * 0.65f + std::cos(t * 1.29f + 0.3f) * 0.35f) * h * 0.65f;
	}

	// Synchronized 2.5D parallax breath during lighting preset / scene transitions
	cam_px += trans_fx.pan_breath_x;
	cam_zm = std::max(0.75f, cam_zm * (1.0f + trans_fx.dolly_breath));

	// Plane depth multipliers (higher cam_parallax => deeper separation between BG, Char, and FG!)
	const float p_norm = std::clamp(cam_par * 0.72f, 0.0f, 1.0f);
	const float bg_pan_k = std::max(0.18f, 1.0f - 0.42f * cam_par);
	const float fg_pan_k = 1.0f + 0.62f * cam_par;
	const float bg_zoom_k = 1.0f - 0.24f * p_norm;
	const float fg_zoom_k = 1.0f + 0.38f * cam_par;
	const float bg_roll_k = trans_fx.steady_spin_overscan ? 1.0f : (1.0f - 0.14f * p_norm);
	const float fg_roll_k = trans_fx.steady_spin_overscan ? 1.0f : (1.0f + 0.14f * cam_par);

	float bg_tx = cam_px * bg_pan_k;
	float bg_ty = cam_py * bg_pan_k;
	float ch_tx = cam_px;
	float ch_ty = cam_py;
	float fg_tx = cam_px * fg_pan_k;
	float fg_ty = cam_py * fg_pan_k;

	float bg_scale = std::max(0.55f, 1.0f + (cam_zm - 1.0f) * bg_zoom_k);
	float ch_scale = std::max(0.55f, cam_zm);
	float fg_scale = std::max(0.55f, 1.0f + (cam_zm - 1.0f) * fg_zoom_k);

	// Compose optional ambient breathing parallax (Module 2) cleanly on top of Cinema Camera
	if (params.parallax_enabled && params.parallax_amount > 0.001f) {
		const float pt = elapsed_time_sec * std::max(params.parallax_speed, 0.05f);
		const float amp = std::clamp(params.parallax_amount, 0.0f, 1.5f);
		const float sway_x =
			(std::sin(pt * 0.95f) * 0.72f + std::sin(pt * 1.73f + 0.9f) * 0.28f) * amp * 0.022f;
		const float sway_y =
			(std::cos(pt * 0.78f + 0.4f) * 0.68f + std::sin(pt * 1.41f) * 0.32f) * amp * 0.016f;
		bg_tx -= sway_x * 0.78f;
		bg_ty -= sway_y * 0.72f;
		ch_tx += sway_x * 0.14f;
		ch_ty += sway_y * 0.12f;
		fg_tx += sway_x * 1.65f;
		fg_ty += sway_y * 1.45f;
		const float breath_ov = 1.0f + amp * 0.082f;
		bg_scale *= breath_ov;
		ch_scale *= breath_ov;
		fg_scale *= breath_ov;
	}

	const float roll_rad = cam_rl_deg * (kPi / 180.0f);
	const bool bg_needs_overscan = buckets.has_bg;
	const CamPlane2D cam_bg = make_cam_plane(bg_scale, roll_rad * bg_roll_k, bg_tx, bg_ty, aspect,
						 bg_needs_overscan, trans_fx.steady_spin_overscan);
	const CamPlane2D cam_ch = make_cam_plane(ch_scale, roll_rad, ch_tx, ch_ty, aspect, false, false);
	const CamPlane2D cam_fg = make_cam_plane(fg_scale, roll_rad * fg_roll_k, fg_tx, fg_ty, aspect, false, false);

	gs_texture_t *raw_bg = buckets.has_bg && buckets.bg ? buckets.bg : dummy_black_tex_;
	gs_texture_t *raw_bg_bypass =
		buckets.has_bg_bypass && buckets.bg_bypass ? buckets.bg_bypass : dummy_black_tex_;
	gs_texture_t *raw_ch = buckets.has_character && buckets.character ? buckets.character : dummy_black_tex_;
	gs_texture_t *raw_fg = buckets.has_fg && buckets.fg ? buckets.fg : dummy_black_tex_;
	gs_texture_t *raw_ui = buckets.has_ui && buckets.ui ? buckets.ui : dummy_black_tex_;
	bool eff_has_bg = buckets.has_bg;
	bool eff_has_fg = buckets.has_fg;

	const bool sculpt = params.sculpture_enabled;
	const float integ_mix = std::max(params.integration_mix, 0.0f);
	const float atmos_mix = std::max(params.atmosphere_mix, 0.0f);
	// 37-tap photographic circular iris in Standard & Cinema, 19-tap circular iris in Lite
	const char *bokeh_tech =
		(params.quality_tier == static_cast<int>(QualityTier::Lite)) ? "BokehDisk16" : "BokehDisk32";

	gs_blend_state_push();

	// =========================================================================
	// OPTIONAL LINEAR-LIGHT BG/FG LAYER CROSSFADE (Active ONLY while swapping preset layers!)
	// Character stays 100% live 60fps with ZERO ghosting; only BG & FG smoothly dissolve in linear light.
	// =========================================================================
	if (xfade_active_) {
		float raw_t = std::chrono::duration<float>(t0 - xfade_start_).count() / std::max(xfade_duration_, 0.05f);
		if (raw_t >= 1.0f) {
			xfade_active_ = false;
			xfade_has_prev_bg_ = false;
			xfade_has_prev_fg_ = false;
		} else {
			raw_t = std::clamp(raw_t, 0.0f, 1.0f);
			float u = 1.0f - std::pow(1.0f - raw_t, 1.22f);
			float alpha = u * u * u * (u * (u * 6.0f - 15.0f) + 10.0f);

			if (xfade_has_prev_bg_ || eff_has_bg) {
				gs_texture_t *prev_bg_tex =
					(xfade_has_prev_bg_ && xfade_prev_bg_.rt)
						? gs_texrender_get_texture(xfade_prev_bg_.rt)
						: dummy_black_tex_;
				gs_texrender_t *bl_rt = xfade_blended_bg_.acquire(GS_RGBA, frame_counter_);
				if (prev_bg_tex && begin_pass(bl_rt, width, height)) {
					set_tex(prep_p_.image, prev_bg_tex);
					set_tex(prep_p_.layer_bg, raw_bg);
					set_float(prep_p_.xfade_alpha, alpha);
					end_pass(bl_rt, eff_prep_, "CrossfadeLayer", width, height);
					if (gs_texture_t *bt = gs_texrender_get_texture(bl_rt)) {
						raw_bg = bt;
						eff_has_bg = true;
					}
				}
			}

			if (xfade_has_prev_fg_ || eff_has_fg) {
				gs_texture_t *prev_fg_tex =
					(xfade_has_prev_fg_ && xfade_prev_fg_.rt)
						? gs_texrender_get_texture(xfade_prev_fg_.rt)
						: dummy_black_tex_;
				gs_texrender_t *bl_rt = xfade_blended_fg_.acquire(GS_RGBA, frame_counter_);
				if (prev_fg_tex && begin_pass(bl_rt, width, height)) {
					set_tex(prep_p_.image, prev_fg_tex);
					set_tex(prep_p_.layer_bg, raw_fg);
					set_float(prep_p_.xfade_alpha, alpha);
					end_pass(bl_rt, eff_prep_, "CrossfadeLayer", width, height);
					if (gs_texture_t *ft = gs_texrender_get_texture(bl_rt)) {
						raw_fg = ft;
						eff_has_fg = true;
					}
				}
			}
		}
	}

	// =========================================================================
	// OPTIONAL PASS 0: Original Reference (ONLY when A/B compare or master_strength < 1.0)
	// =========================================================================
	const bool need_orig = params.ab_compare_enabled || (params.master_strength < 0.999f);
	gs_texture_t *orig_tex = dummy_black_tex_;
	if (need_orig) {
		gs_texrender_t *rt = orig_srgb_.acquire(GS_RGBA, frame_counter_);
		if (begin_pass(rt, width, height)) {
			set_tex(prep_p_.layer_bg, raw_bg);
			set_tex(prep_p_.layer_char, raw_ch);
			set_tex(prep_p_.layer_fg, raw_fg);
			set_vec4(prep_p_.cam_bg_m, cam_bg.m00, cam_bg.m01, cam_bg.m10, cam_bg.m11);
			set_vec2(prep_p_.cam_bg_t, cam_bg.tx, cam_bg.ty);
			set_vec4(prep_p_.cam_ch_m, cam_ch.m00, cam_ch.m01, cam_ch.m10, cam_ch.m11);
			set_vec2(prep_p_.cam_ch_t, cam_ch.tx, cam_ch.ty);
			set_vec4(prep_p_.cam_fg_m, cam_fg.m00, cam_fg.m01, cam_fg.m10, cam_fg.m11);
			set_vec2(prep_p_.cam_fg_t, cam_fg.tx, cam_fg.ty);
			end_pass(rt, eff_prep_, "CompositeOriginal", width, height);
			orig_tex = gs_texrender_get_texture(rt);
		}
	}

	// =========================================================================
	// OPTIONAL SUB-RES PASSES: 2-Stage Photographic Iris Aperture Blur (BG & FG) + 1/16 BG Env
	// =========================================================================
	auto run_iris_aperture_blur = [&](gs_texture_t *raw_src, ManagedRT &out_slot, float blur_px, float boost,
					  const CamPlane2D &cam, bool zero_oob, gs_texture_t *&out_tex,
					  bool &out_linear) {
		// Keep full-res below 2.2 px so transitioning blur from 0.0 -> 8.0 px has ZERO half-res sharpness pop!
		const uint32_t dof_div =
			(blur_px < 2.2f)
				? 1u
				: ((params.quality_tier < static_cast<int>(QualityTier::Cinema) || blur_px >= 6.0f) ? 2u
														    : 1u);
		const uint32_t dw = std::max(width / dof_div, 2u);
		const uint32_t dh = std::max(height / dof_div, 2u);

		// Stage 1: Fast 4-tap anti-aliasing pre-filter (eliminates anime 1px line dots before circular iris!)
		gs_texture_t *iris_in = raw_src;
		bool iris_in_srgb = true;
		if (blur_px >= 2.2f) {
			gs_texrender_t *pre_rt = dof_pre_.acquire(GS_RGBA16F, frame_counter_);
			if (begin_pass(pre_rt, dw, dh)) {
				set_tex(bokeh_p_.image, raw_src);
				set_vec2(bokeh_p_.texel_size, 1.0f / static_cast<float>(dw), 1.0f / static_cast<float>(dh));
				set_vec4(bokeh_p_.cam_m, cam.m00, cam.m01, cam.m10, cam.m11);
				set_vec2(bokeh_p_.cam_t, cam.tx, cam.ty);
				set_float(bokeh_p_.cam_zero_oob, zero_oob ? 1.0f : 0.0f);
				set_float(bokeh_p_.input_is_srgb, 1.0f);
				end_pass(pre_rt, eff_bokeh_, "IrisPreDown", dw, dh);
				iris_in = gs_texrender_get_texture(pre_rt);
				iris_in_srgb = false;
			}
		}

		// Stage 2: Concentric Circular Iris Aperture Disc (19-tap Lite / 37-tap Standard & Cinema)
		gs_texrender_t *rt = out_slot.acquire(GS_RGBA16F, frame_counter_);
		if (begin_pass(rt, dw, dh)) {
			set_tex(bokeh_p_.image, iris_in);
			set_vec2(bokeh_p_.texel_size, 1.0f / static_cast<float>(dw), 1.0f / static_cast<float>(dh));
			set_float(bokeh_p_.blur_radius, (blur_px * res_scale) / static_cast<float>(dof_div));
			set_float(bokeh_p_.bokeh_boost, boost);
			if (iris_in_srgb) {
				set_vec4(bokeh_p_.cam_m, cam.m00, cam.m01, cam.m10, cam.m11);
				set_vec2(bokeh_p_.cam_t, cam.tx, cam.ty);
				set_float(bokeh_p_.cam_zero_oob, zero_oob ? 1.0f : 0.0f);
			} else {
				set_vec4(bokeh_p_.cam_m, 1.0f, 0.0f, 0.0f, 1.0f);
				set_vec2(bokeh_p_.cam_t, 0.0f, 0.0f);
				set_float(bokeh_p_.cam_zero_oob, 0.0f);
			}
			set_float(bokeh_p_.input_is_srgb, iris_in_srgb ? 1.0f : 0.0f);
			end_pass(rt, eff_bokeh_, bokeh_tech, dw, dh);
			out_tex = gs_texrender_get_texture(rt);
			out_linear = true;
		}
		set_float(bokeh_p_.cam_zero_oob, 0.0f);
	};

	const float cam_bg_rack = (cam_on ? params.cam_dof_rack : 0.0f) + trans_fx.extra_dof_px;
	const float eff_bg_blur =
		std::clamp((params.depth_enabled ? params.bg_blur_radius : 0.0f) + cam_bg_rack, 0.0f, 36.0f);
	const float eff_fg_blur =
		std::clamp((params.depth_enabled ? params.fg_blur_radius : 0.0f) + trans_fx.extra_dof_px * 0.65f, 0.0f,
			   36.0f);

	gs_texture_t *bg_input_tex = raw_bg;
	bool bg_is_linear = false;
	if (eff_has_bg && !buckets.bg_blur_handled && eff_bg_blur > 0.05f && buckets.is_scene_mode &&
	    buckets.has_character) {
		run_iris_aperture_blur(raw_bg, bg_dof_, eff_bg_blur, params.bg_bokeh_boost, cam_bg, false,
				       bg_input_tex, bg_is_linear);
	}

	gs_texture_t *fg_input_tex = raw_fg;
	bool fg_is_linear = false;
	if (eff_has_fg && !buckets.fg_blur_handled && eff_fg_blur > 0.05f) {
		run_iris_aperture_blur(raw_fg, fg_dof_, eff_fg_blur, params.fg_bokeh_boost, cam_fg, true,
				       fg_input_tex, fg_is_linear);
	}

	// Ultra-compact 2-pass 1/8 -> 1/16 BG Env in 4B/px R10G10B10A2 (hardware bilinear makes 1/16 silky smooth!)
	const bool need_bg_env = eff_has_bg && buckets.has_character && params.integration_enabled &&
				 ((params.light_wrap_strength * integ_mix > 0.001f && params.light_wrap_bg_tint > 0.001f) ||
				  (params.rim_strength * integ_mix > 0.001f && params.rim_bg_modulate > 0.001f) ||
				  params.bg_color_match * integ_mix > 0.001f ||
				  params.color_trace_strength * integ_mix > 0.001f || params.black_lift > 0.0005f ||
				  params.shadow_tint_strength > 0.001f);

	gs_texture_t *bg_env_tex = dummy_black_tex_;
	if (need_bg_env) {
		gs_texture_t *src_env = bg_input_tex;
		bool src_is_srgb = !bg_is_linear;
		for (int i = 0; i < kEnvLevels; ++i) {
			uint32_t mw = mip_dim(width, i + 3); // 1/8 -> 1/16
			uint32_t mh = mip_dim(height, i + 3);
			gs_texrender_t *rt = bg_env_down_[i].acquire(GS_R10G10B10A2, frame_counter_);
			if (begin_pass(rt, mw, mh)) {
				set_tex(bokeh_p_.image, src_env);
				set_vec2(bokeh_p_.texel_size, 1.0f / static_cast<float>(mw), 1.0f / static_cast<float>(mh));
				set_float(bokeh_p_.kawase_offset, 1.35f);
				set_vec4(bokeh_p_.cam_m, cam_bg.m00, cam_bg.m01, cam_bg.m10, cam_bg.m11);
				set_vec2(bokeh_p_.cam_t, cam_bg.tx, cam_bg.ty);
				set_float(bokeh_p_.cam_zero_oob, 0.0f);
				set_float(bokeh_p_.input_is_srgb, src_is_srgb ? 1.0f : 0.0f);
				end_pass(rt, eff_bokeh_, "BgEnvDown", mw, mh);
				src_env = gs_texrender_get_texture(rt);
				src_is_srgb = false;
			}
		}
		bg_env_tex = src_env;
	}

	// =========================================================================
	// FULL-RES PASS 1 OF 2: SceneCompositeLit (Fuses Linear Prep + BG Lit + Char Integrate + Master Merge!)
	// =========================================================================
	const bool need_followspot = params.spot_enabled &&
				     (params.spot_outside_darkness > 0.001f || params.spot_intensity > 0.001f);

	const bool need_bg_lit = eff_has_bg &&
				 (need_followspot || std::abs(params.bg_exposure) > 0.001f ||
				  (sculpt && (params.bg_ambient_dim > 0.001f || params.key_pool_strength > 0.001f)) ||
				  (buckets.has_character && params.integration_enabled &&
				   params.cast_shadow_strength * integ_mix > 0.001f) ||
				  (params.depth_enabled && params.aerial_haze_strength * atmos_mix > 0.001f) ||
				  (params.light_fx_enabled && params.dust_back_strength * atmos_mix > 0.001f));

	const bool need_char_lit =
		buckets.has_character &&
		(need_followspot || std::abs(params.char_exposure) > 0.001f ||
		 (sculpt && (params.char_ambient_dim > 0.001f || params.char_dir_shade > 0.001f ||
			     params.key_pool_strength > 0.001f || (!eff_has_bg && params.bg_ambient_dim > 0.001f))) ||
		 (params.integration_enabled &&
		  (params.light_wrap_strength * integ_mix > 0.001f || params.rim_strength * integ_mix > 0.001f ||
		   params.color_trace_strength * integ_mix > 0.001f || params.edge_soften * integ_mix > 0.001f ||
		   params.black_lift > 0.0005f || params.shadow_tint_strength > 0.001f ||
		   (eff_has_bg && params.bg_color_match * integ_mix > 0.001f))));

	gs_texrender_t *merged_rt = merged_lin_.acquire(GS_RGBA16F, frame_counter_);
	if (begin_pass(merged_rt, width, height)) {
		const bool integ = params.integration_enabled;
		float eff_char_dim = sculpt
					     ? (eff_has_bg
							? params.char_ambient_dim
							: std::max(params.char_ambient_dim, params.bg_ambient_dim * 0.85f))
					     : 0.0f;

		set_tex(scene_p_.bg_tex, bg_input_tex);
		set_tex(scene_p_.char_tex, raw_ch);
		set_tex(scene_p_.fg_tex, fg_input_tex);
		set_tex(scene_p_.bg_env, bg_env_tex);

		set_vec2(scene_p_.texel_size, 1.0f / fw, 1.0f / fh);
		set_vec2(scene_p_.light_dir, light_dx, light_dy);
		set_vec3_color(scene_p_.light_color, params.light_color, true);
		set_vec3_color(scene_p_.shadow_color, params.shadow_color, true);

		set_float(scene_p_.has_bg_layer, eff_has_bg ? 1.0f : 0.0f);
		set_float(scene_p_.has_char_layer, buckets.has_character ? 1.0f : 0.0f);
		set_float(scene_p_.has_fg_layer, eff_has_fg ? 1.0f : 0.0f);
		set_float(scene_p_.has_bg_env, need_bg_env ? 1.0f : 0.0f);
		set_float(scene_p_.bg_is_linear, bg_is_linear ? 1.0f : 0.0f);
		set_float(scene_p_.fg_is_linear, fg_is_linear ? 1.0f : 0.0f);
		set_float(scene_p_.need_bg_lit, need_bg_lit ? 1.0f : 0.0f);
		set_float(scene_p_.need_char_lit, need_char_lit ? 1.0f : 0.0f);
		set_vec4(scene_p_.cam_bg_m, cam_bg.m00, cam_bg.m01, cam_bg.m10, cam_bg.m11);
		set_vec2(scene_p_.cam_bg_t, cam_bg.tx, cam_bg.ty);
		set_vec4(scene_p_.cam_ch_m, cam_ch.m00, cam_ch.m01, cam_ch.m10, cam_ch.m11);
		set_vec2(scene_p_.cam_ch_t, cam_ch.tx, cam_ch.ty);
		set_vec4(scene_p_.cam_fg_m, cam_fg.m00, cam_fg.m01, cam_fg.m10, cam_fg.m11);
		set_vec2(scene_p_.cam_fg_t, cam_fg.tx, cam_fg.ty);

		const float scaled_mosaic = (params.fx_mosaic > 0.5f) ? (params.fx_mosaic * res_scale) : 0.0f;
		set_float(scene_p_.mosaic_bg_px, (params.fx_mosaic_target == 2) ? scaled_mosaic : 0.0f);
		set_float(scene_p_.mosaic_char_px, (params.fx_mosaic_target == 1) ? scaled_mosaic : 0.0f);

		set_float(scene_p_.bg_exposure_ev, params.bg_exposure);
		set_float(scene_p_.char_exposure_ev, params.char_exposure);
		set_float(scene_p_.bg_ambient_dim, sculpt ? params.bg_ambient_dim : 0.0f);
		set_float(scene_p_.char_ambient_dim, eff_char_dim);
		set_float(scene_p_.char_dir_shade, sculpt ? params.char_dir_shade : 0.0f);
		set_float(scene_p_.key_pool_strength, sculpt ? params.key_pool_strength : 0.0f);
		set_float(scene_p_.key_pool_radius, params.key_pool_radius);
		set_vec2(scene_p_.key_pool_center, params.key_pool_x, params.key_pool_y);
		set_float(scene_p_.shadow_depth_tint, params.shadow_depth_tint);

		float sh_str = (buckets.has_character && integ) ? params.cast_shadow_strength * integ_mix : 0.0f;
		set_float(scene_p_.cast_shadow_strength, sh_str);
		set_float(scene_p_.cast_shadow_offset, params.cast_shadow_offset * res_scale);
		set_float(scene_p_.cast_shadow_blur, params.cast_shadow_blur * res_scale);
		set_float(scene_p_.aerial_haze_strength,
			  params.depth_enabled ? params.aerial_haze_strength * atmos_mix : 0.0f);
		set_float(scene_p_.aerial_haze_gradient, params.aerial_haze_gradient);
		set_vec3_color(scene_p_.aerial_haze_color, params.aerial_haze_color, true);
		set_float(scene_p_.dust_back_strength,
			  params.light_fx_enabled ? params.dust_back_strength * atmos_mix : 0.0f);
		set_float(scene_p_.dust_time, elapsed_time_sec * params.dust_speed);
		set_float(scene_p_.aspect_ratio, aspect);

		set_float(scene_p_.light_wrap_strength, integ ? params.light_wrap_strength * integ_mix : 0.0f);
		set_float(scene_p_.light_wrap_width, params.light_wrap_width * res_scale);
		set_float(scene_p_.light_wrap_bg_tint, params.light_wrap_bg_tint);
		set_float(scene_p_.rim_strength, integ ? params.rim_strength * integ_mix : 0.0f);
		set_float(scene_p_.rim_width, params.rim_width * res_scale);
		set_float(scene_p_.rim_softness, params.rim_softness);
		set_float(scene_p_.rim_opacity, integ ? params.rim_opacity : 0.0f);
		set_float(scene_p_.rim_bg_modulate, params.rim_bg_modulate);
		set_vec3_color(scene_p_.rim_color,
			       params.rim_use_master_light ? params.light_color : params.rim_color, true);
		set_float(scene_p_.color_trace_strength, integ ? params.color_trace_strength * integ_mix : 0.0f);
		set_float(scene_p_.edge_soften, integ ? params.edge_soften * integ_mix : 0.0f);
		set_float(scene_p_.black_lift, integ ? params.black_lift : 0.0f);
		set_float(scene_p_.shadow_tint_strength, integ ? params.shadow_tint_strength : 0.0f);
		set_float(scene_p_.bg_color_match, integ ? params.bg_color_match * integ_mix : 0.0f);

		set_float(scene_p_.followspot_enabled, need_followspot ? 1.0f : 0.0f);
		set_vec2(scene_p_.followspot_center, params.spot_x, params.spot_y);
		set_float(scene_p_.followspot_radius, params.spot_radius);
		set_float(scene_p_.followspot_softness, params.spot_softness);
		set_float(scene_p_.followspot_aspect, params.spot_aspect);
		set_float(scene_p_.followspot_darkness, params.spot_outside_darkness);
		set_float(scene_p_.followspot_intensity, params.spot_intensity);
		set_vec3_color(scene_p_.followspot_color, params.spot_color, true);

		end_pass(merged_rt, eff_scene_lit_, "SceneCompositeLit", width, height);
	}

	gs_texture_t *merged_tex = gs_texrender_get_texture(merged_rt);

	// =========================================================================
	// COMPACT SUB-RES PYRAMIDS: Bloom & 1/4-Res Diffusion (Only when active!)
	// =========================================================================
	const bool need_bloom = params.light_fx_enabled && atmos_mix > 0.001f &&
				(params.bloom_strength > 0.001f || params.halation_strength > 0.001f);
	const bool need_diff = params.light_fx_enabled && atmos_mix > 0.001f &&
			       (params.diffusion_strength > 0.001f || params.diffusion_softlight > 0.001f);
	const bool need_glow = need_bloom || need_diff;

	gs_texture_t *bloom_tight_tex = dummy_black_tex_;
	gs_texture_t *bloom_mid_tex = dummy_black_tex_;
	gs_texture_t *bloom_wide_tex = dummy_black_tex_;
	gs_texture_t *diff_out_tex = dummy_black_tex_;

	if (need_bloom) {
		const bool is_cinema = (params.quality_tier >= static_cast<int>(QualityTier::Cinema));
		const int active_bloom_levels = is_cinema ? kBloomLevels : 4; // 1/2..1/16 in Standard/Lite, +1/32 in Cinema
		const int up_stop = is_cinema ? 0 : 1; // Stop KawaseUp at 1/4 in Standard/Lite (saves heaviest 960x540 8-tap pass!)

		uint32_t w0 = mip_dim(width, 1);
		uint32_t h0 = mip_dim(height, 1);
		gs_texrender_t *rt0 = bloom_down_[0].acquire(GS_RGBA16F, frame_counter_);
		if (begin_pass(rt0, w0, h0)) {
			set_tex(kawase_p_.image, merged_tex);
			set_vec2(kawase_p_.texel_size, 1.0f / fw, 1.0f / fh);
			set_float(kawase_p_.bloom_threshold, params.bloom_threshold);
			set_float(kawase_p_.bloom_soft_knee, params.bloom_soft_knee);
			end_pass(rt0, eff_kawase_, "PrefilterBloom", w0, h0);
		}

		gs_texture_t *prev = gs_texrender_get_texture(rt0);
		for (int i = 1; i < active_bloom_levels; ++i) {
			uint32_t mw = mip_dim(width, i + 1);
			uint32_t mh = mip_dim(height, i + 1);
			gs_texrender_t *rti = bloom_down_[i].acquire(GS_RGBA16F, frame_counter_);
			if (begin_pass(rti, mw, mh)) {
				set_tex(kawase_p_.image, prev);
				set_vec2(kawase_p_.texel_size, 1.0f / static_cast<float>(mw), 1.0f / static_cast<float>(mh));
				set_float(kawase_p_.kawase_offset, params.bloom_radius);
				end_pass(rti, eff_kawase_, "KawaseDown", mw, mh);
				prev = gs_texrender_get_texture(rti);
			}
		}

		for (int i = active_bloom_levels - 2; i >= up_stop; --i) {
			uint32_t mw = mip_dim(width, i + 1);
			uint32_t mh = mip_dim(height, i + 1);
			gs_texrender_t *rti = bloom_up_[i].acquire(GS_RGBA16F, frame_counter_);
			if (begin_pass(rti, mw, mh)) {
				set_tex(kawase_p_.image, prev);
				set_vec2(kawase_p_.texel_size, 1.0f / static_cast<float>(mw), 1.0f / static_cast<float>(mh));
				set_float(kawase_p_.kawase_offset, params.bloom_radius);
				end_pass(rti, eff_kawase_, "KawaseUp", mw, mh);
				prev = gs_texrender_get_texture(rti);
			}
		}

		bloom_tight_tex = gs_texrender_get_texture(bloom_down_[0].rt);
		bloom_mid_tex = gs_texrender_get_texture(bloom_up_[up_stop].rt);
		int wide_idx = std::max(up_stop, active_bloom_levels - 2);
		bloom_wide_tex = gs_texrender_get_texture(bloom_up_[wide_idx].rt);
	}

	if (need_diff) {
		// Starts directly at 1/4 res in 4B/px R10G10B10A2 (8x less bandwidth than old 1/2 res RGBA16F!)
		const int active_diff_levels = (params.quality_tier == 0) ? 2 : kDiffLevels;
		uint32_t w0 = mip_dim(width, 2); // 1/4 res
		uint32_t h0 = mip_dim(height, 2);
		gs_texrender_t *rt0 = diff_down_[0].acquire(GS_R10G10B10A2, frame_counter_);
		if (begin_pass(rt0, w0, h0)) {
			set_tex(kawase_p_.image, merged_tex);
			set_vec2(kawase_p_.texel_size, 2.0f / fw, 2.0f / fh);
			end_pass(rt0, eff_kawase_, "PrefilterDiffusion", w0, h0);
		}

		gs_texture_t *prev = gs_texrender_get_texture(rt0);
		for (int i = 1; i < active_diff_levels; ++i) {
			uint32_t mw = mip_dim(width, i + 2);
			uint32_t mh = mip_dim(height, i + 2);
			gs_texrender_t *rti = diff_down_[i].acquire(GS_R10G10B10A2, frame_counter_);
			if (begin_pass(rti, mw, mh)) {
				set_tex(kawase_p_.image, prev);
				set_vec2(kawase_p_.texel_size, 1.0f / static_cast<float>(mw), 1.0f / static_cast<float>(mh));
				set_float(kawase_p_.kawase_offset, 1.25f);
				end_pass(rti, eff_kawase_, "KawaseDown", mw, mh);
				prev = gs_texrender_get_texture(rti);
			}
		}
		for (int i = active_diff_levels - 2; i >= 0; --i) {
			uint32_t mw = mip_dim(width, i + 2);
			uint32_t mh = mip_dim(height, i + 2);
			gs_texrender_t *rti = diff_up_[i].acquire(GS_R10G10B10A2, frame_counter_);
			if (begin_pass(rti, mw, mh)) {
				set_tex(kawase_p_.image, prev);
				set_vec2(kawase_p_.texel_size, 1.0f / static_cast<float>(mw), 1.0f / static_cast<float>(mh));
				set_float(kawase_p_.kawase_offset, 1.25f);
				end_pass(rti, eff_kawase_, "KawaseUp", mw, mh);
				prev = gs_texrender_get_texture(rti);
			}
		}
		diff_out_tex = gs_texrender_get_texture(diff_up_[0].rt);
	}

	// =========================================================================
	// FULL-RES PASS 2 OF 2: FinalUberGrade (Fuses Glow + Atmosphere + Stage Rig + Optics + Grade + LUT + UI!)
	// Only splits out PreWarpGlowAtmos when geometric UV warp (Fisheye/CRT/Glitch/Wave) is active!
	// =========================================================================
	const bool need_stage = params.stage_enabled &&
				(params.stage_beam_strength > 0.001f || params.stage_spotlight > 0.001f ||
				 params.stage_floor_glow > 0.001f);
	const bool need_spot_haze = params.spot_enabled && params.spot_beam_haze > 0.001f;
	const bool need_atmos = need_stage || need_spot_haze ||
				(params.light_fx_enabled && atmos_mix > 0.001f &&
				 (params.para_warm_strength > 0.001f || params.para_cool_strength > 0.001f ||
				  params.god_rays_strength > 0.001f || params.dust_front_strength > 0.001f));
	const float lfx_m = params.light_fx_enabled ? atmos_mix : 0.0f;

	const bool has_uv_warp = params.special_fx_enabled &&
				 (std::abs(params.fx_fisheye) > 0.001f || params.fx_crt_curvature > 0.001f ||
				  params.fx_glitch > 0.001f || params.fx_signal_wave > 0.001f);
	const bool fx_on = has_uv_warp || (params.special_fx_enabled &&
					   (params.fx_scanlines > 0.001f || params.fx_flicker > 0.001f));

	auto bind_glow_atmos_uniforms = [&]() {
		set_tex(lens_p_.char_tex, raw_ch);
		set_tex(lens_p_.bloom_tight_tex, bloom_tight_tex);
		set_tex(lens_p_.bloom_mid_tex, bloom_mid_tex);
		set_tex(lens_p_.bloom_wide_tex, bloom_wide_tex);
		set_tex(lens_p_.diffusion_tex, diff_out_tex);

		set_vec4(lens_p_.cam_ch_m, cam_ch.m00, cam_ch.m01, cam_ch.m10, cam_ch.m11);
		set_vec2(lens_p_.cam_ch_t, cam_ch.tx, cam_ch.ty);
		set_float(lens_p_.aspect_ratio, aspect);
		set_float(lens_p_.time_sec, elapsed_time_sec);

		set_float(lens_p_.need_glow, need_glow ? 1.0f : 0.0f);
		set_float(lens_p_.has_char_layer, buckets.has_character ? 1.0f : 0.0f);
		set_float(lens_p_.bloom_strength, params.bloom_strength * lfx_m);
		set_float(lens_p_.bloom_wide_veil, params.bloom_wide_veil);
		set_float(lens_p_.bloom_tint_strength, params.bloom_tint_strength);
		set_vec3_color(lens_p_.bloom_tint_color, params.bloom_tint_color, true);
		set_float(lens_p_.diffusion_strength, params.diffusion_strength * lfx_m);
		set_float(lens_p_.diffusion_softlight, params.diffusion_softlight * lfx_m);
		set_float(lens_p_.face_guard_strength, params.face_guard_strength);
		set_float(lens_p_.halation_strength, params.halation_strength * lfx_m);
		set_vec3_color(lens_p_.halation_color, params.halation_color, true);

		set_float(lens_p_.need_atmos, need_atmos ? 1.0f : 0.0f);
		set_vec2(lens_p_.light_dir, light_dx, light_dy);
		set_float(lens_p_.light_elevation, params.light_elevation);
		set_vec3_color(lens_p_.light_color, params.light_color, true);
		set_float(lens_p_.para_warm_strength, params.para_warm_strength * lfx_m);
		set_vec3_color(lens_p_.para_warm_color,
			       params.para_use_master_light ? params.light_color : params.para_warm_color, true);
		set_float(lens_p_.para_cool_strength, params.para_cool_strength * lfx_m);
		set_vec3_color(lens_p_.para_cool_color,
			       params.para_use_master_light ? params.shadow_color : params.para_cool_color, true);
		set_float(lens_p_.god_rays_strength, params.god_rays_strength * lfx_m);
		set_float(lens_p_.god_rays_spread, params.god_rays_spread);
		set_float(lens_p_.dust_front_strength, params.dust_front_strength * lfx_m);
		set_float(lens_p_.dust_time, elapsed_time_sec * params.dust_speed);
		set_vec2(lens_p_.spot_center, params.key_pool_x, params.key_pool_y);

		set_float(lens_p_.stage_enabled, need_stage ? 1.0f : 0.0f);
		set_float(lens_p_.stage_beam_strength, params.stage_beam_strength);
		set_float(lens_p_.stage_beam_count, params.stage_beam_count);
		set_float(lens_p_.stage_beam_width, params.stage_beam_width);
		set_float(lens_p_.stage_sweep_speed, params.stage_sweep_speed);
		set_float(lens_p_.stage_spotlight, params.stage_spotlight);
		set_float(lens_p_.stage_floor_glow, params.stage_floor_glow);
		set_float(lens_p_.stage_pulse, params.stage_pulse);
		set_vec3_color(lens_p_.stage_color_a, params.stage_color_a, true);
		set_vec3_color(lens_p_.stage_color_b, params.stage_color_b, true);

		set_float(lens_p_.followspot_haze, need_spot_haze ? params.spot_beam_haze : 0.0f);
		set_vec2(lens_p_.followspot_pos, params.spot_x, params.spot_y);
		set_float(lens_p_.followspot_rad, params.spot_radius);
		set_float(lens_p_.followspot_asp, params.spot_aspect);
		set_vec3_color(lens_p_.followspot_col, params.spot_color, true);
	};

	gs_texture_t *final_in_tex = merged_tex;
	if (has_uv_warp && (need_glow || need_atmos)) {
		gs_texrender_t *pw_rt = pre_warp_.acquire(GS_RGBA16F, frame_counter_);
		if (begin_pass(pw_rt, width, height)) {
			set_tex(lens_p_.image, merged_tex);
			bind_glow_atmos_uniforms();
			end_pass(pw_rt, eff_lens_, "PreWarpGlowAtmos", width, height);
			final_in_tex = gs_texrender_get_texture(pw_rt);
		}
	}

	gs_blend_state_pop();

	set_tex(lens_p_.image, final_in_tex);
	if (!has_uv_warp) {
		bind_glow_atmos_uniforms();
	}
	set_tex(lens_p_.orig_srgb, orig_tex);
	set_tex(lens_p_.bg_bypass_srgb, raw_bg_bypass);
	set_tex(lens_p_.ui_srgb, raw_ui);
	set_tex(lens_p_.lut_tex, lut_.valid() ? lut_.texture() : dummy_black_tex_);

	set_vec2(lens_p_.texel_size, 1.0f / fw, 1.0f / fh);
	set_float(lens_p_.aspect_ratio, aspect);
	set_float(lens_p_.time_sec, elapsed_time_sec);
	set_vec3_color(lens_p_.light_color, params.light_color, true);

	// Cinema 2.5D camera & preset transition FX (velocity motion blur, radial zoom blur, light leak, velvet dip, CA boost)
	const float single_layer_rack_blur =
		(!eff_has_bg && trans_fx.extra_dof_px > 0.05f) ? std::min(0.45f, trans_fx.extra_dof_px * 0.028f) : 0.0f;
	set_vec2(lens_p_.trans_motion_vec, trans_fx.motion_vx, trans_fx.motion_vy);
	set_float(lens_p_.trans_zoom_blur, std::clamp(trans_fx.zoom_blur + single_layer_rack_blur, 0.0f, 1.0f));
	set_float(lens_p_.trans_flash, std::clamp(trans_fx.flash, 0.0f, 1.6f));
	set_float(lens_p_.trans_dip, std::clamp(trans_fx.dip, 0.0f, 1.0f));
	set_float(lens_p_.trans_ca_boost, std::clamp(trans_fx.ca_boost, 0.0f, 1.6f));

	set_float(lens_p_.ca_strength, params.lens_enabled ? params.chromatic_aberration : 0.0f);
	set_float(lens_p_.ca_center_guard, params.ca_center_guard);
	set_float(lens_p_.vignette_strength, params.lens_enabled ? params.vignette_strength : 0.0f);
	set_float(lens_p_.vignette_softness, params.vignette_softness);
	set_vec3_color(lens_p_.vignette_color, params.vignette_color, true);
	set_float(lens_p_.grain_strength, params.lens_enabled ? params.grain_strength : 0.0f);
	set_float(lens_p_.grain_size, params.grain_size);
	set_float(lens_p_.sharpen_strength, std::clamp(params.sharpen_strength, 0.0f, 1.50f));

	set_float(lens_p_.exposure_ev, params.color_enabled ? params.exposure : 0.0f);
	set_float(lens_p_.contrast, params.color_enabled ? params.contrast : 1.0f);
	set_float(lens_p_.toe_crush, params.color_enabled ? params.toe_crush : 0.0f);
	set_float(lens_p_.saturation, params.color_enabled ? params.saturation : 1.0f);
	set_float(lens_p_.temperature, params.color_enabled ? params.temperature : 0.0f);
	set_float(lens_p_.tint, params.color_enabled ? params.tint : 0.0f);
	set_float(lens_p_.filmic_rolloff, params.color_enabled ? params.filmic_rolloff : 0.0f);
	set_vec3_color(lens_p_.shadow_color, params.shadow_color, true);
	set_float(lens_p_.shadow_depth_tint, params.color_enabled ? params.shadow_depth_tint : 0.0f);
	set_float(lens_p_.highlight_tint_strength, params.color_enabled ? params.highlight_tint_strength : 0.0f);
	set_vec3_color(lens_p_.highlight_tint_color, params.highlight_tint_color, true);

	if (params.color_enabled) {
		set_vec3(lens_p_.lift_rgb, params.lift.r, params.lift.g, params.lift.b);
		set_vec3(lens_p_.gamma_rgb, params.gamma.r, params.gamma.g, params.gamma.b);
		set_vec3(lens_p_.gain_rgb, params.gain.r, params.gain.g, params.gain.b);
	} else {
		set_vec3(lens_p_.lift_rgb, 0.0f, 0.0f, 0.0f);
		set_vec3(lens_p_.gamma_rgb, 0.0f, 0.0f, 0.0f);
		set_vec3(lens_p_.gain_rgb, 1.0f, 1.0f, 1.0f);
	}

	bool use_lut = params.color_enabled && params.lut_strength > 0.001f && lut_.valid();
	set_float(lens_p_.lut_strength, use_lut ? params.lut_strength : 0.0f);
	set_float(lens_p_.lut_size, use_lut ? static_cast<float>(lut_.lut_size()) : 0.0f);

	set_float(lens_p_.master_strength, params.master_strength);
	set_float(lens_p_.need_orig, need_orig ? 1.0f : 0.0f);
	set_float(lens_p_.has_bg_bypass, buckets.has_bg_bypass ? 1.0f : 0.0f);
	set_float(lens_p_.has_ui_layer, buckets.has_ui ? 1.0f : 0.0f);
	set_float(lens_p_.ab_enabled, params.ab_compare_enabled ? 1.0f : 0.0f);
	set_float(lens_p_.ab_split_pos, params.ab_split_pos);

	set_float(lens_p_.fx_enabled, fx_on ? 1.0f : 0.0f);
	set_float(lens_p_.fx_fisheye, params.fx_fisheye);
	set_float(lens_p_.fx_crt_curvature, params.fx_crt_curvature);
	set_float(lens_p_.fx_scanlines, params.fx_scanlines);
	set_float(lens_p_.fx_glitch, params.fx_glitch);
	set_float(lens_p_.fx_signal_wave, params.fx_signal_wave);
	set_float(lens_p_.fx_flicker, params.fx_flicker);
	const float full_mosaic_px =
		(params.fx_mosaic > 0.5f && params.fx_mosaic_target == 0) ? (params.fx_mosaic * res_scale) : 0.0f;
	set_float(lens_p_.fx_mosaic_px, full_mosaic_px);

	gs_enable_depth_test(false);
	gs_set_cull_mode(GS_NEITHER);
	const char *final_tech = has_uv_warp ? "LensAndGrade" : "FinalUberGrade";
	while (gs_effect_loop(eff_lens_, final_tech)) {
		gs_draw_sprite(nullptr, 0, width, height);
	}

	if ((frame_counter_ % 60) == 0) {
		reclaim_idle_buffers();
	}

	auto t1 = std::chrono::steady_clock::now();
	return std::chrono::duration<float, std::milli>(t1 - t0).count();
}

namespace {

constexpr uint32_t kProbeW = 32;
constexpr uint32_t kProbeH = 18;

struct ProbeSample {
	float r = 0.0f;
	float g = 0.0f;
	float b = 0.0f;
	float a = 0.0f;
	float luma = 0.0f;
	float u = 0.5f;
	float v = 0.5f;
};

Color3 boost_chroma_srgb(const Color3 &c, float sat_boost, float min_v, float max_v)
{
	float l = 0.299f * c.r + 0.587f * c.g + 0.114f * c.b;
	Color3 out{
		std::clamp(l + (c.r - l) * sat_boost, 0.0f, 1.0f),
		std::clamp(l + (c.g - l) * sat_boost, 0.0f, 1.0f),
		std::clamp(l + (c.b - l) * sat_boost, 0.0f, 1.0f),
	};
	float pk = std::max({out.r, out.g, out.b, 1e-4f});
	if (pk < min_v) {
		float s = min_v / pk;
		out.r = std::clamp(out.r * s, 0.0f, 1.0f);
		out.g = std::clamp(out.g * s, 0.0f, 1.0f);
		out.b = std::clamp(out.b * s, 0.0f, 1.0f);
	} else if (pk > max_v) {
		float s = max_v / pk;
		out.r *= s;
		out.g *= s;
		out.b *= s;
	}
	return out;
}

bool readback_tiny_texture(gs_texture_t *src_tex, gs_texrender_t *probe_rt, gs_stagesurf_t *&probe_stage,
			   std::vector<ProbeSample> &out_samples)
{
	out_samples.clear();
	if (!src_tex || !probe_rt)
		return false;

	if (!probe_stage)
		probe_stage = gs_stagesurface_create(kProbeW, kProbeH, GS_RGBA);
	if (!probe_stage)
		return false;

	gs_effect_t *def_eff = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_eparam_t *img_param = def_eff ? gs_effect_get_param_by_name(def_eff, "image") : nullptr;
	if (!def_eff || !img_param)
		return false;

	gs_texrender_reset(probe_rt);
	if (!gs_texrender_begin(probe_rt, kProbeW, kProbeH))
		return false;

	struct vec4 zero;
	vec4_zero(&zero);
	gs_clear(GS_CLEAR_COLOR, &zero, 0.0f, 0);
	gs_ortho(0.0f, static_cast<float>(kProbeW), 0.0f, static_cast<float>(kProbeH), -100.0f, 100.0f);

	gs_blend_state_push();
	gs_enable_blending(false);
	gs_enable_depth_test(false);
	gs_set_cull_mode(GS_NEITHER);
	while (gs_effect_loop(def_eff, "Draw")) {
		gs_effect_set_texture(img_param, src_tex);
		gs_draw_sprite(src_tex, 0, kProbeW, kProbeH);
	}
	gs_blend_state_pop();
	gs_texrender_end(probe_rt);

	gs_texture_t *tiny_tex = gs_texrender_get_texture(probe_rt);
	if (!tiny_tex)
		return false;

	gs_stage_texture(probe_stage, tiny_tex);

	uint8_t *data = nullptr;
	uint32_t linesize = 0;
	if (!gs_stagesurface_map(probe_stage, &data, &linesize) || !data)
		return false;

	out_samples.reserve(kProbeW * kProbeH);
	for (uint32_t y = 0; y < kProbeH; ++y) {
		const uint8_t *row = data + y * linesize;
		for (uint32_t x = 0; x < kProbeW; ++x) {
			const uint8_t *px = row + x * 4;
			float r = px[0] / 255.0f;
			float g = px[1] / 255.0f;
			float b = px[2] / 255.0f;
			float a = px[3] / 255.0f;
			float pk = std::max({r, g, b});
			if (a <= 1e-4f && pk > 1e-3f)
				a = 1.0f;
			if (a > 0.05f) {
				r = std::clamp(r / a, 0.0f, 1.0f);
				g = std::clamp(g / a, 0.0f, 1.0f);
				b = std::clamp(b / a, 0.0f, 1.0f);
			}
			float lum = 0.299f * r + 0.587f * g + 0.114f * b;
			out_samples.push_back(
				{r, g, b, a, lum, (x + 0.5f) / static_cast<float>(kProbeW), (y + 0.5f) / static_cast<float>(kProbeH)});
		}
	}

	gs_stagesurface_unmap(probe_stage);
	return !out_samples.empty();
}

} // namespace

bool RenderGraph::analyze_scene_for_auto_adapt(const SceneBucketTextures &buckets, const FxParams &base_params,
					       FxParams &out_adapted, std::string &out_summary)
{
	std::vector<ProbeSample> bg_samples;
	std::vector<ProbeSample> ch_samples;

	gs_texture_t *bg_src = (buckets.has_bg && buckets.bg)
				       ? buckets.bg
				       : ((buckets.has_character && buckets.character) ? buckets.character : nullptr);
	gs_texrender_t *prt = probe_rt_.acquire(GS_RGBA, frame_counter_);
	probe_last_frame_ = frame_counter_;
	if (!bg_src || !readback_tiny_texture(bg_src, prt, probe_stage_, bg_samples))
		return false;

	bool has_distinct_char = buckets.has_bg && buckets.has_character && buckets.character;
	if (has_distinct_char) {
		readback_tiny_texture(buckets.character, prt, probe_stage_, ch_samples);
	}

	std::vector<const ProbeSample *> bg_valid;
	bg_valid.reserve(bg_samples.size());
	for (const auto &s : bg_samples) {
		if (s.a > 0.15f)
			bg_valid.push_back(&s);
	}
	if (bg_valid.empty()) {
		for (const auto &s : bg_samples)
			bg_valid.push_back(&s);
	}

	std::sort(bg_valid.begin(), bg_valid.end(),
		  [](const ProbeSample *a, const ProbeSample *b) { return a->luma < b->luma; });

	const size_t n_bg = bg_valid.size();
	float bg_luma_sum = 0.0f;
	for (const auto *s : bg_valid)
		bg_luma_sum += s->luma;
	const float bg_luma = bg_luma_sum / std::max<float>(static_cast<float>(n_bg), 1.0f);

	// Bottom 30% pixels -> deep, rich, non-muddy cinema shadow hue (capped dark so shadows never turn gray!)
	size_t dark_end = std::max<size_t>(1, n_bg * 30 / 100);
	float sr = 0.0f, sg = 0.0f, sb = 0.0f;
	for (size_t i = 0; i < dark_end; ++i) {
		sr += bg_valid[i]->r;
		sg += bg_valid[i]->g;
		sb += bg_valid[i]->b;
	}
	Color3 raw_shadow{sr / dark_end, sg / dark_end, sb / dark_end};
	Color3 shadow_col = boost_chroma_srgb(raw_shadow, 1.45f, 0.06f, 0.18f);

	// Top 20% brightest pixels -> natural key light color + 2D brightness centroid
	size_t hi_start = (n_bg * 80) / 100;
	if (hi_start >= n_bg)
		hi_start = n_bg - 1;
	float hr = 0.0f, hg = 0.0f, hb = 0.0f;
	float cx = 0.0f, cy = 0.0f, wsum = 0.0f;
	for (size_t i = hi_start; i < n_bg; ++i) {
		float w = std::max(bg_valid[i]->luma, 0.05f);
		hr += bg_valid[i]->r * w;
		hg += bg_valid[i]->g * w;
		hb += bg_valid[i]->b * w;
		cx += bg_valid[i]->u * w;
		cy += bg_valid[i]->v * w;
		wsum += w;
	}
	Color3 raw_light{hr / std::max(wsum, 1e-4f), hg / std::max(wsum, 1e-4f), hb / std::max(wsum, 1e-4f)};
	Color3 light_col = boost_chroma_srgb(raw_light, 1.28f, 0.86f, 1.0f);

	float dx = (cx / std::max(wsum, 1e-4f)) - 0.5f;
	float dy = 0.5f - (cy / std::max(wsum, 1e-4f));
	float dir_mag = std::hypot(dx, dy);
	float light_angle = 58.0f;
	if (dir_mag > 0.045f) {
		light_angle = std::atan2(dy, dx) * (180.0f / kPi);
		if (light_angle < 0.0f)
			light_angle += 360.0f;
	}

	float char_luma = bg_luma;
	float char_p90 = bg_luma;
	float char_cx = 0.50f;
	float char_cy = 0.45f;
	if (has_distinct_char && !ch_samples.empty()) {
		std::vector<const ProbeSample *> ch_valid;
		float ux = 0.0f, uy = 0.0f, cw = 0.0f;
		for (const auto &s : ch_samples) {
			if (s.a > 0.35f) {
				ch_valid.push_back(&s);
				ux += s.u * s.a;
				uy += s.v * s.a;
				cw += s.a;
			}
		}
		if (!ch_valid.empty()) {
			std::sort(ch_valid.begin(), ch_valid.end(),
				  [](const ProbeSample *a, const ProbeSample *b) { return a->luma < b->luma; });
			float sum = 0.0f;
			for (const auto *s : ch_valid)
				sum += s->luma;
			char_luma = sum / static_cast<float>(ch_valid.size());
			char_p90 = ch_valid[(ch_valid.size() * 90) / 100]->luma;
			char_cx = std::clamp(ux / std::max(cw, 1e-4f), 0.18f, 0.82f);
			char_cy = std::clamp((uy / std::max(cw, 1e-4f)) - 0.07f, 0.22f, 0.72f);
		}
	}

	// --- Punchy, Grounded, Zero-Gray Cinema Anime Integration Parameters ---
	FxParams p = make_neutral_reset_params();
	p.character_sources = base_params.character_sources;
	p.ui_bypass_sources = base_params.ui_bypass_sources;
	p.blur_bypass_sources = base_params.blur_bypass_sources;
	p.mosaic_sources = base_params.mosaic_sources;
	p.layer_blur_overrides = base_params.layer_blur_overrides;
	p.layer_exposure_overrides = base_params.layer_exposure_overrides;
	p.layer_mosaic_overrides = base_params.layer_mosaic_overrides;
	p.quality_tier = base_params.quality_tier;
	p.morph_duration = base_params.morph_duration;
	p.ab_compare_enabled = base_params.ab_compare_enabled;
	p.ab_split_pos = base_params.ab_split_pos;
	p.active_preset_id.clear();

	// Preserve user's 2.5D cinema camera framing & transition settings
	p.cam_enabled = base_params.cam_enabled;
	p.cam_pan_x = base_params.cam_pan_x;
	p.cam_pan_y = base_params.cam_pan_y;
	p.cam_zoom = base_params.cam_zoom;
	p.cam_roll_deg = base_params.cam_roll_deg;
	p.cam_parallax = base_params.cam_parallax;
	p.cam_dof_rack = base_params.cam_dof_rack;
	p.cam_handheld = base_params.cam_handheld;
	p.cam_motion_mode = base_params.cam_motion_mode;
	p.cam_motion_speed = base_params.cam_motion_speed;
	p.cam_motion_amp = base_params.cam_motion_amp;
	p.cam_transition_style = base_params.cam_transition_style;
	p.cam_transition_dur = base_params.cam_transition_dur;
	p.cam_sync_preset_transition = base_params.cam_sync_preset_transition;
	p.active_camera_shot_id = base_params.active_camera_shot_id;
	p.cam_beat_enabled = base_params.cam_beat_enabled;
	p.cam_beat_audio_source = base_params.cam_beat_audio_source;
	p.cam_beat_group_size = base_params.cam_beat_group_size;
	p.cam_beat_switch_groups = base_params.cam_beat_switch_groups;
	p.cam_beat_sensitivity = base_params.cam_beat_sensitivity;
	p.cam_beat_order = base_params.cam_beat_order;

	p.master_strength = 1.0f;
	p.light_angle_deg = std::round(light_angle);
	p.light_elevation = std::clamp(0.58f + dir_mag * 0.65f, 0.55f, 0.82f);
	p.light_color = light_col;
	p.shadow_color = shadow_col;

	const float bg_darkness = std::clamp((0.55f - bg_luma) / 0.42f, 0.0f, 1.0f);
	const float white_hair_factor = std::clamp((char_p90 - 0.68f) / 0.26f, 0.0f, 1.0f);

	// Grounded exposure (deeper & crisper, zero overexposed or milky look!)
	float target_char_ev = -0.22f;
	if (has_distinct_char) {
		float luma_gap = char_luma - bg_luma;
		target_char_ev = -0.22f - bg_darkness * 0.32f - std::max(luma_gap, 0.0f) * 0.65f -
				 white_hair_factor * 0.14f;
		target_char_ev = std::clamp(target_char_ev, -0.92f, -0.12f);
	} else {
		target_char_ev = -0.20f - bg_darkness * 0.15f;
	}
	float target_bg_ev = std::clamp(-0.24f - (bg_luma > 0.48f ? (bg_luma - 0.48f) * 0.85f : bg_darkness * 0.24f),
					-0.78f, -0.16f);

	p.char_exposure = std::round(target_char_ev * 100.0f) / 100.0f;
	p.bg_exposure = std::round(target_bg_ev * 100.0f) / 100.0f;
	p.integration_mix = 1.0f;
	p.atmosphere_mix = 0.82f;

	// Module 1: Crisp Chiaroscuro Sculpture
	p.sculpture_enabled = true;
	p.bg_ambient_dim = 0.36f + bg_darkness * 0.24f;
	p.char_ambient_dim = 0.22f + bg_darkness * 0.18f;
	p.char_dir_shade = 0.34f + bg_darkness * 0.18f;
	p.key_pool_strength = 0.46f + bg_darkness * 0.16f;
	p.key_pool_radius = 0.50f;
	p.key_pool_x = char_cx;
	p.key_pool_y = char_cy;
	p.shadow_depth_tint = 0.52f + bg_darkness * 0.18f;

	// Module 2: Clean Depth Separation (minimal haze so darks stay crystal-clear!)
	p.depth_enabled = true;
	p.bg_blur_radius = has_distinct_char ? (base_params.layer_blur_overrides.empty() ? 5.5f : 0.0f) : 0.0f;
	p.bg_bokeh_boost = 0.78f;
	p.fg_blur_radius = has_distinct_char ? 4.0f : 0.0f;
	p.fg_bokeh_boost = 0.55f;
	p.aerial_haze_strength = 0.03f;
	p.aerial_haze_gradient = 0.65f;
	p.aerial_haze_color = boost_chroma_srgb(light_col, 0.90f, 0.55f, 0.85f);

	// Module 3: Character Integration (ZERO black_lift so blacks stay rich, never dusty/gray!)
	p.integration_enabled = true;
	p.light_wrap_strength = 0.42f + (1.0f - bg_darkness) * 0.18f;
	p.light_wrap_width = 16.0f;
	p.light_wrap_bg_tint = 0.85f;
	p.rim_strength = 0.62f + bg_darkness * 0.26f - white_hair_factor * 0.14f;
	p.rim_width = 6.0f;
	p.rim_softness = 0.50f;
	p.rim_bg_modulate = 0.62f;
	p.rim_color = light_col;
	p.rim_use_master_light = true;
	p.color_trace_strength = 0.26f;
	p.edge_soften = 0.18f;
	p.black_lift = 0.0f;
	p.shadow_tint_strength = 0.12f;
	p.bg_color_match = 0.28f + bg_darkness * 0.10f;
	p.cast_shadow_strength = 0.28f + (1.0f - bg_darkness) * 0.10f;
	p.cast_shadow_offset = 16.0f;
	p.cast_shadow_blur = 14.0f;

	// Module 4: Tight Specular Glow & Deep Soft-Light Contrast (eliminates milky wash!)
	p.light_fx_enabled = true;
	p.bloom_strength = 0.26f + bg_darkness * 0.10f - white_hair_factor * 0.06f;
	p.bloom_threshold = 0.84f + white_hair_factor * 0.08f;
	p.bloom_soft_knee = 0.40f;
	p.bloom_radius = 1.15f;
	p.bloom_wide_veil = 0.20f;
	p.bloom_tint_strength = 0.45f;
	p.bloom_tint_color = light_col;
	p.diffusion_strength = 0.04f;
	p.diffusion_softlight = 0.24f;
	p.face_guard_strength = 0.82f + white_hair_factor * 0.10f;
	p.halation_strength = 0.12f;
	p.halation_color = boost_chroma_srgb(light_col, 1.35f, 0.72f, 1.0f);
	p.para_warm_strength = 0.10f;
	p.para_warm_color = light_col;
	p.para_cool_strength = 0.20f + bg_darkness * 0.10f;
	p.para_cool_color = shadow_col;
	p.para_use_master_light = true;
	p.god_rays_strength = 0.0f;
	p.dust_back_strength = 0.08f;
	p.dust_front_strength = 0.05f;

	// Module 5 & 6: Rich Cinema Contrast, Deep Toe Crush & Lowered Overall Exposure (通透不发灰!)
	p.lens_enabled = true;
	p.chromatic_aberration = 0.12f;
	p.ca_center_guard = 0.45f;
	p.vignette_strength = 0.34f + bg_darkness * 0.14f;
	p.vignette_softness = 0.56f;
	p.vignette_color = boost_chroma_srgb(shadow_col, 1.10f, 0.03f, 0.10f);
	p.grain_strength = 0.020f;
	p.grain_size = 1.0f;

	p.color_enabled = true;
	p.exposure = std::round((-0.28f - bg_darkness * 0.08f) * 100.0f) / 100.0f;
	p.contrast = std::round((1.32f + bg_darkness * 0.08f) * 100.0f) / 100.0f;
	p.toe_crush = std::round((0.50f + bg_darkness * 0.12f) * 100.0f) / 100.0f;
	p.saturation = 1.14f;
	p.temperature = std::clamp((light_col.r - light_col.b) * 0.24f, -0.16f, 0.16f);
	p.tint = 0.0f;
	p.filmic_rolloff = 0.88f;
	p.highlight_tint_strength = 0.10f;
	p.highlight_tint_color = light_col;

	out_adapted = p;

	char buf[256];
	if (has_distinct_char) {
		std::snprintf(buf, sizeof(buf),
			      L("已智能适配：主光 %.0f° · 整体 %+.2f EV · 电影对比 %.2f · 压黑去灰 %.0f%%（可撤销）",
				"Auto-Matched: Key %.0f° · Exp %+.2f EV · Contrast %.2f · Black Crush %.0f%% (Undoable)"),
			      p.light_angle_deg, p.exposure, p.contrast, p.toe_crush * 100.0f);
	} else {
		std::snprintf(buf, sizeof(buf),
			      L("已智能适配：主光 %.0f° · 整体 %+.2f EV · 电影对比 %.2f（建议绑定角色源更精准）",
				"Auto-Matched: Key %.0f° · Exp %+.2f EV · Contrast %.2f (Bind character layer for best accuracy)"),
			      p.light_angle_deg, p.exposure, p.contrast);
	}
	out_summary = buf;
	return true;
}

} // namespace ovfx
