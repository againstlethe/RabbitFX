/*
 * RabbitFX - Core OBS Video Filter & Live Instance Registry (Zero-Alloc Hot Path & True Passthrough)
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "anime-filter.hpp"

#include "../preset/preset-manager.hpp"
#include "../ui/i18n.hpp"

#include <plugin-support.h>

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace ovfx {

namespace {

std::mutex g_registry_mutex;
std::vector<AnimeFilter *> g_instances;
AnimeFilter::RegistryCallback g_registry_cb;

void notify_registry_changed()
{
	AnimeFilter::RegistryCallback cb;
	{
		std::lock_guard<std::mutex> lock(g_registry_mutex);
		cb = g_registry_cb;
	}
	if (cb)
		cb();
}

// Detects true no-op state (master_strength == 0 or clean neutral reset with no per-layer blurs)
// so OBS can skip the entire filter at 0.00ms GPU & 0% CPU and reclaim unused VRAM!
bool compute_is_passthrough(const FxParams &p, bool has_layer_overrides)
{
	if (p.ab_compare_enabled || has_layer_overrides)
		return false;
	if (is_camera_pose_active(p))
		return false;
	if (p.fx_mosaic > 0.5f && p.fx_mosaic_target == 0)
		return false;
	if (p.master_strength <= 0.001f)
		return true;

	auto nz = [](float v) { return std::abs(v) > 0.001f; };
	if (nz(p.char_exposure) || nz(p.bg_exposure) || p.fx_mosaic > 0.5f || nz(p.sharpen_strength))
		return false;

	if (p.sculpture_enabled &&
	    (nz(p.bg_ambient_dim) || nz(p.char_ambient_dim) || nz(p.char_dir_shade) || nz(p.key_pool_strength)))
		return false;

	if (p.depth_enabled &&
	    (p.bg_blur_radius > 0.05f || p.fg_blur_radius > 0.05f || nz(p.aerial_haze_strength)))
		return false;

	if (p.parallax_enabled && nz(p.parallax_amount))
		return false;

	if (p.integration_enabled && p.integration_mix > 0.001f &&
	    (nz(p.light_wrap_strength) || (nz(p.rim_strength) && nz(p.rim_opacity)) || nz(p.color_trace_strength) ||
	     nz(p.edge_soften) || p.black_lift > 0.0005f || nz(p.shadow_tint_strength) || nz(p.bg_color_match) ||
	     nz(p.cast_shadow_strength)))
		return false;

	if (p.light_fx_enabled && p.atmosphere_mix > 0.001f &&
	    (nz(p.bloom_strength) || nz(p.diffusion_strength) || nz(p.diffusion_softlight) || nz(p.halation_strength) ||
	     nz(p.para_warm_strength) || nz(p.para_cool_strength) || nz(p.god_rays_strength) ||
	     nz(p.dust_back_strength) || nz(p.dust_front_strength)))
		return false;

	if (p.lens_enabled && (nz(p.chromatic_aberration) || nz(p.vignette_strength) || p.grain_strength > 0.0005f))
		return false;

	if (p.color_enabled &&
	    (nz(p.exposure) || nz(p.contrast - 1.0f) || nz(p.toe_crush) || nz(p.saturation - 1.0f) ||
	     nz(p.temperature) || nz(p.tint) || nz(p.filmic_rolloff) || nz(p.shadow_depth_tint) ||
	     nz(p.highlight_tint_strength) || nz(p.lift.r) || nz(p.lift.g) || nz(p.lift.b) || nz(p.gamma.r) ||
	     nz(p.gamma.g) || nz(p.gamma.b) || nz(p.gain.r - 1.0f) || nz(p.gain.g - 1.0f) || nz(p.gain.b - 1.0f) ||
	     (nz(p.lut_strength) && !p.lut_path.empty())))
		return false;

	if (p.special_fx_enabled &&
	    (nz(p.fx_fisheye) || nz(p.fx_crt_curvature) || nz(p.fx_scanlines) || nz(p.fx_glitch) ||
	     nz(p.fx_signal_wave) || nz(p.fx_flicker)))
		return false;

	if (p.stage_enabled && (nz(p.stage_beam_strength) || nz(p.stage_spotlight) || nz(p.stage_floor_glow)))
		return false;

	if (p.spot_enabled && (nz(p.spot_outside_darkness) || nz(p.spot_intensity) || nz(p.spot_beam_haze)))
		return false;

	if (is_camera_pose_active(p))
		return false;

	return true;
}

const char *filter_get_name(void *)
{
	return obs_module_text("FilterName");
}

void *filter_create(obs_data_t *settings, obs_source_t *context)
{
	return new AnimeFilter(settings, context);
}

void filter_destroy(void *data)
{
	delete static_cast<AnimeFilter *>(data);
}

void filter_defaults(obs_data_t *settings)
{
	set_obs_defaults(settings);
}

void filter_update(void *data, obs_data_t *settings)
{
	static_cast<AnimeFilter *>(data)->update(settings);
}

void filter_video_tick(void *data, float seconds)
{
	static_cast<AnimeFilter *>(data)->video_tick(seconds);
}

void filter_video_render(void *data, gs_effect_t *effect)
{
	static_cast<AnimeFilter *>(data)->video_render(effect);
}

obs_properties_t *filter_get_properties(void *data)
{
	return static_cast<AnimeFilter *>(data)->get_properties();
}

bool on_preset_prop_changed(obs_properties_t *, obs_property_t *, obs_data_t *settings)
{
	const char *pid = obs_data_get_string(settings, "active_preset_id");
	if (!pid || !pid[0])
		return false;
	const PresetEntry *entry = PresetManager::instance().find_by_id(pid);
	if (!entry)
		return false;

	FxParams cur = load_from_obs_data(settings);
	FxParams next = entry->params;
	next.character_sources = cur.character_sources;
	next.ui_bypass_sources = cur.ui_bypass_sources;
	next.blur_bypass_sources = cur.blur_bypass_sources;
	next.mosaic_sources = cur.mosaic_sources;
	next.layer_blur_overrides = cur.layer_blur_overrides;
	next.layer_exposure_overrides = cur.layer_exposure_overrides;
	next.layer_mosaic_overrides = cur.layer_mosaic_overrides;
	next.quality_tier = cur.quality_tier;
	next.ab_compare_enabled = cur.ab_compare_enabled;
	next.ab_split_pos = cur.ab_split_pos;
	next.morph_duration = cur.morph_duration;
	next.active_preset_id = entry->id;

	// Preserve user's 2.5D cinema camera framing & transition settings when switching lighting presets
	next.cam_enabled = cur.cam_enabled;
	next.cam_pan_x = cur.cam_pan_x;
	next.cam_pan_y = cur.cam_pan_y;
	next.cam_zoom = cur.cam_zoom;
	next.cam_roll_deg = cur.cam_roll_deg;
	next.cam_parallax = cur.cam_parallax;
	next.cam_dof_rack = cur.cam_dof_rack;
	next.cam_handheld = cur.cam_handheld;
	next.cam_motion_mode = cur.cam_motion_mode;
	next.cam_motion_speed = cur.cam_motion_speed;
	next.cam_motion_amp = cur.cam_motion_amp;
	next.cam_transition_style = cur.cam_transition_style;
	next.cam_transition_dur = cur.cam_transition_dur;
	next.cam_sync_preset_transition = cur.cam_sync_preset_transition;
	next.active_camera_shot_id = cur.active_camera_shot_id;
	next.cam_beat_enabled = cur.cam_beat_enabled;
	next.cam_beat_audio_source = cur.cam_beat_audio_source;
	next.cam_beat_group_size = cur.cam_beat_group_size;
	next.cam_beat_switch_groups = cur.cam_beat_switch_groups;
	next.cam_beat_sensitivity = cur.cam_beat_sensitivity;
	next.cam_beat_order = cur.cam_beat_order;
	save_to_obs_data(next, settings);
	return false;
}

} // namespace

void show_workbench_dock();

void AnimeFilter::register_source()
{
	struct obs_source_info info = {};
	info.id = "rabbitfx_filter";
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_VIDEO;
	info.get_name = filter_get_name;
	info.create = filter_create;
	info.destroy = filter_destroy;
	info.get_defaults = filter_defaults;
	info.update = filter_update;
	info.video_tick = filter_video_tick;
	info.video_render = filter_video_render;
	info.get_properties = filter_get_properties;
	obs_register_source(&info);

	// Hidden legacy alias so scenes saved with pre-rename v0.1~v0.7 seamlessly load RabbitFX
	struct obs_source_info legacy_info = info;
	legacy_info.id = "obs_vtuber_fx_filter";
	legacy_info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_DEPRECATED;
	obs_register_source(&legacy_info);
}

void AnimeFilter::set_registry_changed_callback(RegistryCallback cb)
{
	std::lock_guard<std::mutex> lock(g_registry_mutex);
	g_registry_cb = std::move(cb);
}

AnimeFilter::AnimeFilter(obs_data_t *settings, obs_source_t *context) : context_(context)
{
	sync_from_settings(settings);

	obs_enter_graphics();
	graph_.init_effects();
	obs_leave_graphics();

	{
		std::lock_guard<std::mutex> lock(g_registry_mutex);
		g_instances.push_back(this);
	}
	notify_registry_changed();
}

AnimeFilter::~AnimeFilter()
{
	beat_detector_.detach();

	{
		std::lock_guard<std::mutex> lock(g_registry_mutex);
		g_instances.erase(std::remove(g_instances.begin(), g_instances.end(), this), g_instances.end());
	}
	notify_registry_changed();

	obs_enter_graphics();
	splitter_.destroy();
	graph_.destroy();
	obs_leave_graphics();
}

void AnimeFilter::sync_from_settings(obs_data_t *settings)
{
	FxParams loaded = load_from_obs_data(settings);
	std::lock_guard<std::mutex> lock(params_mutex_);
	current_params_ = loaded;
	morph_from_ = loaded;
	morph_target_ = loaded;
	morph_progress_ = 1.0f;
	morph_duration_ = 0.0f;
	cam_from_ = {loaded.cam_pan_x,    loaded.cam_pan_y,      loaded.cam_zoom,         loaded.cam_roll_deg,
		     loaded.cam_parallax, loaded.cam_dof_rack,   loaded.cam_handheld,     loaded.cam_motion_mode,
		     loaded.cam_motion_speed, loaded.cam_motion_amp};
	cam_target_ = cam_from_;
	cam_anim_t_ = 1.0f;
	cam_anim_dur_ = 0.0f;
	cam_motion_phase_ = 0.0f;
	cam_motion_elapsed_ = 0.0f;
	cam_out_cont_px_ = 0.0f;
	cam_out_cont_py_ = 0.0f;
	cam_out_cont_zm_ = 0.0f;
	cam_out_cont_rl_ = 0.0f;
	preset_trans_t_ = 1.0f;
	preset_trans_dur_ = 0.0f;
	live_trans_fx_ = {};
	++params_revision_;
	beat_config_dirty_.store(true, std::memory_order_release);
}

namespace {

float wrap_angle_180(float deg)
{
	float r = std::fmod(deg + 180.0f, 360.0f);
	if (r < 0.0f)
		r += 360.0f;
	return r - 180.0f;
}

} // namespace

void AnimeFilter::sync_beat_detector_if_dirty()
{
	if (!beat_config_dirty_.exchange(false, std::memory_order_acq_rel))
		return;

	bool enabled = false;
	std::string channel;
	int group_size = 4;
	int switch_groups = 2;
	float sens = 0.55f;
	{
		std::lock_guard<std::mutex> lock(params_mutex_);
		enabled = morph_target_.cam_enabled && morph_target_.cam_beat_enabled;
		channel = morph_target_.cam_beat_audio_source;
		group_size = morph_target_.cam_beat_group_size;
		switch_groups = morph_target_.cam_beat_switch_groups;
		sens = morph_target_.cam_beat_sensitivity;
	}
	beat_detector_.configure(enabled, channel, group_size, switch_groups, sens);
}

bool AnimeFilter::pick_next_beat_shot(const std::string &current_id, int order_mode, CameraShot &out_shot)
{
	const auto shots = PresetManager::instance().camera_shots_copy();
	if (shots.size() < 2)
		return false;

	int cur_idx = -1;
	for (size_t i = 0; i < shots.size(); ++i) {
		if (shots[i].id == current_id) {
			cur_idx = static_cast<int>(i);
			break;
		}
	}

	const int n = static_cast<int>(shots.size());
	int next_idx = 0;
	switch (std::clamp(order_mode, 0, 2)) {
	case 1: {
		// Smart Shuffle: avoid immediate repeat and prefer shots not yet visited in this cycle
		std::vector<int> candidates;
		candidates.reserve(n);
		for (int i = 0; i < n; ++i) {
			if (i == cur_idx)
				continue;
			if (std::find(beat_recent_ids_.begin(), beat_recent_ids_.end(), shots[i].id) ==
			    beat_recent_ids_.end()) {
				candidates.push_back(i);
			}
		}
		if (candidates.empty()) {
			beat_recent_ids_.clear();
			for (int i = 0; i < n; ++i) {
				if (i != cur_idx)
					candidates.push_back(i);
			}
		}
		std::uniform_int_distribution<size_t> dist(0, candidates.size() - 1);
		next_idx = candidates[dist(beat_rng_)];
		beat_recent_ids_.push_back(shots[next_idx].id);
		if (static_cast<int>(beat_recent_ids_.size()) >= n) {
			beat_recent_ids_.erase(beat_recent_ids_.begin());
		}
		break;
	}
	case 2: {
		// Ping-Pong: 0 -> 1 -> ... -> N-1 -> N-2 -> ... -> 0
		if (cur_idx < 0) {
			beat_pingpong_dir_ = 1;
			next_idx = 0;
		} else {
			int cand = cur_idx + (beat_pingpong_dir_ >= 0 ? 1 : -1);
			if (cand >= n) {
				beat_pingpong_dir_ = -1;
				cand = std::max(0, n - 2);
			} else if (cand < 0) {
				beat_pingpong_dir_ = 1;
				cand = std::min(n - 1, 1);
			}
			next_idx = cand;
		}
		break;
	}
	case 0:
	default:
		// Sequential cycle: #1 -> #2 -> ... -> #N -> #1
		next_idx = (cur_idx < 0) ? 0 : ((cur_idx + 1) % n);
		break;
	}

	out_shot = shots[static_cast<size_t>(next_idx)];
	return true;
}

void AnimeFilter::start_camera_shot_locked(const CameraShot &shot, float duration_override)
{
	const int prev_mode = current_params_.cam_motion_mode;
	cam_out_cont_px_ = live_trans_fx_.cont_pan_x;
	cam_out_cont_py_ = live_trans_fx_.cont_pan_y;
	cam_out_cont_zm_ = live_trans_fx_.cont_zoom_add;
	cam_out_cont_rl_ = wrap_angle_180(live_trans_fx_.cont_roll_deg);

	cam_from_ = {current_params_.cam_pan_x,     current_params_.cam_pan_y,        current_params_.cam_zoom,
		     current_params_.cam_roll_deg,  current_params_.cam_parallax,     current_params_.cam_dof_rack,
		     current_params_.cam_handheld,  prev_mode,                        current_params_.cam_motion_speed,
		     current_params_.cam_motion_amp};
	cam_target_ = {std::clamp(shot.pan_x, -0.45f, 0.45f),
		       std::clamp(shot.pan_y, -0.45f, 0.45f),
		       std::clamp(shot.zoom, 0.85f, 2.40f),
		       std::clamp(shot.roll_deg, -15.0f, 15.0f),
		       std::clamp(shot.parallax, 0.0f, 1.60f),
		       std::clamp(shot.dof_rack, -8.0f, 24.0f),
		       std::clamp(shot.handheld, 0.0f, 1.0f),
		       std::clamp(shot.motion_mode, 0, 7),
		       std::clamp(shot.motion_speed, -2.0f, 2.0f),
		       std::clamp(shot.motion_amp, 0.0f, 1.50f)};

	const float base_dur = (duration_override > 0.05f) ? duration_override : morph_target_.cam_transition_dur;
	cam_anim_dur_ = std::clamp(base_dur, 0.15f, 3.50f);
	cam_anim_style_ = std::clamp(morph_target_.cam_transition_style, 0, 5);
	cam_anim_t_ = 0.0f;

	if (cam_target_.motion_mode != prev_mode ||
	    cam_target_.motion_mode == static_cast<int>(CamMotionMode::CinemaPush)) {
		cam_motion_phase_ = 0.0f;
		cam_motion_elapsed_ = 0.0f;
	}

	morph_target_.cam_enabled = true;
	morph_target_.cam_pan_x = cam_target_.pan_x;
	morph_target_.cam_pan_y = cam_target_.pan_y;
	morph_target_.cam_zoom = cam_target_.zoom;
	morph_target_.cam_roll_deg = cam_target_.roll_deg;
	morph_target_.cam_parallax = cam_target_.parallax;
	morph_target_.cam_dof_rack = cam_target_.dof_rack;
	morph_target_.cam_handheld = cam_target_.handheld;
	morph_target_.cam_motion_mode = cam_target_.motion_mode;
	morph_target_.cam_motion_speed = cam_target_.motion_speed;
	morph_target_.cam_motion_amp = cam_target_.motion_amp;
	morph_target_.active_camera_shot_id = shot.id;
	current_params_.cam_enabled = true;
	current_params_.cam_motion_mode = cam_target_.motion_mode;
	current_params_.cam_motion_speed = cam_target_.motion_speed;
	current_params_.cam_motion_amp = cam_target_.motion_amp;
	current_params_.active_camera_shot_id = shot.id;
	++params_revision_;
}

namespace {

void eval_continuous_motion(int mode, float phase, float elapsed, float speed, float amp, float &px, float &py,
			    float &zm, float &rl, bool &steady_spin)
{
	px = 0.0f;
	py = 0.0f;
	zm = 0.0f;
	rl = 0.0f;
	steady_spin = false;

	constexpr float kPiL = 3.14159265358979323846f;
	const float a = std::clamp(amp, 0.0f, 1.50f);
	switch (static_cast<CamMotionMode>(std::clamp(mode, 0, 7))) {
	case CamMotionMode::PanHorizontal:
		px = std::sin(phase) * a * 0.14f;
		break;
	case CamMotionMode::PanVertical:
		py = std::sin(phase) * a * 0.11f;
		break;
	case CamMotionMode::ZoomBreathe:
		zm = std::sin(phase) * a * 0.22f;
		break;
	case CamMotionMode::OrbitDrift:
		px = std::sin(phase) * a * 0.11f;
		py = (0.5f - 0.5f * std::cos(phase)) * a * 0.07f - a * 0.035f;
		rl = std::sin(phase) * a * 1.8f;
		break;
	case CamMotionMode::PendulumRoll:
		rl = std::sin(phase) * a * 10.0f;
		break;
	case CamMotionMode::ContinuousSpin:
		rl = phase * (180.0f / kPiL);
		steady_spin = true;
		break;
	case CamMotionMode::CinemaPush: {
		const float rate = std::max(std::abs(speed), 0.08f) * 0.28f;
		const float u = 1.0f - std::exp(-std::max(elapsed, 0.0f) * rate);
		zm = u * a * 0.36f;
		px = ((speed >= 0.0f) ? 1.0f : -1.0f) * u * a * 0.055f;
		break;
	}
	case CamMotionMode::Static:
	default:
		break;
	}
}

} // namespace

void AnimeFilter::update(obs_data_t *settings)
{
	sync_from_settings(settings);
	notify_registry_changed();
}

void AnimeFilter::video_tick(float seconds)
{
	elapsed_sec_ += seconds;
	if (elapsed_sec_ > 36000.0f)
		elapsed_sec_ -= 36000.0f;

	// Sync OBS audio beat detector attachment & consume beat-group camera switch triggers (outside params_mutex_)
	sync_beat_detector_if_dirty();
	beat_detector_.tick(seconds);

	float beat_bpm = 0.0f;
	if (beat_detector_.consume_switch_trigger(beat_bpm)) {
		std::string cur_shot_id;
		int order_mode = 0;
		int gs = 4;
		int sg = 2;
		float cfg_dur = 0.95f;
		bool can_cut = false;
		{
			std::lock_guard<std::mutex> lock(params_mutex_);
			can_cut = morph_target_.cam_enabled && morph_target_.cam_beat_enabled;
			cur_shot_id = morph_target_.active_camera_shot_id;
			order_mode = morph_target_.cam_beat_order;
			gs = morph_target_.cam_beat_group_size;
			sg = morph_target_.cam_beat_switch_groups;
			cfg_dur = morph_target_.cam_transition_dur;
		}
		if (can_cut) {
			CameraShot next_shot{};
			if (pick_next_beat_shot(cur_shot_id, order_mode, next_shot)) {
				float eff_dur = cfg_dur;
				if (beat_bpm >= 50.0f) {
					const float cut_period = (60.0f / beat_bpm) * static_cast<float>(std::max(1, gs * sg));
					eff_dur = std::min(cfg_dur, std::max(0.22f, cut_period * 0.82f));
				}
				std::lock_guard<std::mutex> lock(params_mutex_);
				start_camera_shot_locked(next_shot, eff_dur);
			}
		}
	}

	std::lock_guard<std::mutex> lock(params_mutex_);
	bool any_change = false;
	const bool cam_anim_running = (cam_anim_t_ < 1.0f);

	// 1. Lighting preset morphing
	if (morph_progress_ < 1.0f) {
		if (morph_duration_ <= 0.001f) {
			morph_progress_ = 1.0f;
			current_params_ = morph_target_;
		} else {
			morph_progress_ = std::min(1.0f, morph_progress_ + seconds / morph_duration_);
			current_params_ = lerp_params(morph_from_, morph_target_, morph_progress_);
		}
		any_change = true;
	}

	constexpr float kPiLocal = 3.14159265358979323846f;
	TransitionFxState fx{};

	// 2. Cinema 2.5D Camera Shot transition animation (independent of lighting morph so both stay silky!)
	if (cam_anim_running) {
		if (cam_anim_dur_ <= 0.001f) {
			cam_anim_t_ = 1.0f;
		} else {
			cam_anim_t_ = std::min(1.0f, cam_anim_t_ + seconds / cam_anim_dur_);
		}
		const float s = eval_camera_curve(cam_anim_t_, cam_anim_style_);
		const float vel = eval_camera_velocity(cam_anim_t_, cam_anim_style_);

		auto lrp = [](float a, float b, float k) { return a + (b - a) * k; };
		current_params_.cam_enabled = true;
		current_params_.cam_pan_x = std::clamp(lrp(cam_from_.pan_x, cam_target_.pan_x, s), -0.50f, 0.50f);
		current_params_.cam_pan_y = std::clamp(lrp(cam_from_.pan_y, cam_target_.pan_y, s), -0.50f, 0.50f);
		current_params_.cam_zoom = std::clamp(lrp(cam_from_.zoom, cam_target_.zoom, s), 0.75f, 2.60f);
		current_params_.cam_roll_deg = std::clamp(lrp(cam_from_.roll_deg, cam_target_.roll_deg, s), -20.0f, 20.0f);
		current_params_.cam_parallax = std::clamp(lrp(cam_from_.parallax, cam_target_.parallax, s), 0.0f, 1.60f);
		current_params_.cam_dof_rack = std::clamp(lrp(cam_from_.dof_rack, cam_target_.dof_rack, s), -8.0f, 24.0f);
		current_params_.cam_handheld = std::clamp(lrp(cam_from_.handheld, cam_target_.handheld, s), 0.0f, 1.0f);

		if (cam_anim_t_ < 0.9995f) {
			const float env = std::sin(kPiLocal * cam_anim_t_);
			const float env2 = env * env;
			const float dx = cam_target_.pan_x - cam_from_.pan_x;
			const float dy = cam_target_.pan_y - cam_from_.pan_y;
			const float dz =
				std::log(std::max(cam_target_.zoom, 0.5f) / std::max(cam_from_.zoom, 0.5f));

			switch (static_cast<CamTransitionStyle>(std::clamp(cam_anim_style_, 0, 5))) {
			case CamTransitionStyle::WhipPan: {
				fx.motion_vx += dx * vel * 0.055f;
				fx.motion_vy += dy * vel * 0.055f;
				float zb = std::min(0.85f, std::abs(dz) * vel * 0.38f);
				if (std::hypot(dx, dy) < 0.03f)
					zb = std::max(zb, std::min(0.75f, 0.32f * vel * env));
				fx.zoom_blur = std::max(fx.zoom_blur, zb);
				fx.ca_boost = std::max(fx.ca_boost, std::min(0.28f, 0.14f * vel * env));
				break;
			}
			case CamTransitionStyle::RackFocus: {
				fx.motion_vx += dx * vel * 0.018f;
				fx.motion_vy += dy * vel * 0.018f;
				fx.extra_dof_px = std::max(fx.extra_dof_px, 14.0f * env2);
				fx.zoom_blur = std::max(fx.zoom_blur, 0.14f * env2);
				break;
			}
			case CamTransitionStyle::ElasticOvershoot: {
				fx.motion_vx += dx * vel * 0.032f;
				fx.motion_vy += dy * vel * 0.032f;
				fx.zoom_blur = std::max(fx.zoom_blur, std::min(0.45f, std::abs(dz) * vel * 0.28f));
				fx.ca_boost = std::max(fx.ca_boost, 0.08f * env2);
				break;
			}
			case CamTransitionStyle::LightLeak: {
				fx.motion_vx += dx * vel * 0.022f;
				fx.motion_vy += dy * vel * 0.022f;
				fx.zoom_blur = std::max(fx.zoom_blur, std::min(0.26f, std::abs(dz) * vel * 0.18f));
				fx.flash = std::max(fx.flash, 0.92f * env2);
				fx.ca_boost = std::max(fx.ca_boost, 0.10f * env2);
				break;
			}
			case CamTransitionStyle::CinemaDip: {
				fx.motion_vx += dx * vel * 0.018f;
				fx.motion_vy += dy * vel * 0.018f;
				fx.dip = std::max(fx.dip, 0.72f * env2);
				fx.extra_dof_px = std::max(fx.extra_dof_px, 4.0f * env2);
				break;
			}
			case CamTransitionStyle::SmoothDolly:
			default: {
				fx.motion_vx += dx * vel * 0.024f;
				fx.motion_vy += dy * vel * 0.024f;
				fx.zoom_blur = std::max(fx.zoom_blur, std::min(0.32f, std::abs(dz) * vel * 0.22f));
				break;
			}
			}
		}
		any_change = true;
	}

	// 3. Synchronized 2.5D parallax transition pulse for lighting preset & OBS scene switches
	if (preset_trans_t_ < 1.0f) {
		if (preset_trans_dur_ <= 0.001f) {
			preset_trans_t_ = 1.0f;
		} else {
			preset_trans_t_ = std::min(1.0f, preset_trans_t_ + seconds / preset_trans_dur_);
		}
		if (preset_trans_t_ < 0.9995f) {
			const float env = std::sin(kPiLocal * preset_trans_t_);
			const float env2 = env * env;
			switch (static_cast<CamTransitionStyle>(std::clamp(preset_trans_style_, 0, 5))) {
			case CamTransitionStyle::WhipPan:
				fx.pan_breath_x += 0.020f * std::sin(2.0f * kPiLocal * preset_trans_t_) * env;
				fx.dolly_breath += 0.040f * env2;
				fx.motion_vx += 0.009f * env2;
				fx.ca_boost = std::max(fx.ca_boost, 0.18f * env2);
				break;
			case CamTransitionStyle::RackFocus:
				fx.extra_dof_px = std::max(fx.extra_dof_px, 12.5f * env2);
				fx.dolly_breath += 0.028f * env2;
				fx.zoom_blur = std::max(fx.zoom_blur, 0.14f * env2);
				break;
			case CamTransitionStyle::ElasticOvershoot: {
				float spring_b = std::sin(kPiLocal * std::pow(preset_trans_t_, 0.78f)) *
						 (1.0f - 0.25f * preset_trans_t_);
				fx.dolly_breath += 0.048f * spring_b;
				fx.zoom_blur = std::max(fx.zoom_blur, 0.18f * env2);
				break;
			}
			case CamTransitionStyle::LightLeak:
				fx.flash = std::max(fx.flash, 0.85f * env2);
				fx.dolly_breath += 0.030f * env2;
				fx.ca_boost = std::max(fx.ca_boost, 0.09f * env2);
				break;
			case CamTransitionStyle::CinemaDip:
				fx.dip = std::max(fx.dip, 0.68f * env2);
				fx.dolly_breath += 0.032f * env2;
				fx.extra_dof_px = std::max(fx.extra_dof_px, 3.5f * env2);
				break;
			case CamTransitionStyle::SmoothDolly:
			default:
				fx.dolly_breath += 0.035f * env2;
				fx.zoom_blur = std::max(fx.zoom_blur, 0.12f * env2);
				break;
			}
		}
		any_change = true;
	}

	// 4. Per-shot continuous camera motion (integrated phase -> zero jump when editing speed or cutting shots!)
	if (current_params_.cam_enabled) {
		const int eff_mode = std::clamp(current_params_.cam_motion_mode, 0, 7);
		const float eff_speed = std::clamp(current_params_.cam_motion_speed, -2.0f, 2.0f);
		const float eff_amp = std::clamp(current_params_.cam_motion_amp, 0.0f, 1.50f);

		float in_px = 0.0f, in_py = 0.0f, in_zm = 0.0f, in_rl = 0.0f;
		bool in_spin = false;
		if (eff_mode != 0) {
			constexpr float kTwoPi = 6.28318530717958647692f;
			cam_motion_phase_ += seconds * eff_speed * 1.15f;
			if (eff_mode != static_cast<int>(CamMotionMode::CinemaPush)) {
				cam_motion_phase_ = std::fmod(cam_motion_phase_, kTwoPi);
				if (cam_motion_phase_ < 0.0f)
					cam_motion_phase_ += kTwoPi;
			}
			cam_motion_elapsed_ += seconds;
			eval_continuous_motion(eff_mode, cam_motion_phase_, cam_motion_elapsed_, eff_speed, eff_amp,
					       in_px, in_py, in_zm, in_rl, in_spin);
			any_change = true;
		}

		if (cam_anim_running) {
			const float sb = std::clamp(eval_camera_curve(cam_anim_t_, 0), 0.0f, 1.0f);
			fx.cont_pan_x = cam_out_cont_px_ * (1.0f - sb) + in_px * sb;
			fx.cont_pan_y = cam_out_cont_py_ * (1.0f - sb) + in_py * sb;
			fx.cont_zoom_add = cam_out_cont_zm_ * (1.0f - sb) + in_zm * sb;
			fx.cont_roll_deg = cam_out_cont_rl_ * (1.0f - sb) + in_rl * sb;
			fx.steady_spin_overscan =
				in_spin || (cam_from_.motion_mode == static_cast<int>(CamMotionMode::ContinuousSpin) &&
					    cam_anim_t_ < 0.85f);
		} else if (eff_mode != 0) {
			fx.cont_pan_x = in_px;
			fx.cont_pan_y = in_py;
			fx.cont_zoom_add = in_zm;
			fx.cont_roll_deg = in_rl;
			fx.steady_spin_overscan = in_spin;
		}
	}

	if (any_change || live_trans_fx_.active()) {
		live_trans_fx_ = fx;
		++params_revision_;
	}
}

void AnimeFilter::refresh_render_caches_if_needed()
{
	bool changed = false;
	{
		std::lock_guard<std::mutex> lock(params_mutex_);
		if (render_revision_ != params_revision_) {
			render_params_ = current_params_;
			render_trans_fx_ = live_trans_fx_;
			render_has_active_trans_ =
				(cam_anim_t_ < 1.0f) || (preset_trans_t_ < 1.0f) || live_trans_fx_.active();
			render_revision_ = params_revision_;
			changed = true;
		}
	}
	if (!changed)
		return;

	if (cached_char_str_ != render_params_.character_sources) {
		cached_char_str_ = render_params_.character_sources;
		cached_char_set_.clear();
		for (auto &s : split_source_list(cached_char_str_))
			cached_char_set_.insert(std::move(s));
	}
	if (cached_ui_str_ != render_params_.ui_bypass_sources) {
		cached_ui_str_ = render_params_.ui_bypass_sources;
		cached_ui_set_.clear();
		for (auto &s : split_source_list(cached_ui_str_))
			cached_ui_set_.insert(std::move(s));
	}
	if (cached_blur_bypass_str_ != render_params_.blur_bypass_sources) {
		cached_blur_bypass_str_ = render_params_.blur_bypass_sources;
		cached_blur_bypass_set_.clear();
		for (auto &s : split_source_list(cached_blur_bypass_str_))
			cached_blur_bypass_set_.insert(std::move(s));
	}
	if (cached_mosaic_str_ != render_params_.mosaic_sources) {
		cached_mosaic_str_ = render_params_.mosaic_sources;
		cached_mosaic_set_.clear();
		for (auto &s : split_source_list(cached_mosaic_str_))
			cached_mosaic_set_.insert(std::move(s));
	}
	if (cached_blur_str_ != render_params_.layer_blur_overrides) {
		cached_blur_str_ = render_params_.layer_blur_overrides;
		cached_blur_map_.clear();
		for (auto &kv : parse_layer_blur_map(cached_blur_str_))
			cached_blur_map_.emplace(kv.first, kv.second);
	}
	if (cached_exposure_str_ != render_params_.layer_exposure_overrides) {
		cached_exposure_str_ = render_params_.layer_exposure_overrides;
		cached_exposure_map_.clear();
		for (auto &kv : parse_layer_exposure_map(cached_exposure_str_))
			cached_exposure_map_.emplace(kv.first, kv.second);
	}
	if (cached_layer_mosaic_str_ != render_params_.layer_mosaic_overrides) {
		cached_layer_mosaic_str_ = render_params_.layer_mosaic_overrides;
		cached_layer_mosaic_map_.clear();
		for (auto &kv : parse_layer_mosaic_map(cached_layer_mosaic_str_))
			cached_layer_mosaic_map_.emplace(kv.first, kv.second);
	}
	const bool has_selected_mosaic =
		(render_params_.fx_mosaic > 0.5f && render_params_.fx_mosaic_target == 3 && !cached_mosaic_set_.empty());
	cached_is_passthrough_ = compute_is_passthrough(
		render_params_, !cached_blur_map_.empty() || !cached_exposure_map_.empty() ||
					!cached_layer_mosaic_map_.empty() || has_selected_mosaic);
}

void AnimeFilter::video_render(gs_effect_t *effect)
{
	(void)effect;
	obs_source_t *target = obs_filter_get_target(context_);
	if (!target || !graph_.is_ready()) {
		obs_source_skip_video_filter(context_);
		return;
	}

	uint32_t cx = obs_source_get_base_width(target);
	uint32_t cy = obs_source_get_base_height(target);
	if (cx == 0 || cy == 0) {
		obs_source_skip_video_filter(context_);
		return;
	}

	last_width_.store(cx, std::memory_order_relaxed);
	last_height_.store(cy, std::memory_order_relaxed);

	// Zero-allocation snapshot: only copies FxParams & rebuilds sets when parameters actually changed!
	refresh_render_caches_if_needed();

	const bool want_auto_adapt = auto_adapt_pending_.load(std::memory_order_acquire);

	// True zero-cost GPU/CPU bypass when reset to clean or master_strength == 0 (skip bypass during crossfade or camera transition!)
	if (cached_is_passthrough_ && !want_auto_adapt && !graph_.is_crossfading() && !render_has_active_trans_) {
		obs_source_t *parent = obs_filter_get_parent(context_);
		bool is_scene = parent && (obs_scene_from_source(parent) != nullptr) && (target == parent);
		last_is_scene_mode_.store(is_scene, std::memory_order_relaxed);
		last_has_character_.store(!cached_char_set_.empty(), std::memory_order_relaxed);
		last_frame_ms_.store(0.0f, std::memory_order_relaxed);
		splitter_.tick_passthrough_reclaim();
		graph_.tick_passthrough_reclaim();
		obs_source_skip_video_filter(context_);
		return;
	}

	const FxParams &p = render_params_;

	SceneBucketTextures buckets{};
	const float global_bg_blur = std::clamp(
		(p.depth_enabled ? p.bg_blur_radius : 0.0f) + (p.cam_enabled ? p.cam_dof_rack : 0.0f) +
			render_trans_fx_.extra_dof_px,
		0.0f, 36.0f);
	const float global_fg_blur =
		std::clamp((p.depth_enabled ? p.fg_blur_radius : 0.0f) + render_trans_fx_.extra_dof_px * 0.65f, 0.0f,
			   36.0f);
	const float global_selected_mosaic = (p.fx_mosaic_target == 3 && p.fx_mosaic > 0.5f) ? p.fx_mosaic : 0.0f;
	bool split_ok = splitter_.capture_scene_buckets(
		context_, cx, cy, cached_char_set_, cached_ui_set_, cached_blur_bypass_set_, cached_mosaic_set_,
		cached_blur_map_, cached_exposure_map_, cached_layer_mosaic_map_, global_selected_mosaic,
		global_bg_blur, global_fg_blur, p.bg_bokeh_boost, p.fg_bokeh_boost, p.quality_tier,
		graph_.bokeh_effect(), buckets);
	if (!split_ok) {
		if (!splitter_.capture_single_source(context_, cx, cy, buckets)) {
			obs_source_skip_video_filter(context_);
			return;
		}
	}

	last_is_scene_mode_.store(buckets.is_scene_mode, std::memory_order_relaxed);
	last_has_character_.store(buckets.has_character, std::memory_order_relaxed);

	if (want_auto_adapt && auto_adapt_pending_.exchange(false, std::memory_order_acq_rel)) {
		FxParams adapted;
		std::string summary;
		if (graph_.analyze_scene_for_auto_adapt(buckets, p, adapted, summary)) {
			AutoAdaptCallback cb;
			{
				std::lock_guard<std::mutex> lock(auto_adapt_mutex_);
				cb = std::move(auto_adapt_cb_);
			}
			if (cb)
				cb(adapted, summary);
		}
	}

	float ms = graph_.render(buckets, cx, cy, p, elapsed_sec_, render_trans_fx_);
	float prev_ms = last_frame_ms_.load(std::memory_order_relaxed);
	last_frame_ms_.store(prev_ms <= 0.001f ? ms : prev_ms * 0.85f + ms * 0.15f, std::memory_order_relaxed);
}

obs_properties_t *AnimeFilter::get_properties()
{
	obs_properties_t *props = obs_properties_create();

	obs_property_t *preset_list = obs_properties_add_list(props, "active_preset_id", obs_module_text("Preset"),
							      OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(preset_list, L("（自定义 / 当前参数）", "(Custom / Current)"), "");
	for (const auto &entry : PresetManager::instance().presets()) {
		std::string label = is_en() ? ("[" + entry.pack_name + "] " + entry.name)
					    : ("【" + entry.pack_name + "】" + entry.name);
		obs_property_list_add_string(preset_list, label.c_str(), entry.id.c_str());
	}
	obs_property_set_modified_callback(preset_list, on_preset_prop_changed);

	auto items = SceneSplitter::list_scene_items(context_);
	obs_property_t *char_prop = obs_properties_add_list(
		props, "character_sources", obs_module_text("CharacterSources"), OBS_COMBO_TYPE_EDITABLE,
		OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(char_prop, L("（未指定 - 单层模式）", "(Unassigned - Single Layer)"), "");
	for (const auto &it : items) {
		obs_property_list_add_string(char_prop, it.name.c_str(), it.name.c_str());
	}

	obs_property_t *ui_prop = obs_properties_add_list(props, "ui_bypass_sources", obs_module_text("UiBypassSources"),
							  OBS_COMBO_TYPE_EDITABLE, OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(ui_prop, L("（无）", "(None)"), "");
	for (const auto &it : items) {
		obs_property_list_add_string(ui_prop, it.name.c_str(), it.name.c_str());
	}

	obs_properties_add_float_slider(props, "master_strength", obs_module_text("MasterStrength"), 0.0, 1.0, 0.01);

	obs_property_t *qual = obs_properties_add_list(props, "quality_tier", obs_module_text("QualityTier"),
						       OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(qual, obs_module_text("QualityLite"), 0);
	obs_property_list_add_int(qual, obs_module_text("QualityStandard"), 1);
	obs_property_list_add_int(qual, obs_module_text("QualityCinema"), 2);

	obs_properties_add_bool(props, "ab_compare_enabled", obs_module_text("ABCompare"));
	obs_properties_add_float_slider(props, "ab_split_pos", obs_module_text("ABSplitPos"), 0.0, 1.0, 0.01);

	obs_properties_add_button(
		props, "open_workbench_btn", obs_module_text("OpenWorkbench"),
		[](obs_properties_t *, obs_property_t *, void *) -> bool {
			show_workbench_dock();
			return false;
		});

	return props;
}

std::vector<FilterInstanceInfo> AnimeFilter::list_instances()
{
	std::vector<FilterInstanceInfo> out;
	std::lock_guard<std::mutex> lock(g_registry_mutex);
	for (AnimeFilter *f : g_instances) {
		FilterInstanceInfo info;
		info.handle = f;
		const char *fn = obs_source_get_name(f->context_);
		info.filter_name = fn ? fn : "RabbitFX";
		obs_source_t *parent = obs_filter_get_parent(f->context_);
		const char *pn = parent ? obs_source_get_name(parent) : nullptr;
		info.parent_name = pn ? pn : "(Detached)";
		info.is_scene_mode = f->last_is_scene_mode_.load(std::memory_order_relaxed);
		info.has_character_layer = f->last_has_character_.load(std::memory_order_relaxed);
		info.last_frame_ms = f->last_frame_ms_.load(std::memory_order_relaxed);
		info.width = f->last_width_.load(std::memory_order_relaxed);
		info.height = f->last_height_.load(std::memory_order_relaxed);
		out.push_back(std::move(info));
	}
	return out;
}

bool AnimeFilter::get_instance_params(void *handle, FxParams &out_params)
{
	std::lock_guard<std::mutex> lock(g_registry_mutex);
	auto it = std::find(g_instances.begin(), g_instances.end(), static_cast<AnimeFilter *>(handle));
	if (it == g_instances.end())
		return false;
	std::lock_guard<std::mutex> plock((*it)->params_mutex_);
	out_params = (*it)->morph_target_;
	return true;
}

bool AnimeFilter::get_instance_info(void *handle, FilterInstanceInfo &out_info)
{
	std::lock_guard<std::mutex> lock(g_registry_mutex);
	auto it = std::find(g_instances.begin(), g_instances.end(), static_cast<AnimeFilter *>(handle));
	if (it == g_instances.end())
		return false;
	AnimeFilter *f = *it;
	out_info.handle = f;
	const char *fn = obs_source_get_name(f->context_);
	out_info.filter_name = fn ? fn : "RabbitFX";
	obs_source_t *parent = obs_filter_get_parent(f->context_);
	const char *pn = parent ? obs_source_get_name(parent) : nullptr;
	out_info.parent_name = pn ? pn : "(Detached)";
	out_info.is_scene_mode = f->last_is_scene_mode_.load(std::memory_order_relaxed);
	out_info.has_character_layer = f->last_has_character_.load(std::memory_order_relaxed);
	out_info.last_frame_ms = f->last_frame_ms_.load(std::memory_order_relaxed);
	out_info.width = f->last_width_.load(std::memory_order_relaxed);
	out_info.height = f->last_height_.load(std::memory_order_relaxed);
	return true;
}

std::vector<SceneItemSummary> AnimeFilter::get_instance_scene_items(void *handle)
{
	std::lock_guard<std::mutex> lock(g_registry_mutex);
	auto it = std::find(g_instances.begin(), g_instances.end(), static_cast<AnimeFilter *>(handle));
	if (it == g_instances.end())
		return {};
	return SceneSplitter::list_scene_items((*it)->context_);
}

bool AnimeFilter::apply_params_to_instance(void *handle, const FxParams &params, bool morph, bool persist_to_obs)
{
	obs_source_t *ctx = nullptr;
	{
		std::lock_guard<std::mutex> lock(g_registry_mutex);
		auto it = std::find(g_instances.begin(), g_instances.end(), static_cast<AnimeFilter *>(handle));
		if (it == g_instances.end())
			return false;

		AnimeFilter *f = *it;
		ctx = f->context_;
		{
			std::lock_guard<std::mutex> plock(f->params_mutex_);
			if (morph && params.morph_duration > 0.01f) {
				f->morph_from_ = f->current_params_;
				f->morph_target_ = params;
				f->morph_duration_ = params.morph_duration;
				f->morph_progress_ = 0.0f;
				if (f->cam_anim_t_ >= 1.0f) {
					f->cam_from_ = {params.cam_pan_x,     params.cam_pan_y,      params.cam_zoom,
							params.cam_roll_deg,  params.cam_parallax,   params.cam_dof_rack,
							params.cam_handheld,  params.cam_motion_mode,
							params.cam_motion_speed, params.cam_motion_amp};
					f->cam_target_ = f->cam_from_;
				} else {
					// Keep active camera shot animation target intact during simultaneous lighting morph
					f->morph_target_.cam_enabled = true;
					f->morph_target_.cam_pan_x = f->cam_target_.pan_x;
					f->morph_target_.cam_pan_y = f->cam_target_.pan_y;
					f->morph_target_.cam_zoom = f->cam_target_.zoom;
					f->morph_target_.cam_roll_deg = f->cam_target_.roll_deg;
					f->morph_target_.cam_parallax = f->cam_target_.parallax;
					f->morph_target_.cam_dof_rack = f->cam_target_.dof_rack;
					f->morph_target_.cam_handheld = f->cam_target_.handheld;
					f->morph_target_.cam_motion_mode = f->cam_target_.motion_mode;
					f->morph_target_.cam_motion_speed = f->cam_target_.motion_speed;
					f->morph_target_.cam_motion_amp = f->cam_target_.motion_amp;
				}
			} else {
				const int prev_motion_mode = f->current_params_.cam_motion_mode;
				f->current_params_ = params;
				f->morph_from_ = params;
				f->morph_target_ = params;
				f->morph_progress_ = 1.0f;
				f->morph_duration_ = 0.0f;
				f->cam_from_ = {params.cam_pan_x,     params.cam_pan_y,      params.cam_zoom,
						params.cam_roll_deg,  params.cam_parallax,   params.cam_dof_rack,
						params.cam_handheld,  params.cam_motion_mode,
						params.cam_motion_speed, params.cam_motion_amp};
				f->cam_target_ = f->cam_from_;
				f->cam_anim_t_ = 1.0f;
				f->cam_anim_dur_ = 0.0f;
				if (params.cam_motion_mode != prev_motion_mode) {
					f->cam_motion_phase_ = 0.0f;
					f->cam_motion_elapsed_ = 0.0f;
				}
			}
			f->beat_config_dirty_.store(true, std::memory_order_release);
			++f->params_revision_;
		}
	}

	if (persist_to_obs && ctx) {
		obs_data_t *s = obs_source_get_settings(ctx);
		if (s) {
			save_to_obs_data(params, s);
			obs_data_release(s);
		}
	}
	return true;
}

bool AnimeFilter::update_morph_target_layers(void *handle, const std::string &ui_bypass,
					     const std::string &blur_bypass, const std::string &layer_blurs,
					     const std::string &layer_exposures, bool persist_to_obs)
{
	obs_source_t *ctx = nullptr;
	FxParams persist_snapshot{};
	{
		std::lock_guard<std::mutex> lock(g_registry_mutex);
		auto it = std::find(g_instances.begin(), g_instances.end(), static_cast<AnimeFilter *>(handle));
		if (it == g_instances.end())
			return false;

		AnimeFilter *f = *it;
		ctx = f->context_;
		{
			std::lock_guard<std::mutex> plock(f->params_mutex_);
			f->morph_target_.ui_bypass_sources = ui_bypass;
			f->morph_target_.blur_bypass_sources = blur_bypass;
			f->morph_target_.layer_blur_overrides = layer_blurs;
			f->morph_target_.layer_exposure_overrides = layer_exposures;

			// Keep bypass tags active immediately while smoothly morphing per-layer blurs/exposures
			f->current_params_.ui_bypass_sources = ui_bypass;
			f->current_params_.blur_bypass_sources = blur_bypass;
			if (f->morph_progress_ >= 1.0f) {
				f->current_params_.layer_blur_overrides = layer_blurs;
				f->current_params_.layer_exposure_overrides = layer_exposures;
				f->morph_from_ = f->morph_target_;
			} else {
				f->current_params_ = lerp_params(f->morph_from_, f->morph_target_, f->morph_progress_);
				f->current_params_.ui_bypass_sources = ui_bypass;
				f->current_params_.blur_bypass_sources = blur_bypass;
			}
			persist_snapshot = f->morph_target_;
			++f->params_revision_;
		}
	}

	if (persist_to_obs && ctx) {
		obs_data_t *s = obs_source_get_settings(ctx);
		if (s) {
			save_to_obs_data(persist_snapshot, s);
			obs_data_release(s);
		}
	}
	return true;
}

bool AnimeFilter::snapshot_layers_for_crossfade(void *handle, float duration_sec)
{
	if (!handle || duration_sec <= 0.01f)
		return false;

	bool ok = false;
	obs_enter_graphics();
	{
		std::lock_guard<std::mutex> lock(g_registry_mutex);
		auto it = std::find(g_instances.begin(), g_instances.end(), static_cast<AnimeFilter *>(handle));
		if (it != g_instances.end()) {
			AnimeFilter *f = *it;
			uint32_t w = f->splitter_.last_scene_width();
			uint32_t h = f->splitter_.last_scene_height();
			if (w == 0 || h == 0) {
				w = f->last_width_.load(std::memory_order_relaxed);
				h = f->last_height_.load(std::memory_order_relaxed);
			}
			if (w > 0 && h > 0 && f->graph_.is_ready()) {
				f->graph_.snapshot_layers_for_crossfade(f->splitter_.last_bg_texture(),
									f->splitter_.last_fg_texture(), w, h,
									duration_sec);
				ok = f->graph_.is_crossfading();
			}
		}
	}
	obs_leave_graphics();
	return ok;
}

bool AnimeFilter::apply_camera_shot(void *handle, const CameraShot &shot, bool persist_to_obs)
{
	obs_source_t *ctx = nullptr;
	FxParams persist_snapshot{};
	{
		std::lock_guard<std::mutex> lock(g_registry_mutex);
		auto it = std::find(g_instances.begin(), g_instances.end(), static_cast<AnimeFilter *>(handle));
		if (it == g_instances.end())
			return false;

		AnimeFilter *f = *it;
		ctx = f->context_;
		{
			std::lock_guard<std::mutex> plock(f->params_mutex_);
			f->start_camera_shot_locked(shot, -1.0f);
			persist_snapshot = f->morph_target_;
		}
	}

	if (persist_to_obs && ctx) {
		obs_data_t *s = obs_source_get_settings(ctx);
		if (s) {
			save_to_obs_data(persist_snapshot, s);
			obs_data_release(s);
		}
	}
	return true;
}

bool AnimeFilter::trigger_next_beat_shot(void *handle)
{
	obs_source_t *ctx = nullptr;
	FxParams persist_snapshot{};
	{
		std::lock_guard<std::mutex> lock(g_registry_mutex);
		auto it = std::find(g_instances.begin(), g_instances.end(), static_cast<AnimeFilter *>(handle));
		if (it == g_instances.end())
			return false;

		AnimeFilter *f = *it;
		ctx = f->context_;
		std::string cur_id;
		int order_mode = 0;
		{
			std::lock_guard<std::mutex> plock(f->params_mutex_);
			cur_id = f->morph_target_.active_camera_shot_id;
			order_mode = f->morph_target_.cam_beat_order;
		}
		CameraShot next_shot{};
		if (!f->pick_next_beat_shot(cur_id, order_mode, next_shot))
			return false;
		{
			std::lock_guard<std::mutex> plock(f->params_mutex_);
			f->start_camera_shot_locked(next_shot, -1.0f);
			persist_snapshot = f->morph_target_;
		}
	}

	if (ctx) {
		obs_data_t *s = obs_source_get_settings(ctx);
		if (s) {
			save_to_obs_data(persist_snapshot, s);
			obs_data_release(s);
		}
	}
	return true;
}

bool AnimeFilter::get_instance_beat_telemetry(void *handle, BeatTelemetry &out_tel, std::string &out_active_shot_id)
{
	std::lock_guard<std::mutex> lock(g_registry_mutex);
	auto it = std::find(g_instances.begin(), g_instances.end(), static_cast<AnimeFilter *>(handle));
	if (it == g_instances.end())
		return false;

	AnimeFilter *f = *it;
	out_tel = f->beat_detector_.telemetry();
	{
		std::lock_guard<std::mutex> plock(f->params_mutex_);
		out_active_shot_id = f->morph_target_.active_camera_shot_id;
	}
	return true;
}

bool AnimeFilter::reset_camera_to_wide(void *handle, bool persist_to_obs)
{
	CameraShot wide{};
	wide.id = "shot_wide";
	wide.name = L("全景机位", "Wide Shot");
	wide.pan_x = 0.0f;
	wide.pan_y = 0.0f;
	wide.zoom = 1.0f;
	wide.roll_deg = 0.0f;
	wide.parallax = 0.65f;
	wide.dof_rack = 0.0f;
	wide.handheld = 0.0f;
	{
		std::lock_guard<std::mutex> lock(g_registry_mutex);
		auto it = std::find(g_instances.begin(), g_instances.end(), static_cast<AnimeFilter *>(handle));
		if (it != g_instances.end()) {
			std::lock_guard<std::mutex> plock((*it)->params_mutex_);
			wide.parallax = (*it)->morph_target_.cam_parallax;
		}
	}
	return apply_camera_shot(handle, wide, persist_to_obs);
}

bool AnimeFilter::trigger_preset_transition_pulse(void *handle, float duration_override)
{
	std::lock_guard<std::mutex> lock(g_registry_mutex);
	auto it = std::find(g_instances.begin(), g_instances.end(), static_cast<AnimeFilter *>(handle));
	if (it == g_instances.end())
		return false;

	AnimeFilter *f = *it;
	std::lock_guard<std::mutex> plock(f->params_mutex_);
	if (!f->morph_target_.cam_enabled || !f->morph_target_.cam_sync_preset_transition)
		return false;
	if (f->cam_anim_t_ < 0.99f)
		return false;
	const float dur = (duration_override > 0.05f) ? duration_override : f->morph_target_.cam_transition_dur;
	f->preset_trans_dur_ = std::clamp(dur, 0.20f, 3.50f);
	f->preset_trans_style_ = std::clamp(f->morph_target_.cam_transition_style, 0, 5);
	f->preset_trans_t_ = 0.0f;
	++f->params_revision_;
	return true;
}

void *AnimeFilter::find_filter_on_source(obs_source_t *parent_source)
{
	if (!parent_source)
		return nullptr;
	std::lock_guard<std::mutex> lock(g_registry_mutex);
	for (AnimeFilter *f : g_instances) {
		if (obs_filter_get_parent(f->context_) == parent_source)
			return f;
	}
	return nullptr;
}

namespace {

void *find_nested_filter_recursive(obs_scene_t *scene, int depth)
{
	if (!scene || depth > 4)
		return nullptr;

	struct WalkCtx {
		void *found = nullptr;
		int depth = 0;
	} ctx{nullptr, depth};

	obs_scene_enum_items(
		scene,
		[](obs_scene_t *, obs_sceneitem_t *item, void *p) -> bool {
			auto *c = static_cast<WalkCtx *>(p);
			if (c->found)
				return false;
			obs_source_t *src = obs_sceneitem_get_source(item);
			if (!src || obs_source_removed(src))
				return true;
			if (void *direct = AnimeFilter::find_filter_on_source(src)) {
				c->found = direct;
				return false;
			}
			if (obs_scene_t *sub = obs_scene_from_source(src)) {
				if (void *nf = find_nested_filter_recursive(sub, c->depth + 1)) {
					c->found = nf;
					return false;
				}
			} else if (obs_scene_t *grp = obs_group_from_source(src)) {
				if (void *nf = find_nested_filter_recursive(grp, c->depth + 1)) {
					c->found = nf;
					return false;
				}
			}
			return true;
		},
		&ctx);
	return ctx.found;
}

} // namespace

void *AnimeFilter::find_filter_for_scene(obs_source_t *scene_src, bool *out_is_nested)
{
	if (out_is_nested)
		*out_is_nested = false;
	if (!scene_src)
		return nullptr;

	if (void *direct = find_filter_on_source(scene_src))
		return direct;

	obs_scene_t *scene = obs_scene_from_source(scene_src);
	if (!scene)
		return nullptr;

	if (void *nested = find_nested_filter_recursive(scene, 0)) {
		if (out_is_nested)
			*out_is_nested = true;
		return nested;
	}
	return nullptr;
}

void *AnimeFilter::attach_filter_to_scene(obs_source_t *scene_src, const FxParams *seed_params,
					  const FxParams *preset_params)
{
	if (!scene_src)
		return nullptr;
	if (void *existing = find_filter_on_source(scene_src))
		return existing;

	FxParams init = preset_params ? *preset_params : FxParams{};
	if (seed_params) {
		init.quality_tier = seed_params->quality_tier;
		init.morph_duration = seed_params->morph_duration;
		init.cam_parallax = seed_params->cam_parallax;
		init.cam_transition_style = seed_params->cam_transition_style;
		init.cam_transition_dur = seed_params->cam_transition_dur;
		init.cam_sync_preset_transition = seed_params->cam_sync_preset_transition;
		init.cam_beat_audio_source = seed_params->cam_beat_audio_source;
		init.cam_beat_group_size = seed_params->cam_beat_group_size;
		init.cam_beat_switch_groups = seed_params->cam_beat_switch_groups;
		init.cam_beat_sensitivity = seed_params->cam_beat_sensitivity;
		init.cam_beat_order = seed_params->cam_beat_order;

		// Auto-carry matching character & bypass source names that also exist in the target scene
		if (obs_scene_t *scene = obs_scene_from_source(scene_src)) {
			std::unordered_set<std::string> scene_names;
			obs_scene_enum_items(
				scene,
				[](obs_scene_t *, obs_sceneitem_t *item, void *p) -> bool {
					auto *names = static_cast<std::unordered_set<std::string> *>(p);
					if (obs_source_t *src = obs_sceneitem_get_source(item)) {
						if (const char *nm = obs_source_get_name(src); nm && nm[0])
							names->insert(nm);
					}
					return true;
				},
				&scene_names);

			auto intersect_list = [&](const std::string &raw) -> std::string {
				std::vector<std::string> kept;
				for (const auto &s : split_source_list(raw)) {
					if (scene_names.count(s) > 0)
						kept.push_back(s);
				}
				return join_source_list(kept);
			};

			init.character_sources = intersect_list(seed_params->character_sources);
			init.ui_bypass_sources = intersect_list(seed_params->ui_bypass_sources);
			init.blur_bypass_sources = intersect_list(seed_params->blur_bypass_sources);
			init.mosaic_sources = intersect_list(seed_params->mosaic_sources);
		}
	}

	obs_data_t *settings = obs_data_create();
	set_obs_defaults(settings);
	save_to_obs_data(init, settings);

	obs_source_t *flt = obs_source_create("rabbitfx_filter", obs_module_text("FilterName"), settings, nullptr);
	obs_data_release(settings);
	if (!flt)
		return nullptr;

	obs_source_filter_add(scene_src, flt);
	obs_source_release(flt);

	return find_filter_on_source(scene_src);
}

bool AnimeFilter::request_auto_adapt(void *handle, AutoAdaptCallback cb)
{
	std::lock_guard<std::mutex> lock(g_registry_mutex);
	auto it = std::find(g_instances.begin(), g_instances.end(), static_cast<AnimeFilter *>(handle));
	if (it == g_instances.end())
		return false;

	AnimeFilter *f = *it;
	{
		std::lock_guard<std::mutex> alock(f->auto_adapt_mutex_);
		f->auto_adapt_cb_ = std::move(cb);
	}
	f->auto_adapt_pending_.store(true, std::memory_order_release);
	return true;
}

obs_source_t *AnimeFilter::get_instance_parent_ref(void *handle)
{
	std::lock_guard<std::mutex> lock(g_registry_mutex);
	auto it = std::find(g_instances.begin(), g_instances.end(), static_cast<AnimeFilter *>(handle));
	if (it == g_instances.end())
		return nullptr;
	obs_source_t *parent = obs_filter_get_parent((*it)->context_);
	return parent ? obs_source_get_ref(parent) : nullptr;
}

} // namespace ovfx
