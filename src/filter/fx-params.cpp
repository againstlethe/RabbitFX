/*
 * RabbitFX - Native Anime Photography Scene Filter for OBS Studio
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "fx-params.hpp"

#include <sstream>

namespace ovfx {

namespace {

float lerpf(float a, float b, float t)
{
	return a + (b - a) * t;
}

float lerp_angle_deg(float a, float b, float t)
{
	float diff = std::fmod(b - a + 540.0f, 360.0f) - 180.0f;
	float res = std::fmod(a + diff * t, 360.0f);
	return res < 0.0f ? res + 360.0f : res;
}

float angle_diff_abs_deg(float a, float b)
{
	return std::abs(std::fmod(b - a + 540.0f, 360.0f) - 180.0f);
}

Color3 lerp_color(const Color3 &a, const Color3 &b, float t)
{
	return {lerpf(a.r, b.r, t), lerpf(a.g, b.g, t), lerpf(a.b, b.b, t)};
}

float srgb_to_lin_ch(float v)
{
	v = std::clamp(v, 0.0f, 1.0f);
	return (v <= 0.04045f) ? (v / 12.92f) : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

float lin_to_srgb_ch(float v)
{
	v = std::max(v, 0.0f);
	float s = (v <= 0.0031308f) ? (v * 12.92f) : (1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f);
	return std::clamp(s, 0.0f, 1.0f);
}

Color3 lerp_color_linear(const Color3 &a, const Color3 &b, float t)
{
	return {
		lin_to_srgb_ch(lerpf(srgb_to_lin_ch(a.r), srgb_to_lin_ch(b.r), t)),
		lin_to_srgb_ch(lerpf(srgb_to_lin_ch(a.g), srgb_to_lin_ch(b.g), t)),
		lin_to_srgb_ch(lerpf(srgb_to_lin_ch(a.b), srgb_to_lin_ch(b.b), t)),
	};
}

float lerp_geom_active(float va, bool on_a, float vb, bool on_b, float s)
{
	if (!on_a && on_b)
		return vb;
	if (on_a && !on_b)
		return va;
	return lerpf(va, vb, s);
}

Color3 lerp_color_active(const Color3 &ca, bool on_a, const Color3 &cb, bool on_b, float s)
{
	if (!on_a && on_b)
		return cb;
	if (on_a && !on_b)
		return ca;
	return lerp_color_linear(ca, cb, s);
}

std::string lerp_override_map_str(const std::string &raw_a, const std::string &raw_b, float s, int kind)
{
	if (raw_a == raw_b)
		return raw_b;
	auto ma = (kind == 1) ? parse_layer_exposure_map(raw_a)
			      : ((kind == 2) ? parse_layer_mosaic_map(raw_a) : parse_layer_blur_map(raw_a));
	auto mb = (kind == 1) ? parse_layer_exposure_map(raw_b)
			      : ((kind == 2) ? parse_layer_mosaic_map(raw_b) : parse_layer_blur_map(raw_b));
	std::unordered_map<std::string, float> out;
	out.reserve(ma.size() + mb.size());
	for (const auto &kv : ma) {
		auto it = mb.find(kv.first);
		float vb = (it != mb.end()) ? it->second : 0.0f;
		out[kv.first] = lerpf(kv.second, vb, s);
	}
	for (const auto &kv : mb) {
		if (ma.find(kv.first) == ma.end()) {
			out[kv.first] = lerpf(0.0f, kv.second, s);
		}
	}
	return (kind == 1) ? serialize_layer_exposure_map(out)
			   : ((kind == 2) ? serialize_layer_mosaic_map(out) : serialize_layer_blur_map(out));
}

Color3 read_color(obs_data_t *s, const char *key, const Color3 &def)
{
	if (!obs_data_has_user_value(s, key) && !obs_data_has_default_value(s, key))
		return def;
	return Color3::from_obs_color(static_cast<uint32_t>(obs_data_get_int(s, key)));
}

void write_color(obs_data_t *s, const char *key, const Color3 &c)
{
	obs_data_set_int(s, key, static_cast<long long>(c.to_obs_color()));
}

void set_default_color(obs_data_t *s, const char *key, const Color3 &c)
{
	obs_data_set_default_int(s, key, static_cast<long long>(c.to_obs_color()));
}

void read_vec3_channels(obs_data_t *s, const char *prefix, Color3 &out, const Color3 &def)
{
	std::string kr = std::string(prefix) + "_r";
	std::string kg = std::string(prefix) + "_g";
	std::string kb = std::string(prefix) + "_b";
	out.r = static_cast<float>(obs_data_get_double(s, kr.c_str()));
	out.g = static_cast<float>(obs_data_get_double(s, kg.c_str()));
	out.b = static_cast<float>(obs_data_get_double(s, kb.c_str()));
	if (!obs_data_has_user_value(s, kr.c_str()) && !obs_data_has_default_value(s, kr.c_str()))
		out = def;
}

void write_vec3_channels(obs_data_t *s, const char *prefix, const Color3 &v)
{
	obs_data_set_double(s, (std::string(prefix) + "_r").c_str(), v.r);
	obs_data_set_double(s, (std::string(prefix) + "_g").c_str(), v.g);
	obs_data_set_double(s, (std::string(prefix) + "_b").c_str(), v.b);
}

void set_default_vec3_channels(obs_data_t *s, const char *prefix, const Color3 &v)
{
	obs_data_set_default_double(s, (std::string(prefix) + "_r").c_str(), v.r);
	obs_data_set_default_double(s, (std::string(prefix) + "_g").c_str(), v.g);
	obs_data_set_default_double(s, (std::string(prefix) + "_b").c_str(), v.b);
}

} // namespace

void set_obs_defaults(obs_data_t *s)
{
	FxParams d{};

	obs_data_set_default_string(s, "character_sources", d.character_sources.c_str());
	obs_data_set_default_string(s, "ui_bypass_sources", d.ui_bypass_sources.c_str());
	obs_data_set_default_string(s, "blur_bypass_sources", d.blur_bypass_sources.c_str());
	obs_data_set_default_string(s, "mosaic_sources", d.mosaic_sources.c_str());
	obs_data_set_default_string(s, "layer_blur_overrides", d.layer_blur_overrides.c_str());
	obs_data_set_default_string(s, "layer_exposure_overrides", d.layer_exposure_overrides.c_str());
	obs_data_set_default_string(s, "layer_mosaic_overrides", d.layer_mosaic_overrides.c_str());
	obs_data_set_default_double(s, "master_strength", d.master_strength);
	obs_data_set_default_int(s, "quality_tier", d.quality_tier);
	obs_data_set_default_bool(s, "ab_compare_enabled", d.ab_compare_enabled);
	obs_data_set_default_double(s, "ab_split_pos", d.ab_split_pos);
	obs_data_set_default_string(s, "active_preset_id", d.active_preset_id.c_str());
	obs_data_set_default_double(s, "morph_duration", d.morph_duration);

	obs_data_set_default_double(s, "char_exposure", d.char_exposure);
	obs_data_set_default_double(s, "bg_exposure", d.bg_exposure);
	obs_data_set_default_double(s, "integration_mix", d.integration_mix);
	obs_data_set_default_double(s, "atmosphere_mix", d.atmosphere_mix);

	obs_data_set_default_double(s, "light_angle_deg", d.light_angle_deg);
	obs_data_set_default_double(s, "light_elevation", d.light_elevation);
	set_default_color(s, "light_color", d.light_color);
	set_default_color(s, "shadow_color", d.shadow_color);

	obs_data_set_default_bool(s, "sculpture_enabled", d.sculpture_enabled);
	obs_data_set_default_double(s, "bg_ambient_dim", d.bg_ambient_dim);
	obs_data_set_default_double(s, "char_ambient_dim", d.char_ambient_dim);
	obs_data_set_default_double(s, "char_dir_shade", d.char_dir_shade);
	obs_data_set_default_double(s, "key_pool_strength", d.key_pool_strength);
	obs_data_set_default_double(s, "key_pool_radius", d.key_pool_radius);
	obs_data_set_default_double(s, "key_pool_x", d.key_pool_x);
	obs_data_set_default_double(s, "key_pool_y", d.key_pool_y);
	obs_data_set_default_double(s, "shadow_depth_tint", d.shadow_depth_tint);

	obs_data_set_default_bool(s, "depth_enabled", d.depth_enabled);
	obs_data_set_default_double(s, "bg_blur_radius", d.bg_blur_radius);
	obs_data_set_default_double(s, "bg_bokeh_boost", d.bg_bokeh_boost);
	obs_data_set_default_double(s, "fg_blur_radius", d.fg_blur_radius);
	obs_data_set_default_double(s, "fg_bokeh_boost", d.fg_bokeh_boost);
	obs_data_set_default_double(s, "aerial_haze_strength", d.aerial_haze_strength);
	obs_data_set_default_double(s, "aerial_haze_gradient", d.aerial_haze_gradient);
	set_default_color(s, "aerial_haze_color", d.aerial_haze_color);
	obs_data_set_default_bool(s, "parallax_enabled", d.parallax_enabled);
	obs_data_set_default_double(s, "parallax_amount", d.parallax_amount);
	obs_data_set_default_double(s, "parallax_speed", d.parallax_speed);

	obs_data_set_default_bool(s, "integration_enabled", d.integration_enabled);
	obs_data_set_default_double(s, "light_wrap_strength", d.light_wrap_strength);
	obs_data_set_default_double(s, "light_wrap_width", d.light_wrap_width);
	obs_data_set_default_double(s, "light_wrap_bg_tint", d.light_wrap_bg_tint);

	obs_data_set_default_double(s, "rim_strength", d.rim_strength);
	obs_data_set_default_double(s, "rim_width", d.rim_width);
	obs_data_set_default_double(s, "rim_softness", d.rim_softness);
	obs_data_set_default_double(s, "rim_opacity", d.rim_opacity);
	obs_data_set_default_double(s, "rim_bg_modulate", d.rim_bg_modulate);
	set_default_color(s, "rim_color", d.rim_color);
	obs_data_set_default_bool(s, "rim_use_master_light", d.rim_use_master_light);

	obs_data_set_default_double(s, "color_trace_strength", d.color_trace_strength);
	obs_data_set_default_double(s, "edge_soften", d.edge_soften);
	obs_data_set_default_double(s, "black_lift", d.black_lift);
	obs_data_set_default_double(s, "shadow_tint_strength", d.shadow_tint_strength);
	obs_data_set_default_double(s, "bg_color_match", d.bg_color_match);

	obs_data_set_default_double(s, "cast_shadow_strength", d.cast_shadow_strength);
	obs_data_set_default_double(s, "cast_shadow_offset", d.cast_shadow_offset);
	obs_data_set_default_double(s, "cast_shadow_blur", d.cast_shadow_blur);

	obs_data_set_default_bool(s, "light_fx_enabled", d.light_fx_enabled);
	obs_data_set_default_double(s, "bloom_strength", d.bloom_strength);
	obs_data_set_default_double(s, "bloom_threshold", d.bloom_threshold);
	obs_data_set_default_double(s, "bloom_soft_knee", d.bloom_soft_knee);
	obs_data_set_default_double(s, "bloom_radius", d.bloom_radius);
	obs_data_set_default_double(s, "bloom_wide_veil", d.bloom_wide_veil);
	obs_data_set_default_double(s, "bloom_tint_strength", d.bloom_tint_strength);
	set_default_color(s, "bloom_tint_color", d.bloom_tint_color);

	obs_data_set_default_double(s, "diffusion_strength", d.diffusion_strength);
	obs_data_set_default_double(s, "diffusion_softlight", d.diffusion_softlight);
	obs_data_set_default_double(s, "face_guard_strength", d.face_guard_strength);

	obs_data_set_default_double(s, "halation_strength", d.halation_strength);
	set_default_color(s, "halation_color", d.halation_color);

	obs_data_set_default_double(s, "para_warm_strength", d.para_warm_strength);
	set_default_color(s, "para_warm_color", d.para_warm_color);
	obs_data_set_default_double(s, "para_cool_strength", d.para_cool_strength);
	set_default_color(s, "para_cool_color", d.para_cool_color);
	obs_data_set_default_bool(s, "para_use_master_light", d.para_use_master_light);

	obs_data_set_default_double(s, "god_rays_strength", d.god_rays_strength);
	obs_data_set_default_double(s, "god_rays_spread", d.god_rays_spread);
	obs_data_set_default_double(s, "dust_back_strength", d.dust_back_strength);
	obs_data_set_default_double(s, "dust_front_strength", d.dust_front_strength);
	obs_data_set_default_double(s, "dust_speed", d.dust_speed);

	obs_data_set_default_bool(s, "lens_enabled", d.lens_enabled);
	obs_data_set_default_double(s, "chromatic_aberration", d.chromatic_aberration);
	obs_data_set_default_double(s, "ca_center_guard", d.ca_center_guard);
	obs_data_set_default_double(s, "vignette_strength", d.vignette_strength);
	obs_data_set_default_double(s, "vignette_softness", d.vignette_softness);
	set_default_color(s, "vignette_color", d.vignette_color);
	obs_data_set_default_double(s, "grain_strength", d.grain_strength);
	obs_data_set_default_double(s, "grain_size", d.grain_size);
	obs_data_set_default_double(s, "sharpen_strength", d.sharpen_strength);

	obs_data_set_default_bool(s, "color_enabled", d.color_enabled);
	obs_data_set_default_double(s, "exposure", d.exposure);
	obs_data_set_default_double(s, "contrast", d.contrast);
	obs_data_set_default_double(s, "toe_crush", d.toe_crush);
	obs_data_set_default_double(s, "saturation", d.saturation);
	obs_data_set_default_double(s, "temperature", d.temperature);
	obs_data_set_default_double(s, "tint", d.tint);
	obs_data_set_default_double(s, "filmic_rolloff", d.filmic_rolloff);
	obs_data_set_default_double(s, "highlight_tint_strength", d.highlight_tint_strength);
	set_default_color(s, "highlight_tint_color", d.highlight_tint_color);
	set_default_vec3_channels(s, "lift", d.lift);
	set_default_vec3_channels(s, "gamma", d.gamma);
	set_default_vec3_channels(s, "gain", d.gain);
	obs_data_set_default_string(s, "lut_path", d.lut_path.c_str());
	obs_data_set_default_double(s, "lut_strength", d.lut_strength);

	obs_data_set_default_bool(s, "special_fx_enabled", d.special_fx_enabled);
	obs_data_set_default_double(s, "fx_fisheye", d.fx_fisheye);
	obs_data_set_default_double(s, "fx_crt_curvature", d.fx_crt_curvature);
	obs_data_set_default_double(s, "fx_scanlines", d.fx_scanlines);
	obs_data_set_default_double(s, "fx_glitch", d.fx_glitch);
	obs_data_set_default_double(s, "fx_signal_wave", d.fx_signal_wave);
	obs_data_set_default_double(s, "fx_flicker", d.fx_flicker);
	obs_data_set_default_double(s, "fx_mosaic", d.fx_mosaic);
	obs_data_set_default_int(s, "fx_mosaic_target", d.fx_mosaic_target);

	obs_data_set_default_bool(s, "stage_enabled", d.stage_enabled);
	obs_data_set_default_double(s, "stage_beam_strength", d.stage_beam_strength);
	obs_data_set_default_double(s, "stage_beam_count", d.stage_beam_count);
	obs_data_set_default_double(s, "stage_beam_width", d.stage_beam_width);
	obs_data_set_default_double(s, "stage_sweep_speed", d.stage_sweep_speed);
	obs_data_set_default_double(s, "stage_spotlight", d.stage_spotlight);
	obs_data_set_default_double(s, "stage_floor_glow", d.stage_floor_glow);
	obs_data_set_default_double(s, "stage_pulse", d.stage_pulse);
	set_default_color(s, "stage_color_a", d.stage_color_a);
	set_default_color(s, "stage_color_b", d.stage_color_b);

	obs_data_set_default_bool(s, "spot_enabled", d.spot_enabled);
	obs_data_set_default_double(s, "spot_x", d.spot_x);
	obs_data_set_default_double(s, "spot_y", d.spot_y);
	obs_data_set_default_double(s, "spot_radius", d.spot_radius);
	obs_data_set_default_double(s, "spot_softness", d.spot_softness);
	obs_data_set_default_double(s, "spot_aspect", d.spot_aspect);
	obs_data_set_default_double(s, "spot_outside_darkness", d.spot_outside_darkness);
	obs_data_set_default_double(s, "spot_intensity", d.spot_intensity);
	obs_data_set_default_double(s, "spot_beam_haze", d.spot_beam_haze);
	set_default_color(s, "spot_color", d.spot_color);

	obs_data_set_default_bool(s, "cam_enabled", d.cam_enabled);
	obs_data_set_default_double(s, "cam_pan_x", d.cam_pan_x);
	obs_data_set_default_double(s, "cam_pan_y", d.cam_pan_y);
	obs_data_set_default_double(s, "cam_zoom", d.cam_zoom);
	obs_data_set_default_double(s, "cam_roll_deg", d.cam_roll_deg);
	obs_data_set_default_double(s, "cam_parallax", d.cam_parallax);
	obs_data_set_default_double(s, "cam_dof_rack", d.cam_dof_rack);
	obs_data_set_default_double(s, "cam_handheld", d.cam_handheld);
	obs_data_set_default_int(s, "cam_motion_mode", d.cam_motion_mode);
	obs_data_set_default_double(s, "cam_motion_speed", d.cam_motion_speed);
	obs_data_set_default_double(s, "cam_motion_amp", d.cam_motion_amp);
	obs_data_set_default_int(s, "cam_transition_style", d.cam_transition_style);
	obs_data_set_default_double(s, "cam_transition_dur", d.cam_transition_dur);
	obs_data_set_default_bool(s, "cam_sync_preset_transition", d.cam_sync_preset_transition);
	obs_data_set_default_string(s, "active_camera_shot_id", d.active_camera_shot_id.c_str());
	obs_data_set_default_bool(s, "cam_beat_enabled", d.cam_beat_enabled);
	obs_data_set_default_string(s, "cam_beat_audio_source", d.cam_beat_audio_source.c_str());
	obs_data_set_default_int(s, "cam_beat_group_size", d.cam_beat_group_size);
	obs_data_set_default_int(s, "cam_beat_switch_groups", d.cam_beat_switch_groups);
	obs_data_set_default_double(s, "cam_beat_sensitivity", d.cam_beat_sensitivity);
	obs_data_set_default_int(s, "cam_beat_order", d.cam_beat_order);
}

FxParams load_from_obs_data(obs_data_t *s)
{
	FxParams p{};
	if (!s)
		return p;

	const char *cs = obs_data_get_string(s, "character_sources");
	p.character_sources = cs ? cs : "";
	const char *us = obs_data_get_string(s, "ui_bypass_sources");
	p.ui_bypass_sources = us ? us : "";
	if (obs_data_has_user_value(s, "blur_bypass_sources")) {
		const char *bb = obs_data_get_string(s, "blur_bypass_sources");
		p.blur_bypass_sources = bb ? bb : "";
	} else if (!p.ui_bypass_sources.empty()) {
		// Seamless upgrade for pre-v0.9.2 scenes: legacy unified "豁免" bypassed both FX and blur
		p.blur_bypass_sources = p.ui_bypass_sources;
	}
	const char *ms = obs_data_get_string(s, "mosaic_sources");
	p.mosaic_sources = ms ? ms : "";
	const char *lb = obs_data_get_string(s, "layer_blur_overrides");
	p.layer_blur_overrides = lb ? lb : "";
	const char *le = obs_data_get_string(s, "layer_exposure_overrides");
	p.layer_exposure_overrides = le ? le : "";
	const char *lm = obs_data_get_string(s, "layer_mosaic_overrides");
	p.layer_mosaic_overrides = lm ? lm : "";
	p.master_strength = static_cast<float>(obs_data_get_double(s, "master_strength"));
	p.quality_tier = static_cast<int>(obs_data_get_int(s, "quality_tier"));
	p.ab_compare_enabled = obs_data_get_bool(s, "ab_compare_enabled");
	p.ab_split_pos = static_cast<float>(obs_data_get_double(s, "ab_split_pos"));
	const char *pid = obs_data_get_string(s, "active_preset_id");
	p.active_preset_id = pid ? pid : "";
	p.morph_duration = static_cast<float>(obs_data_get_double(s, "morph_duration"));

	p.char_exposure = static_cast<float>(obs_data_get_double(s, "char_exposure"));
	p.bg_exposure = static_cast<float>(obs_data_get_double(s, "bg_exposure"));
	p.integration_mix = static_cast<float>(obs_data_get_double(s, "integration_mix"));
	p.atmosphere_mix = static_cast<float>(obs_data_get_double(s, "atmosphere_mix"));

	p.light_angle_deg = static_cast<float>(obs_data_get_double(s, "light_angle_deg"));
	p.light_elevation = static_cast<float>(obs_data_get_double(s, "light_elevation"));
	p.light_color = read_color(s, "light_color", p.light_color);
	p.shadow_color = read_color(s, "shadow_color", p.shadow_color);

	p.sculpture_enabled = obs_data_get_bool(s, "sculpture_enabled");
	p.bg_ambient_dim = static_cast<float>(obs_data_get_double(s, "bg_ambient_dim"));
	p.char_ambient_dim = static_cast<float>(obs_data_get_double(s, "char_ambient_dim"));
	p.char_dir_shade = static_cast<float>(obs_data_get_double(s, "char_dir_shade"));
	p.key_pool_strength = static_cast<float>(obs_data_get_double(s, "key_pool_strength"));
	p.key_pool_radius = static_cast<float>(obs_data_get_double(s, "key_pool_radius"));
	p.key_pool_x = static_cast<float>(obs_data_get_double(s, "key_pool_x"));
	p.key_pool_y = static_cast<float>(obs_data_get_double(s, "key_pool_y"));
	p.shadow_depth_tint = static_cast<float>(obs_data_get_double(s, "shadow_depth_tint"));

	p.depth_enabled = obs_data_get_bool(s, "depth_enabled");
	p.bg_blur_radius = static_cast<float>(obs_data_get_double(s, "bg_blur_radius"));
	p.bg_bokeh_boost = static_cast<float>(obs_data_get_double(s, "bg_bokeh_boost"));
	p.fg_blur_radius = static_cast<float>(obs_data_get_double(s, "fg_blur_radius"));
	p.fg_bokeh_boost = static_cast<float>(obs_data_get_double(s, "fg_bokeh_boost"));
	p.aerial_haze_strength = static_cast<float>(obs_data_get_double(s, "aerial_haze_strength"));
	p.aerial_haze_gradient = static_cast<float>(obs_data_get_double(s, "aerial_haze_gradient"));
	p.aerial_haze_color = read_color(s, "aerial_haze_color", p.aerial_haze_color);
	p.parallax_enabled = obs_data_get_bool(s, "parallax_enabled");
	p.parallax_amount = static_cast<float>(obs_data_get_double(s, "parallax_amount"));
	p.parallax_speed = static_cast<float>(obs_data_get_double(s, "parallax_speed"));

	p.integration_enabled = obs_data_get_bool(s, "integration_enabled");
	p.light_wrap_strength = static_cast<float>(obs_data_get_double(s, "light_wrap_strength"));
	p.light_wrap_width = static_cast<float>(obs_data_get_double(s, "light_wrap_width"));
	p.light_wrap_bg_tint = static_cast<float>(obs_data_get_double(s, "light_wrap_bg_tint"));

	p.rim_strength = static_cast<float>(obs_data_get_double(s, "rim_strength"));
	p.rim_width = static_cast<float>(obs_data_get_double(s, "rim_width"));
	p.rim_softness = static_cast<float>(obs_data_get_double(s, "rim_softness"));
	p.rim_opacity = obs_data_has_user_value(s, "rim_opacity")
				? static_cast<float>(obs_data_get_double(s, "rim_opacity"))
				: 1.0f;
	p.rim_bg_modulate = static_cast<float>(obs_data_get_double(s, "rim_bg_modulate"));
	p.rim_color = read_color(s, "rim_color", p.rim_color);
	p.rim_use_master_light = obs_data_get_bool(s, "rim_use_master_light");

	p.color_trace_strength = static_cast<float>(obs_data_get_double(s, "color_trace_strength"));
	p.edge_soften = static_cast<float>(obs_data_get_double(s, "edge_soften"));
	p.black_lift = static_cast<float>(obs_data_get_double(s, "black_lift"));
	p.shadow_tint_strength = static_cast<float>(obs_data_get_double(s, "shadow_tint_strength"));
	p.bg_color_match = static_cast<float>(obs_data_get_double(s, "bg_color_match"));

	p.cast_shadow_strength = static_cast<float>(obs_data_get_double(s, "cast_shadow_strength"));
	p.cast_shadow_offset = static_cast<float>(obs_data_get_double(s, "cast_shadow_offset"));
	p.cast_shadow_blur = static_cast<float>(obs_data_get_double(s, "cast_shadow_blur"));

	p.light_fx_enabled = obs_data_get_bool(s, "light_fx_enabled");
	p.bloom_strength = static_cast<float>(obs_data_get_double(s, "bloom_strength"));
	p.bloom_threshold = static_cast<float>(obs_data_get_double(s, "bloom_threshold"));
	p.bloom_soft_knee = static_cast<float>(obs_data_get_double(s, "bloom_soft_knee"));
	p.bloom_radius = static_cast<float>(obs_data_get_double(s, "bloom_radius"));
	p.bloom_wide_veil = static_cast<float>(obs_data_get_double(s, "bloom_wide_veil"));
	p.bloom_tint_strength = static_cast<float>(obs_data_get_double(s, "bloom_tint_strength"));
	p.bloom_tint_color = read_color(s, "bloom_tint_color", p.bloom_tint_color);

	p.diffusion_strength = static_cast<float>(obs_data_get_double(s, "diffusion_strength"));
	p.diffusion_softlight = static_cast<float>(obs_data_get_double(s, "diffusion_softlight"));
	p.face_guard_strength = static_cast<float>(obs_data_get_double(s, "face_guard_strength"));

	p.halation_strength = static_cast<float>(obs_data_get_double(s, "halation_strength"));
	p.halation_color = read_color(s, "halation_color", p.halation_color);

	p.para_warm_strength = static_cast<float>(obs_data_get_double(s, "para_warm_strength"));
	p.para_warm_color = read_color(s, "para_warm_color", p.para_warm_color);
	p.para_cool_strength = static_cast<float>(obs_data_get_double(s, "para_cool_strength"));
	p.para_cool_color = read_color(s, "para_cool_color", p.para_cool_color);
	p.para_use_master_light = obs_data_get_bool(s, "para_use_master_light");

	p.god_rays_strength = static_cast<float>(obs_data_get_double(s, "god_rays_strength"));
	p.god_rays_spread = static_cast<float>(obs_data_get_double(s, "god_rays_spread"));
	p.dust_back_strength = static_cast<float>(obs_data_get_double(s, "dust_back_strength"));
	p.dust_front_strength = static_cast<float>(obs_data_get_double(s, "dust_front_strength"));
	p.dust_speed = static_cast<float>(obs_data_get_double(s, "dust_speed"));

	p.lens_enabled = obs_data_get_bool(s, "lens_enabled");
	p.chromatic_aberration = static_cast<float>(obs_data_get_double(s, "chromatic_aberration"));
	p.ca_center_guard = static_cast<float>(obs_data_get_double(s, "ca_center_guard"));
	p.vignette_strength = static_cast<float>(obs_data_get_double(s, "vignette_strength"));
	p.vignette_softness = static_cast<float>(obs_data_get_double(s, "vignette_softness"));
	p.vignette_color = read_color(s, "vignette_color", p.vignette_color);
	p.grain_strength = static_cast<float>(obs_data_get_double(s, "grain_strength"));
	p.grain_size = static_cast<float>(obs_data_get_double(s, "grain_size"));
	p.sharpen_strength = std::clamp(static_cast<float>(obs_data_get_double(s, "sharpen_strength")), 0.0f, 1.50f);

	p.color_enabled = obs_data_get_bool(s, "color_enabled");
	p.exposure = static_cast<float>(obs_data_get_double(s, "exposure"));
	p.contrast = static_cast<float>(obs_data_get_double(s, "contrast"));
	p.toe_crush = static_cast<float>(obs_data_get_double(s, "toe_crush"));
	p.saturation = static_cast<float>(obs_data_get_double(s, "saturation"));
	p.temperature = static_cast<float>(obs_data_get_double(s, "temperature"));
	p.tint = static_cast<float>(obs_data_get_double(s, "tint"));
	p.filmic_rolloff = static_cast<float>(obs_data_get_double(s, "filmic_rolloff"));
	p.highlight_tint_strength = static_cast<float>(obs_data_get_double(s, "highlight_tint_strength"));
	p.highlight_tint_color = read_color(s, "highlight_tint_color", p.highlight_tint_color);
	read_vec3_channels(s, "lift", p.lift, p.lift);
	read_vec3_channels(s, "gamma", p.gamma, p.gamma);
	read_vec3_channels(s, "gain", p.gain, p.gain);
	const char *lp = obs_data_get_string(s, "lut_path");
	p.lut_path = lp ? lp : "";
	p.lut_strength = static_cast<float>(obs_data_get_double(s, "lut_strength"));

	p.special_fx_enabled = obs_data_get_bool(s, "special_fx_enabled");
	p.fx_fisheye = static_cast<float>(obs_data_get_double(s, "fx_fisheye"));
	p.fx_crt_curvature = static_cast<float>(obs_data_get_double(s, "fx_crt_curvature"));
	p.fx_scanlines = static_cast<float>(obs_data_get_double(s, "fx_scanlines"));
	p.fx_glitch = static_cast<float>(obs_data_get_double(s, "fx_glitch"));
	p.fx_signal_wave = static_cast<float>(obs_data_get_double(s, "fx_signal_wave"));
	p.fx_flicker = static_cast<float>(obs_data_get_double(s, "fx_flicker"));
	p.fx_mosaic = std::clamp(static_cast<float>(obs_data_get_double(s, "fx_mosaic")), 0.0f, 64.0f);
	p.fx_mosaic_target = std::clamp(static_cast<int>(obs_data_get_int(s, "fx_mosaic_target")), 0, 3);

	p.stage_enabled = obs_data_get_bool(s, "stage_enabled");
	p.stage_beam_strength = static_cast<float>(obs_data_get_double(s, "stage_beam_strength"));
	p.stage_beam_count = static_cast<float>(obs_data_get_double(s, "stage_beam_count"));
	p.stage_beam_width = static_cast<float>(obs_data_get_double(s, "stage_beam_width"));
	p.stage_sweep_speed = static_cast<float>(obs_data_get_double(s, "stage_sweep_speed"));
	p.stage_spotlight = static_cast<float>(obs_data_get_double(s, "stage_spotlight"));
	p.stage_floor_glow = static_cast<float>(obs_data_get_double(s, "stage_floor_glow"));
	p.stage_pulse = static_cast<float>(obs_data_get_double(s, "stage_pulse"));
	p.stage_color_a = read_color(s, "stage_color_a", p.stage_color_a);
	p.stage_color_b = read_color(s, "stage_color_b", p.stage_color_b);

	p.spot_enabled = obs_data_get_bool(s, "spot_enabled");
	p.spot_x = static_cast<float>(obs_data_get_double(s, "spot_x"));
	p.spot_y = static_cast<float>(obs_data_get_double(s, "spot_y"));
	p.spot_radius = static_cast<float>(obs_data_get_double(s, "spot_radius"));
	p.spot_softness = static_cast<float>(obs_data_get_double(s, "spot_softness"));
	p.spot_aspect = static_cast<float>(obs_data_get_double(s, "spot_aspect"));
	p.spot_outside_darkness = static_cast<float>(obs_data_get_double(s, "spot_outside_darkness"));
	p.spot_intensity = static_cast<float>(obs_data_get_double(s, "spot_intensity"));
	p.spot_beam_haze = static_cast<float>(obs_data_get_double(s, "spot_beam_haze"));
	p.spot_color = read_color(s, "spot_color", p.spot_color);

	auto has_key = [&](const char *k) {
		return obs_data_has_user_value(s, k) || obs_data_has_default_value(s, k);
	};
	p.cam_enabled = has_key("cam_enabled") ? obs_data_get_bool(s, "cam_enabled") : true;
	p.cam_pan_x = std::clamp(static_cast<float>(obs_data_get_double(s, "cam_pan_x")), -0.45f, 0.45f);
	p.cam_pan_y = std::clamp(static_cast<float>(obs_data_get_double(s, "cam_pan_y")), -0.45f, 0.45f);
	p.cam_zoom = has_key("cam_zoom")
			     ? std::clamp(static_cast<float>(obs_data_get_double(s, "cam_zoom")), 0.85f, 2.40f)
			     : 1.0f;
	p.cam_roll_deg = std::clamp(static_cast<float>(obs_data_get_double(s, "cam_roll_deg")), -15.0f, 15.0f);
	p.cam_parallax = has_key("cam_parallax")
				 ? std::clamp(static_cast<float>(obs_data_get_double(s, "cam_parallax")), 0.0f, 1.60f)
				 : 0.65f;
	p.cam_dof_rack = std::clamp(static_cast<float>(obs_data_get_double(s, "cam_dof_rack")), -8.0f, 24.0f);
	p.cam_handheld = std::clamp(static_cast<float>(obs_data_get_double(s, "cam_handheld")), 0.0f, 1.0f);
	p.cam_motion_mode = std::clamp(static_cast<int>(obs_data_get_int(s, "cam_motion_mode")), 0, 7);
	p.cam_motion_speed =
		has_key("cam_motion_speed")
			? std::clamp(static_cast<float>(obs_data_get_double(s, "cam_motion_speed")), -2.0f, 2.0f)
			: 0.45f;
	p.cam_motion_amp =
		has_key("cam_motion_amp")
			? std::clamp(static_cast<float>(obs_data_get_double(s, "cam_motion_amp")), 0.0f, 1.50f)
			: 0.35f;
	p.cam_transition_style = std::clamp(static_cast<int>(obs_data_get_int(s, "cam_transition_style")), 0, 5);
	p.cam_transition_dur =
		has_key("cam_transition_dur")
			? std::clamp(static_cast<float>(obs_data_get_double(s, "cam_transition_dur")), 0.15f, 3.50f)
			: 0.95f;
	p.cam_sync_preset_transition =
		has_key("cam_sync_preset_transition") ? obs_data_get_bool(s, "cam_sync_preset_transition") : true;
	const char *csid = obs_data_get_string(s, "active_camera_shot_id");
	p.active_camera_shot_id = csid ? csid : "";
	p.cam_beat_enabled = has_key("cam_beat_enabled") ? obs_data_get_bool(s, "cam_beat_enabled") : false;
	const char *bas = obs_data_get_string(s, "cam_beat_audio_source");
	p.cam_beat_audio_source = (bas && bas[0]) ? bas : "__TRACK_0__";
	p.cam_beat_group_size =
		has_key("cam_beat_group_size")
			? std::clamp(static_cast<int>(obs_data_get_int(s, "cam_beat_group_size")), 1, 16)
			: 4;
	p.cam_beat_switch_groups =
		has_key("cam_beat_switch_groups")
			? std::clamp(static_cast<int>(obs_data_get_int(s, "cam_beat_switch_groups")), 1, 16)
			: 2;
	p.cam_beat_sensitivity =
		has_key("cam_beat_sensitivity")
			? std::clamp(static_cast<float>(obs_data_get_double(s, "cam_beat_sensitivity")), 0.0f, 1.0f)
			: 0.55f;
	p.cam_beat_order = std::clamp(static_cast<int>(obs_data_get_int(s, "cam_beat_order")), 0, 2);

	return p;
}

void save_to_obs_data(const FxParams &p, obs_data_t *s)
{
	if (!s)
		return;

	obs_data_set_string(s, "character_sources", p.character_sources.c_str());
	obs_data_set_string(s, "ui_bypass_sources", p.ui_bypass_sources.c_str());
	obs_data_set_string(s, "blur_bypass_sources", p.blur_bypass_sources.c_str());
	obs_data_set_string(s, "mosaic_sources", p.mosaic_sources.c_str());
	obs_data_set_string(s, "layer_blur_overrides", p.layer_blur_overrides.c_str());
	obs_data_set_string(s, "layer_exposure_overrides", p.layer_exposure_overrides.c_str());
	obs_data_set_string(s, "layer_mosaic_overrides", p.layer_mosaic_overrides.c_str());
	obs_data_set_double(s, "master_strength", p.master_strength);
	obs_data_set_int(s, "quality_tier", p.quality_tier);
	obs_data_set_bool(s, "ab_compare_enabled", p.ab_compare_enabled);
	obs_data_set_double(s, "ab_split_pos", p.ab_split_pos);
	obs_data_set_string(s, "active_preset_id", p.active_preset_id.c_str());
	obs_data_set_double(s, "morph_duration", p.morph_duration);

	obs_data_set_double(s, "char_exposure", p.char_exposure);
	obs_data_set_double(s, "bg_exposure", p.bg_exposure);
	obs_data_set_double(s, "integration_mix", p.integration_mix);
	obs_data_set_double(s, "atmosphere_mix", p.atmosphere_mix);

	obs_data_set_double(s, "light_angle_deg", p.light_angle_deg);
	obs_data_set_double(s, "light_elevation", p.light_elevation);
	write_color(s, "light_color", p.light_color);
	write_color(s, "shadow_color", p.shadow_color);

	obs_data_set_bool(s, "sculpture_enabled", p.sculpture_enabled);
	obs_data_set_double(s, "bg_ambient_dim", p.bg_ambient_dim);
	obs_data_set_double(s, "char_ambient_dim", p.char_ambient_dim);
	obs_data_set_double(s, "char_dir_shade", p.char_dir_shade);
	obs_data_set_double(s, "key_pool_strength", p.key_pool_strength);
	obs_data_set_double(s, "key_pool_radius", p.key_pool_radius);
	obs_data_set_double(s, "key_pool_x", p.key_pool_x);
	obs_data_set_double(s, "key_pool_y", p.key_pool_y);
	obs_data_set_double(s, "shadow_depth_tint", p.shadow_depth_tint);

	obs_data_set_bool(s, "depth_enabled", p.depth_enabled);
	obs_data_set_double(s, "bg_blur_radius", p.bg_blur_radius);
	obs_data_set_double(s, "bg_bokeh_boost", p.bg_bokeh_boost);
	obs_data_set_double(s, "fg_blur_radius", p.fg_blur_radius);
	obs_data_set_double(s, "fg_bokeh_boost", p.fg_bokeh_boost);
	obs_data_set_double(s, "aerial_haze_strength", p.aerial_haze_strength);
	obs_data_set_double(s, "aerial_haze_gradient", p.aerial_haze_gradient);
	write_color(s, "aerial_haze_color", p.aerial_haze_color);
	obs_data_set_bool(s, "parallax_enabled", p.parallax_enabled);
	obs_data_set_double(s, "parallax_amount", p.parallax_amount);
	obs_data_set_double(s, "parallax_speed", p.parallax_speed);

	obs_data_set_bool(s, "integration_enabled", p.integration_enabled);
	obs_data_set_double(s, "light_wrap_strength", p.light_wrap_strength);
	obs_data_set_double(s, "light_wrap_width", p.light_wrap_width);
	obs_data_set_double(s, "light_wrap_bg_tint", p.light_wrap_bg_tint);

	obs_data_set_double(s, "rim_strength", p.rim_strength);
	obs_data_set_double(s, "rim_width", p.rim_width);
	obs_data_set_double(s, "rim_softness", p.rim_softness);
	obs_data_set_double(s, "rim_opacity", p.rim_opacity);
	obs_data_set_double(s, "rim_bg_modulate", p.rim_bg_modulate);
	write_color(s, "rim_color", p.rim_color);
	obs_data_set_bool(s, "rim_use_master_light", p.rim_use_master_light);

	obs_data_set_double(s, "color_trace_strength", p.color_trace_strength);
	obs_data_set_double(s, "edge_soften", p.edge_soften);
	obs_data_set_double(s, "black_lift", p.black_lift);
	obs_data_set_double(s, "shadow_tint_strength", p.shadow_tint_strength);
	obs_data_set_double(s, "bg_color_match", p.bg_color_match);

	obs_data_set_double(s, "cast_shadow_strength", p.cast_shadow_strength);
	obs_data_set_double(s, "cast_shadow_offset", p.cast_shadow_offset);
	obs_data_set_double(s, "cast_shadow_blur", p.cast_shadow_blur);

	obs_data_set_bool(s, "light_fx_enabled", p.light_fx_enabled);
	obs_data_set_double(s, "bloom_strength", p.bloom_strength);
	obs_data_set_double(s, "bloom_threshold", p.bloom_threshold);
	obs_data_set_double(s, "bloom_soft_knee", p.bloom_soft_knee);
	obs_data_set_double(s, "bloom_radius", p.bloom_radius);
	obs_data_set_double(s, "bloom_wide_veil", p.bloom_wide_veil);
	obs_data_set_double(s, "bloom_tint_strength", p.bloom_tint_strength);
	write_color(s, "bloom_tint_color", p.bloom_tint_color);

	obs_data_set_double(s, "diffusion_strength", p.diffusion_strength);
	obs_data_set_double(s, "diffusion_softlight", p.diffusion_softlight);
	obs_data_set_double(s, "face_guard_strength", p.face_guard_strength);

	obs_data_set_double(s, "halation_strength", p.halation_strength);
	write_color(s, "halation_color", p.halation_color);

	obs_data_set_double(s, "para_warm_strength", p.para_warm_strength);
	write_color(s, "para_warm_color", p.para_warm_color);
	obs_data_set_double(s, "para_cool_strength", p.para_cool_strength);
	write_color(s, "para_cool_color", p.para_cool_color);
	obs_data_set_bool(s, "para_use_master_light", p.para_use_master_light);

	obs_data_set_double(s, "god_rays_strength", p.god_rays_strength);
	obs_data_set_double(s, "god_rays_spread", p.god_rays_spread);
	obs_data_set_double(s, "dust_back_strength", p.dust_back_strength);
	obs_data_set_double(s, "dust_front_strength", p.dust_front_strength);
	obs_data_set_double(s, "dust_speed", p.dust_speed);

	obs_data_set_bool(s, "lens_enabled", p.lens_enabled);
	obs_data_set_double(s, "chromatic_aberration", p.chromatic_aberration);
	obs_data_set_double(s, "ca_center_guard", p.ca_center_guard);
	obs_data_set_double(s, "vignette_strength", p.vignette_strength);
	obs_data_set_double(s, "vignette_softness", p.vignette_softness);
	write_color(s, "vignette_color", p.vignette_color);
	obs_data_set_double(s, "grain_strength", p.grain_strength);
	obs_data_set_double(s, "grain_size", p.grain_size);
	obs_data_set_double(s, "sharpen_strength", p.sharpen_strength);

	obs_data_set_bool(s, "color_enabled", p.color_enabled);
	obs_data_set_double(s, "exposure", p.exposure);
	obs_data_set_double(s, "contrast", p.contrast);
	obs_data_set_double(s, "toe_crush", p.toe_crush);
	obs_data_set_double(s, "saturation", p.saturation);
	obs_data_set_double(s, "temperature", p.temperature);
	obs_data_set_double(s, "tint", p.tint);
	obs_data_set_double(s, "filmic_rolloff", p.filmic_rolloff);
	obs_data_set_double(s, "highlight_tint_strength", p.highlight_tint_strength);
	write_color(s, "highlight_tint_color", p.highlight_tint_color);
	write_vec3_channels(s, "lift", p.lift);
	write_vec3_channels(s, "gamma", p.gamma);
	write_vec3_channels(s, "gain", p.gain);
	obs_data_set_string(s, "lut_path", p.lut_path.c_str());
	obs_data_set_double(s, "lut_strength", p.lut_strength);

	obs_data_set_bool(s, "special_fx_enabled", p.special_fx_enabled);
	obs_data_set_double(s, "fx_fisheye", p.fx_fisheye);
	obs_data_set_double(s, "fx_crt_curvature", p.fx_crt_curvature);
	obs_data_set_double(s, "fx_scanlines", p.fx_scanlines);
	obs_data_set_double(s, "fx_glitch", p.fx_glitch);
	obs_data_set_double(s, "fx_signal_wave", p.fx_signal_wave);
	obs_data_set_double(s, "fx_flicker", p.fx_flicker);
	obs_data_set_double(s, "fx_mosaic", p.fx_mosaic);
	obs_data_set_int(s, "fx_mosaic_target", p.fx_mosaic_target);

	obs_data_set_bool(s, "stage_enabled", p.stage_enabled);
	obs_data_set_double(s, "stage_beam_strength", p.stage_beam_strength);
	obs_data_set_double(s, "stage_beam_count", p.stage_beam_count);
	obs_data_set_double(s, "stage_beam_width", p.stage_beam_width);
	obs_data_set_double(s, "stage_sweep_speed", p.stage_sweep_speed);
	obs_data_set_double(s, "stage_spotlight", p.stage_spotlight);
	obs_data_set_double(s, "stage_floor_glow", p.stage_floor_glow);
	obs_data_set_double(s, "stage_pulse", p.stage_pulse);
	write_color(s, "stage_color_a", p.stage_color_a);
	write_color(s, "stage_color_b", p.stage_color_b);

	obs_data_set_bool(s, "spot_enabled", p.spot_enabled);
	obs_data_set_double(s, "spot_x", p.spot_x);
	obs_data_set_double(s, "spot_y", p.spot_y);
	obs_data_set_double(s, "spot_radius", p.spot_radius);
	obs_data_set_double(s, "spot_softness", p.spot_softness);
	obs_data_set_double(s, "spot_aspect", p.spot_aspect);
	obs_data_set_double(s, "spot_outside_darkness", p.spot_outside_darkness);
	obs_data_set_double(s, "spot_intensity", p.spot_intensity);
	obs_data_set_double(s, "spot_beam_haze", p.spot_beam_haze);
	write_color(s, "spot_color", p.spot_color);

	obs_data_set_bool(s, "cam_enabled", p.cam_enabled);
	obs_data_set_double(s, "cam_pan_x", p.cam_pan_x);
	obs_data_set_double(s, "cam_pan_y", p.cam_pan_y);
	obs_data_set_double(s, "cam_zoom", p.cam_zoom);
	obs_data_set_double(s, "cam_roll_deg", p.cam_roll_deg);
	obs_data_set_double(s, "cam_parallax", p.cam_parallax);
	obs_data_set_double(s, "cam_dof_rack", p.cam_dof_rack);
	obs_data_set_double(s, "cam_handheld", p.cam_handheld);
	obs_data_set_int(s, "cam_motion_mode", p.cam_motion_mode);
	obs_data_set_double(s, "cam_motion_speed", p.cam_motion_speed);
	obs_data_set_double(s, "cam_motion_amp", p.cam_motion_amp);
	obs_data_set_int(s, "cam_transition_style", p.cam_transition_style);
	obs_data_set_double(s, "cam_transition_dur", p.cam_transition_dur);
	obs_data_set_bool(s, "cam_sync_preset_transition", p.cam_sync_preset_transition);
	obs_data_set_string(s, "active_camera_shot_id", p.active_camera_shot_id.c_str());
	obs_data_set_bool(s, "cam_beat_enabled", p.cam_beat_enabled);
	obs_data_set_string(s, "cam_beat_audio_source", p.cam_beat_audio_source.c_str());
	obs_data_set_int(s, "cam_beat_group_size", p.cam_beat_group_size);
	obs_data_set_int(s, "cam_beat_switch_groups", p.cam_beat_switch_groups);
	obs_data_set_double(s, "cam_beat_sensitivity", p.cam_beat_sensitivity);
	obs_data_set_int(s, "cam_beat_order", p.cam_beat_order);
}

FxParams make_neutral_reset_params()
{
	FxParams p{};
	p.active_preset_id.clear();
	p.mosaic_sources.clear();
	p.layer_blur_overrides.clear();
	p.layer_exposure_overrides.clear();
	p.layer_mosaic_overrides.clear();
	p.master_strength = 1.0f;

	p.char_exposure = 0.0f;
	p.bg_exposure = 0.0f;
	p.integration_mix = 1.0f;
	p.atmosphere_mix = 1.0f;

	p.sculpture_enabled = false;
	p.bg_ambient_dim = 0.0f;
	p.char_ambient_dim = 0.0f;
	p.char_dir_shade = 0.0f;
	p.key_pool_strength = 0.0f;
	p.shadow_depth_tint = 0.0f;

	p.depth_enabled = false;
	p.bg_blur_radius = 0.0f;
	p.bg_bokeh_boost = 0.0f;
	p.fg_blur_radius = 0.0f;
	p.fg_bokeh_boost = 0.0f;
	p.aerial_haze_strength = 0.0f;
	p.parallax_enabled = false;
	p.parallax_amount = 0.0f;

	p.integration_enabled = false;
	p.light_wrap_strength = 0.0f;
	p.rim_strength = 0.0f;
	p.color_trace_strength = 0.0f;
	p.edge_soften = 0.0f;
	p.black_lift = 0.0f;
	p.shadow_tint_strength = 0.0f;
	p.bg_color_match = 0.0f;
	p.cast_shadow_strength = 0.0f;

	p.light_fx_enabled = false;
	p.bloom_strength = 0.0f;
	p.bloom_wide_veil = 0.0f;
	p.bloom_tint_strength = 0.0f;
	p.diffusion_strength = 0.0f;
	p.diffusion_softlight = 0.0f;
	p.halation_strength = 0.0f;
	p.para_warm_strength = 0.0f;
	p.para_cool_strength = 0.0f;
	p.god_rays_strength = 0.0f;
	p.dust_back_strength = 0.0f;
	p.dust_front_strength = 0.0f;

	p.lens_enabled = false;
	p.chromatic_aberration = 0.0f;
	p.vignette_strength = 0.0f;
	p.grain_strength = 0.0f;
	p.sharpen_strength = 0.0f;

	p.color_enabled = false;
	p.exposure = 0.0f;
	p.contrast = 1.0f;
	p.toe_crush = 0.0f;
	p.saturation = 1.0f;
	p.temperature = 0.0f;
	p.tint = 0.0f;
	p.filmic_rolloff = 0.0f;
	p.highlight_tint_strength = 0.0f;
	p.lut_path.clear();
	p.lut_strength = 0.0f;

	p.special_fx_enabled = false;
	p.fx_fisheye = 0.0f;
	p.fx_crt_curvature = 0.0f;
	p.fx_scanlines = 0.0f;
	p.fx_glitch = 0.0f;
	p.fx_signal_wave = 0.0f;
	p.fx_flicker = 0.0f;
	p.fx_mosaic = 0.0f;
	p.fx_mosaic_target = 0;

	p.stage_enabled = false;
	p.stage_beam_strength = 0.0f;
	p.stage_spotlight = 0.0f;
	p.stage_floor_glow = 0.0f;
	p.stage_pulse = 0.0f;

	p.spot_enabled = false;
	p.spot_outside_darkness = 0.0f;
	p.spot_intensity = 0.0f;
	p.spot_beam_haze = 0.0f;

	p.cam_enabled = true;
	p.cam_pan_x = 0.0f;
	p.cam_pan_y = 0.0f;
	p.cam_zoom = 1.0f;
	p.cam_roll_deg = 0.0f;
	p.cam_parallax = 0.65f;
	p.cam_dof_rack = 0.0f;
	p.cam_handheld = 0.0f;
	p.cam_motion_mode = 0;
	p.cam_motion_speed = 0.45f;
	p.cam_motion_amp = 0.35f;
	p.active_camera_shot_id.clear();
	p.cam_beat_enabled = false;
	return p;
}

FxParams lerp_params(const FxParams &a, const FxParams &b, float t)
{
	t = std::clamp(t, 0.0f, 1.0f);
	if (t >= 0.9995f)
		return b;

	// Velvety C2 quintic optical easing with gentle ease-out deceleration tail (zero jerk at start & end!)
	float u = 1.0f - std::pow(1.0f - t, 1.22f);
	float s = u * u * u * (u * (u * 6.0f - 15.0f) + 10.0f);

	FxParams o = b;
	o.master_strength = lerpf(a.master_strength, b.master_strength, s);
	o.char_exposure = lerpf(a.char_exposure, b.char_exposure, s);
	o.bg_exposure = lerpf(a.bg_exposure, b.bg_exposure, s);
	o.integration_mix = lerpf(a.integration_mix, b.integration_mix, s);
	o.atmosphere_mix = lerpf(a.atmosphere_mix, b.atmosphere_mix, s);
	o.light_angle_deg = lerp_angle_deg(a.light_angle_deg, b.light_angle_deg, s);
	o.light_elevation = lerpf(a.light_elevation, b.light_elevation, s);
	o.light_color = lerp_color_linear(a.light_color, b.light_color, s);
	o.shadow_color = lerp_color_linear(a.shadow_color, b.shadow_color, s);

	// Smoothly interpolate per-layer blurs, exposures & mosaics when switching presets
	o.layer_blur_overrides = lerp_override_map_str(a.layer_blur_overrides, b.layer_blur_overrides, s, 0);
	o.layer_exposure_overrides =
		lerp_override_map_str(a.layer_exposure_overrides, b.layer_exposure_overrides, s, 1);
	o.layer_mosaic_overrides = lerp_override_map_str(a.layer_mosaic_overrides, b.layer_mosaic_overrides, s, 2);

	// Gentle mid-transition dip when master key light flips >105 deg across character so rim/shadow crossfade cleanly
	const float key_flip = std::clamp((angle_diff_abs_deg(a.light_angle_deg, b.light_angle_deg) - 105.0f) / 75.0f,
					  0.0f, 1.0f);
	const float flip_dip = 1.0f - 0.48f * key_flip * std::sin(3.14159265f * s);

	o.sculpture_enabled = a.sculpture_enabled || b.sculpture_enabled;
	float as = a.sculpture_enabled ? 1.0f : 0.0f;
	float bs = b.sculpture_enabled ? 1.0f : 0.0f;
	const bool pool_on_a = a.sculpture_enabled && a.key_pool_strength > 0.001f;
	const bool pool_on_b = b.sculpture_enabled && b.key_pool_strength > 0.001f;
	o.bg_ambient_dim = lerpf(a.bg_ambient_dim * as, b.bg_ambient_dim * bs, s);
	o.char_ambient_dim = lerpf(a.char_ambient_dim * as, b.char_ambient_dim * bs, s);
	o.char_dir_shade = lerpf(a.char_dir_shade * as, b.char_dir_shade * bs, s);
	o.key_pool_strength = lerpf(a.key_pool_strength * as, b.key_pool_strength * bs, s);
	o.key_pool_radius = lerp_geom_active(a.key_pool_radius, pool_on_a, b.key_pool_radius, pool_on_b, s);
	o.key_pool_x = lerp_geom_active(a.key_pool_x, pool_on_a, b.key_pool_x, pool_on_b, s);
	o.key_pool_y = lerp_geom_active(a.key_pool_y, pool_on_a, b.key_pool_y, pool_on_b, s);
	const float sdt_a = (a.sculpture_enabled || a.color_enabled) ? a.shadow_depth_tint : 0.0f;
	const float sdt_b = (b.sculpture_enabled || b.color_enabled) ? b.shadow_depth_tint : 0.0f;
	o.shadow_depth_tint = lerpf(sdt_a, sdt_b, s);

	o.depth_enabled = a.depth_enabled || b.depth_enabled;
	float ad = a.depth_enabled ? 1.0f : 0.0f;
	float bd = b.depth_enabled ? 1.0f : 0.0f;
	const bool haze_on_a = a.depth_enabled && a.aerial_haze_strength > 0.001f;
	const bool haze_on_b = b.depth_enabled && b.aerial_haze_strength > 0.001f;
	o.bg_blur_radius = lerpf(a.bg_blur_radius * ad, b.bg_blur_radius * bd, s);
	o.bg_bokeh_boost = lerpf(a.bg_bokeh_boost * ad, b.bg_bokeh_boost * bd, s);
	o.fg_blur_radius = lerpf(a.fg_blur_radius * ad, b.fg_blur_radius * bd, s);
	o.fg_bokeh_boost = lerpf(a.fg_bokeh_boost * ad, b.fg_bokeh_boost * bd, s);
	o.aerial_haze_strength = lerpf(a.aerial_haze_strength * ad, b.aerial_haze_strength * bd, s);
	o.aerial_haze_gradient = lerp_geom_active(a.aerial_haze_gradient, haze_on_a, b.aerial_haze_gradient, haze_on_b, s);
	o.aerial_haze_color = lerp_color_active(a.aerial_haze_color, haze_on_a, b.aerial_haze_color, haze_on_b, s);
	o.parallax_amount = lerpf(a.parallax_enabled ? a.parallax_amount : 0.0f,
				  b.parallax_enabled ? b.parallax_amount : 0.0f, s);
	o.parallax_speed = lerp_geom_active(a.parallax_speed, a.parallax_enabled, b.parallax_speed, b.parallax_enabled, s);
	o.parallax_enabled = o.parallax_amount > 0.001f;

	o.integration_enabled = a.integration_enabled || b.integration_enabled;
	float ai = a.integration_enabled ? 1.0f : 0.0f;
	float bi = b.integration_enabled ? 1.0f : 0.0f;
	const bool wrap_on_a = a.integration_enabled && a.light_wrap_strength > 0.001f;
	const bool wrap_on_b = b.integration_enabled && b.light_wrap_strength > 0.001f;
	const bool rim_on_a = a.integration_enabled && a.rim_strength > 0.001f && a.rim_opacity > 0.001f;
	const bool rim_on_b = b.integration_enabled && b.rim_strength > 0.001f && b.rim_opacity > 0.001f;
	const bool cs_on_a = a.integration_enabled && a.cast_shadow_strength > 0.001f;
	const bool cs_on_b = b.integration_enabled && b.cast_shadow_strength > 0.001f;
	o.light_wrap_strength = lerpf(a.light_wrap_strength * ai, b.light_wrap_strength * bi, s);
	o.light_wrap_width = lerp_geom_active(a.light_wrap_width, wrap_on_a, b.light_wrap_width, wrap_on_b, s);
	o.light_wrap_bg_tint = lerp_geom_active(a.light_wrap_bg_tint, wrap_on_a, b.light_wrap_bg_tint, wrap_on_b, s);
	o.rim_strength = lerpf(a.rim_strength * ai, b.rim_strength * bi, s) * flip_dip;
	o.rim_width = lerp_geom_active(a.rim_width, rim_on_a, b.rim_width, rim_on_b, s);
	o.rim_softness = lerp_geom_active(a.rim_softness, rim_on_a, b.rim_softness, rim_on_b, s);
	o.rim_opacity = lerp_geom_active(a.rim_opacity, rim_on_a, b.rim_opacity, rim_on_b, s);
	o.rim_bg_modulate = lerp_geom_active(a.rim_bg_modulate, rim_on_a, b.rim_bg_modulate, rim_on_b, s);
	// Resolve effective rim color across rim_use_master_light toggles (eliminates instant color pop!)
	const Color3 eff_rim_a = a.rim_use_master_light ? a.light_color : a.rim_color;
	const Color3 eff_rim_b = b.rim_use_master_light ? b.light_color : b.rim_color;
	o.rim_color = lerp_color_active(eff_rim_a, rim_on_a, eff_rim_b, rim_on_b, s);
	o.rim_use_master_light = false;
	o.color_trace_strength = lerpf(a.color_trace_strength * ai, b.color_trace_strength * bi, s);
	o.edge_soften = lerpf(a.edge_soften * ai, b.edge_soften * bi, s);
	o.black_lift = lerpf(a.black_lift * ai, b.black_lift * bi, s);
	o.shadow_tint_strength = lerpf(a.shadow_tint_strength * ai, b.shadow_tint_strength * bi, s);
	o.bg_color_match = lerpf(a.bg_color_match * ai, b.bg_color_match * bi, s);
	o.cast_shadow_strength = lerpf(a.cast_shadow_strength * ai, b.cast_shadow_strength * bi, s) * flip_dip;
	o.cast_shadow_offset = lerp_geom_active(a.cast_shadow_offset, cs_on_a, b.cast_shadow_offset, cs_on_b, s);
	o.cast_shadow_blur = lerp_geom_active(a.cast_shadow_blur, cs_on_a, b.cast_shadow_blur, cs_on_b, s);

	o.light_fx_enabled = a.light_fx_enabled || b.light_fx_enabled;
	float al = a.light_fx_enabled ? 1.0f : 0.0f;
	float bl = b.light_fx_enabled ? 1.0f : 0.0f;
	const bool bloom_on_a = a.light_fx_enabled && a.bloom_strength > 0.001f;
	const bool bloom_on_b = b.light_fx_enabled && b.bloom_strength > 0.001f;
	const bool hal_on_a = a.light_fx_enabled && a.halation_strength > 0.001f;
	const bool hal_on_b = b.light_fx_enabled && b.halation_strength > 0.001f;
	const bool pw_on_a = a.light_fx_enabled && a.para_warm_strength > 0.001f;
	const bool pw_on_b = b.light_fx_enabled && b.para_warm_strength > 0.001f;
	const bool pc_on_a = a.light_fx_enabled && a.para_cool_strength > 0.001f;
	const bool pc_on_b = b.light_fx_enabled && b.para_cool_strength > 0.001f;
	const bool gr_on_a = a.light_fx_enabled && a.god_rays_strength > 0.001f;
	const bool gr_on_b = b.light_fx_enabled && b.god_rays_strength > 0.001f;
	o.bloom_strength = lerpf(a.bloom_strength * al, b.bloom_strength * bl, s);
	o.bloom_threshold = lerp_geom_active(a.bloom_threshold, bloom_on_a, b.bloom_threshold, bloom_on_b, s);
	o.bloom_soft_knee = lerp_geom_active(a.bloom_soft_knee, bloom_on_a, b.bloom_soft_knee, bloom_on_b, s);
	o.bloom_radius = lerp_geom_active(a.bloom_radius, bloom_on_a, b.bloom_radius, bloom_on_b, s);
	o.bloom_wide_veil = lerpf(a.bloom_wide_veil * al, b.bloom_wide_veil * bl, s);
	o.bloom_tint_strength = lerpf(a.bloom_tint_strength * al, b.bloom_tint_strength * bl, s);
	o.bloom_tint_color = lerp_color_active(a.bloom_tint_color, bloom_on_a, b.bloom_tint_color, bloom_on_b, s);
	o.diffusion_strength = lerpf(a.diffusion_strength * al, b.diffusion_strength * bl, s);
	o.diffusion_softlight = lerpf(a.diffusion_softlight * al, b.diffusion_softlight * bl, s);
	o.face_guard_strength = lerpf(a.face_guard_strength, b.face_guard_strength, s);
	o.halation_strength = lerpf(a.halation_strength * al, b.halation_strength * bl, s);
	o.halation_color = lerp_color_active(a.halation_color, hal_on_a, b.halation_color, hal_on_b, s);
	o.para_warm_strength = lerpf(a.para_warm_strength * al, b.para_warm_strength * bl, s);
	o.para_cool_strength = lerpf(a.para_cool_strength * al, b.para_cool_strength * bl, s);
	const Color3 eff_pw_a = a.para_use_master_light ? a.light_color : a.para_warm_color;
	const Color3 eff_pw_b = b.para_use_master_light ? b.light_color : b.para_warm_color;
	const Color3 eff_pc_a = a.para_use_master_light ? a.shadow_color : a.para_cool_color;
	const Color3 eff_pc_b = b.para_use_master_light ? b.shadow_color : b.para_cool_color;
	o.para_warm_color = lerp_color_active(eff_pw_a, pw_on_a, eff_pw_b, pw_on_b, s);
	o.para_cool_color = lerp_color_active(eff_pc_a, pc_on_a, eff_pc_b, pc_on_b, s);
	o.para_use_master_light = false;
	o.god_rays_strength = lerpf(a.god_rays_strength * al, b.god_rays_strength * bl, s);
	o.god_rays_spread = lerp_geom_active(a.god_rays_spread, gr_on_a, b.god_rays_spread, gr_on_b, s);
	o.dust_back_strength = lerpf(a.dust_back_strength * al, b.dust_back_strength * bl, s);
	o.dust_front_strength = lerpf(a.dust_front_strength * al, b.dust_front_strength * bl, s);
	o.dust_speed = lerpf(a.dust_speed, b.dust_speed, s);

	o.lens_enabled = a.lens_enabled || b.lens_enabled;
	float an = a.lens_enabled ? 1.0f : 0.0f;
	float bn = b.lens_enabled ? 1.0f : 0.0f;
	const bool vig_on_a = a.lens_enabled && a.vignette_strength > 0.001f;
	const bool vig_on_b = b.lens_enabled && b.vignette_strength > 0.001f;
	o.chromatic_aberration = lerpf(a.chromatic_aberration * an, b.chromatic_aberration * bn, s);
	o.ca_center_guard = lerpf(a.ca_center_guard, b.ca_center_guard, s);
	o.vignette_strength = lerpf(a.vignette_strength * an, b.vignette_strength * bn, s);
	o.vignette_softness = lerp_geom_active(a.vignette_softness, vig_on_a, b.vignette_softness, vig_on_b, s);
	o.vignette_color = lerp_color_active(a.vignette_color, vig_on_a, b.vignette_color, vig_on_b, s);
	o.grain_strength = lerpf(a.grain_strength * an, b.grain_strength * bn, s);
	o.grain_size = lerpf(a.grain_size, b.grain_size, s);
	o.sharpen_strength = lerpf(a.sharpen_strength, b.sharpen_strength, s);

	o.color_enabled = a.color_enabled || b.color_enabled;
	float ac = a.color_enabled ? 1.0f : 0.0f;
	float bc = b.color_enabled ? 1.0f : 0.0f;
	const bool ht_on_a = a.color_enabled && a.highlight_tint_strength > 0.001f;
	const bool ht_on_b = b.color_enabled && b.highlight_tint_strength > 0.001f;
	o.exposure = lerpf(a.exposure * ac, b.exposure * bc, s);
	o.contrast = lerpf(1.0f + (a.contrast - 1.0f) * ac, 1.0f + (b.contrast - 1.0f) * bc, s);
	o.toe_crush = lerpf(a.toe_crush * ac, b.toe_crush * bc, s);
	o.saturation = lerpf(1.0f + (a.saturation - 1.0f) * ac, 1.0f + (b.saturation - 1.0f) * bc, s);
	o.temperature = lerpf(a.temperature * ac, b.temperature * bc, s);
	o.tint = lerpf(a.tint * ac, b.tint * bc, s);
	o.filmic_rolloff = lerpf(a.filmic_rolloff * ac, b.filmic_rolloff * bc, s);
	o.highlight_tint_strength = lerpf(a.highlight_tint_strength * ac, b.highlight_tint_strength * bc, s);
	o.highlight_tint_color =
		lerp_color_active(a.highlight_tint_color, ht_on_a, b.highlight_tint_color, ht_on_b, s);
	const Color3 neutral_zero{0.0f, 0.0f, 0.0f};
	const Color3 neutral_one{1.0f, 1.0f, 1.0f};
	o.lift = lerp_color(a.color_enabled ? a.lift : neutral_zero, b.color_enabled ? b.lift : neutral_zero, s);
	o.gamma = lerp_color(a.color_enabled ? a.gamma : neutral_zero, b.color_enabled ? b.gamma : neutral_zero, s);
	o.gain = lerp_color(a.color_enabled ? a.gain : neutral_one, b.color_enabled ? b.gain : neutral_one, s);

	// Smooth 2-phase 3D LUT crossfade (eliminates instant color jump when switching .cube LUTs!)
	const float lut_a = (a.color_enabled && !a.lut_path.empty()) ? a.lut_strength : 0.0f;
	const float lut_b = (b.color_enabled && !b.lut_path.empty()) ? b.lut_strength : 0.0f;
	if (a.lut_path == b.lut_path) {
		o.lut_path = b.lut_path;
		o.lut_strength = lerpf(lut_a, lut_b, s);
	} else if (lut_a > 0.001f && lut_b > 0.001f) {
		if (s < 0.5f) {
			o.lut_path = a.lut_path;
			o.lut_strength = lut_a * (1.0f - 2.0f * s);
		} else {
			o.lut_path = b.lut_path;
			o.lut_strength = lut_b * (2.0f * s - 1.0f);
		}
	} else if (lut_a > 0.001f) {
		o.lut_path = a.lut_path;
		o.lut_strength = lut_a * (1.0f - s);
	} else {
		o.lut_path = b.lut_path;
		o.lut_strength = lut_b * s;
	}

	o.special_fx_enabled = a.special_fx_enabled || b.special_fx_enabled;
	float af = a.special_fx_enabled ? 1.0f : 0.0f;
	float bf = b.special_fx_enabled ? 1.0f : 0.0f;
	o.fx_fisheye = lerpf(a.fx_fisheye * af, b.fx_fisheye * bf, s);
	o.fx_crt_curvature = lerpf(a.fx_crt_curvature * af, b.fx_crt_curvature * bf, s);
	o.fx_scanlines = lerpf(a.fx_scanlines * af, b.fx_scanlines * bf, s);
	o.fx_glitch = lerpf(a.fx_glitch * af, b.fx_glitch * bf, s);
	o.fx_signal_wave = lerpf(a.fx_signal_wave * af, b.fx_signal_wave * bf, s);
	o.fx_flicker = lerpf(a.fx_flicker * af, b.fx_flicker * bf, s);
	o.fx_mosaic = lerpf(a.fx_mosaic, b.fx_mosaic, s);
	o.fx_mosaic_target = (b.fx_mosaic > 0.5f) ? b.fx_mosaic_target : a.fx_mosaic_target;

	o.stage_enabled = a.stage_enabled || b.stage_enabled;
	float ast = a.stage_enabled ? 1.0f : 0.0f;
	float bst = b.stage_enabled ? 1.0f : 0.0f;
	const bool stage_on_a = a.stage_enabled && (a.stage_beam_strength > 0.001f || a.stage_spotlight > 0.001f ||
						    a.stage_floor_glow > 0.001f);
	const bool stage_on_b = b.stage_enabled && (b.stage_beam_strength > 0.001f || b.stage_spotlight > 0.001f ||
						    b.stage_floor_glow > 0.001f);
	o.stage_beam_strength = lerpf(a.stage_beam_strength * ast, b.stage_beam_strength * bst, s);
	o.stage_beam_count = lerp_geom_active(a.stage_beam_count, stage_on_a, b.stage_beam_count, stage_on_b, s);
	o.stage_beam_width = lerp_geom_active(a.stage_beam_width, stage_on_a, b.stage_beam_width, stage_on_b, s);
	o.stage_sweep_speed = lerp_geom_active(a.stage_sweep_speed, stage_on_a, b.stage_sweep_speed, stage_on_b, s);
	o.stage_spotlight = lerpf(a.stage_spotlight * ast, b.stage_spotlight * bst, s);
	o.stage_floor_glow = lerpf(a.stage_floor_glow * ast, b.stage_floor_glow * bst, s);
	o.stage_pulse = lerpf(a.stage_pulse * ast, b.stage_pulse * bst, s);
	o.stage_color_a = lerp_color_active(a.stage_color_a, stage_on_a, b.stage_color_a, stage_on_b, s);
	o.stage_color_b = lerp_color_active(a.stage_color_b, stage_on_a, b.stage_color_b, stage_on_b, s);

	o.spot_enabled = a.spot_enabled || b.spot_enabled;
	float asp = a.spot_enabled ? 1.0f : 0.0f;
	float bsp = b.spot_enabled ? 1.0f : 0.0f;
	const bool spot_on_a = a.spot_enabled && (a.spot_outside_darkness > 0.001f || a.spot_intensity > 0.001f ||
						  a.spot_beam_haze > 0.001f);
	const bool spot_on_b = b.spot_enabled && (b.spot_outside_darkness > 0.001f || b.spot_intensity > 0.001f ||
						  b.spot_beam_haze > 0.001f);
	o.spot_x = lerp_geom_active(a.spot_x, spot_on_a, b.spot_x, spot_on_b, s);
	o.spot_y = lerp_geom_active(a.spot_y, spot_on_a, b.spot_y, spot_on_b, s);
	o.spot_radius = lerp_geom_active(a.spot_radius, spot_on_a, b.spot_radius, spot_on_b, s);
	o.spot_softness = lerp_geom_active(a.spot_softness, spot_on_a, b.spot_softness, spot_on_b, s);
	o.spot_aspect = lerp_geom_active(a.spot_aspect, spot_on_a, b.spot_aspect, spot_on_b, s);
	o.spot_outside_darkness = lerpf(a.spot_outside_darkness * asp, b.spot_outside_darkness * bsp, s);
	o.spot_intensity = lerpf(a.spot_intensity * asp, b.spot_intensity * bsp, s);
	o.spot_beam_haze = lerpf(a.spot_beam_haze * asp, b.spot_beam_haze * bsp, s);
	o.spot_color = lerp_color_active(a.spot_color, spot_on_a, b.spot_color, spot_on_b, s);

	// Module 10: smooth 2.5D camera pose interpolation
	o.cam_enabled = a.cam_enabled || b.cam_enabled;
	float acam = a.cam_enabled ? 1.0f : 0.0f;
	float bcam = b.cam_enabled ? 1.0f : 0.0f;
	o.cam_pan_x = lerpf(a.cam_pan_x * acam, b.cam_pan_x * bcam, s);
	o.cam_pan_y = lerpf(a.cam_pan_y * acam, b.cam_pan_y * bcam, s);
	o.cam_zoom = lerpf(1.0f + (a.cam_zoom - 1.0f) * acam, 1.0f + (b.cam_zoom - 1.0f) * bcam, s);
	o.cam_roll_deg = lerpf(a.cam_roll_deg * acam, b.cam_roll_deg * bcam, s);
	o.cam_parallax = lerpf(a.cam_parallax, b.cam_parallax, s);
	o.cam_dof_rack = lerpf(a.cam_dof_rack * acam, b.cam_dof_rack * bcam, s);
	o.cam_handheld = lerpf(a.cam_handheld * acam, b.cam_handheld * bcam, s);

	return o;
}

float eval_camera_curve(float t, int style)
{
	t = std::clamp(t, 0.0f, 1.0f);
	if (t <= 0.0001f)
		return 0.0f;
	if (t >= 0.9999f)
		return 1.0f;

	switch (static_cast<CamTransitionStyle>(std::clamp(style, 0, 5))) {
	case CamTransitionStyle::WhipPan: {
		// Explosive cinema whip-pan S-curve: slow anticipation -> rapid mid-frame whip -> cushioned landing
		return (t < 0.5f) ? (0.5f * std::pow(2.0f * t, 3.6f))
				  : (1.0f - 0.5f * std::pow(2.0f * (1.0f - t), 3.6f));
	}
	case CamTransitionStyle::ElasticOvershoot: {
		// Anime spring dolly: zero start/end velocity with ~6.9% graceful overshoot & velvety settle
		float u = t * t * (3.0f - 2.0f * t);
		float w = 1.0f - u;
		float base = 1.0f - w * w * w;
		float bump = 0.135f * std::sin(3.14159265f * u) * (4.0f * u * w);
		return base + bump;
	}
	case CamTransitionStyle::SmoothDolly:
	case CamTransitionStyle::RackFocus:
	case CamTransitionStyle::LightLeak:
	case CamTransitionStyle::CinemaDip:
	default: {
		// Velvety C2 quintic optical dolly with gentle ease-out deceleration tail
		float u = 1.0f - std::pow(1.0f - t, 1.18f);
		return u * u * u * (u * (u * 6.0f - 15.0f) + 10.0f);
	}
	}
}

float eval_camera_velocity(float t, int style)
{
	t = std::clamp(t, 0.0f, 1.0f);
	const float eps = 0.004f;
	float t0 = std::max(0.0f, t - eps);
	float t1 = std::min(1.0f, t + eps);
	float dt = std::max(t1 - t0, 1e-4f);
	return std::abs(eval_camera_curve(t1, style) - eval_camera_curve(t0, style)) / dt;
}

bool is_camera_pose_active(const FxParams &p)
{
	if (!p.cam_enabled)
		return false;
	const bool motion_on = (p.cam_motion_mode != 0) &&
			       (p.cam_motion_mode == static_cast<int>(CamMotionMode::ContinuousSpin)
					? std::abs(p.cam_motion_speed) > 0.002f
					: (p.cam_motion_amp > 0.002f && std::abs(p.cam_motion_speed) > 0.002f));
	return motion_on || std::abs(p.cam_pan_x) > 0.0005f || std::abs(p.cam_pan_y) > 0.0005f ||
	       std::abs(p.cam_zoom - 1.0f) > 0.0005f || std::abs(p.cam_roll_deg) > 0.01f ||
	       std::abs(p.cam_dof_rack) > 0.01f || p.cam_handheld > 0.002f;
}

std::vector<std::string> split_source_list(const std::string &raw)
{
	std::vector<std::string> result;
	std::stringstream ss(raw);
	std::string line;
	while (std::getline(ss, line)) {
		while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
			line.pop_back();
		size_t start = 0;
		while (start < line.size() && (line[start] == ' ' || line[start] == '\t'))
			++start;
		if (start < line.size())
			result.push_back(line.substr(start));
	}
	return result;
}

std::string join_source_list(const std::vector<std::string> &items)
{
	std::string out;
	for (size_t i = 0; i < items.size(); ++i) {
		if (i > 0)
			out += "\n";
		out += items[i];
	}
	return out;
}

std::unordered_map<std::string, float> parse_layer_blur_map(const std::string &raw)
{
	std::unordered_map<std::string, float> out;
	std::stringstream ss(raw);
	std::string line;
	while (std::getline(ss, line)) {
		while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
			line.pop_back();
		size_t eq = line.rfind('=');
		if (eq == std::string::npos || eq == 0)
			continue;
		std::string name = line.substr(0, eq);
		std::string val_s = line.substr(eq + 1);
		try {
			float v = std::stof(val_s);
			if (std::isfinite(v) && v > 0.001f) {
				out[name] = std::clamp(v, 0.0f, 64.0f);
			}
		} catch (...) {
		}
	}
	return out;
}

std::string serialize_layer_blur_map(const std::unordered_map<std::string, float> &map)
{
	std::vector<std::pair<std::string, float>> items;
	items.reserve(map.size());
	for (const auto &kv : map) {
		if (!kv.first.empty() && kv.second > 0.001f)
			items.emplace_back(kv.first, kv.second);
	}
	std::sort(items.begin(), items.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
	std::ostringstream oss;
	for (size_t i = 0; i < items.size(); ++i) {
		if (i > 0)
			oss << "\n";
		oss << items[i].first << "=" << items[i].second;
	}
	return oss.str();
}

std::unordered_map<std::string, float> parse_layer_exposure_map(const std::string &raw)
{
	std::unordered_map<std::string, float> out;
	std::stringstream ss(raw);
	std::string line;
	while (std::getline(ss, line)) {
		while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
			line.pop_back();
		size_t eq = line.rfind('=');
		if (eq == std::string::npos || eq == 0)
			continue;
		std::string name = line.substr(0, eq);
		std::string val_s = line.substr(eq + 1);
		try {
			float v = std::stof(val_s);
			if (std::isfinite(v) && std::abs(v) > 0.005f) {
				out[name] = std::clamp(v, -3.0f, 2.0f);
			}
		} catch (...) {
		}
	}
	return out;
}

std::string serialize_layer_exposure_map(const std::unordered_map<std::string, float> &map)
{
	std::vector<std::pair<std::string, float>> items;
	items.reserve(map.size());
	for (const auto &kv : map) {
		if (!kv.first.empty() && std::isfinite(kv.second) && std::abs(kv.second) > 0.005f)
			items.emplace_back(kv.first, std::clamp(kv.second, -3.0f, 2.0f));
	}
	std::sort(items.begin(), items.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
	std::ostringstream oss;
	for (size_t i = 0; i < items.size(); ++i) {
		if (i > 0)
			oss << "\n";
		oss << items[i].first << "=" << items[i].second;
	}
	return oss.str();
}

std::unordered_map<std::string, float> parse_layer_mosaic_map(const std::string &raw)
{
	std::unordered_map<std::string, float> out;
	std::stringstream ss(raw);
	std::string line;
	while (std::getline(ss, line)) {
		while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
			line.pop_back();
		size_t eq = line.rfind('=');
		if (eq == std::string::npos || eq == 0)
			continue;
		std::string name = line.substr(0, eq);
		std::string val_s = line.substr(eq + 1);
		try {
			float v = std::stof(val_s);
			if (std::isfinite(v) && v > 0.5f) {
				out[name] = std::clamp(v, 0.0f, 64.0f);
			}
		} catch (...) {
		}
	}
	return out;
}

std::string serialize_layer_mosaic_map(const std::unordered_map<std::string, float> &map)
{
	std::vector<std::pair<std::string, float>> items;
	items.reserve(map.size());
	for (const auto &kv : map) {
		if (!kv.first.empty() && std::isfinite(kv.second) && kv.second > 0.5f)
			items.emplace_back(kv.first, std::clamp(kv.second, 0.0f, 64.0f));
	}
	std::sort(items.begin(), items.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
	std::ostringstream oss;
	for (size_t i = 0; i < items.size(); ++i) {
		if (i > 0)
			oss << "\n";
		oss << items[i].first << "=" << items[i].second;
	}
	return oss.str();
}

} // namespace ovfx
