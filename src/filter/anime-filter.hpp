/*
 * RabbitFX - Core OBS Video Filter & Live Instance Registry (Zero-Alloc Hot Path & True Passthrough)
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include "beat-detector.hpp"
#include "fx-params.hpp"
#include "render-graph.hpp"
#include "scene-splitter.hpp"

#include <obs-module.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <random>
#include <string>
#include <vector>

namespace ovfx {

struct CameraShot;

struct FilterInstanceInfo {
	void *handle = nullptr;
	std::string parent_name;
	std::string filter_name;
	bool is_scene_mode = false;
	bool has_character_layer = false;
	float last_frame_ms = 0.0f;
	uint32_t width = 0;
	uint32_t height = 0;
};

class AnimeFilter {
public:
	static void register_source();

	// Thread-safe registry API for the synchronized Qt6 Workbench Dock
	static std::vector<FilterInstanceInfo> list_instances();
	static bool get_instance_params(void *handle, FxParams &out_params);
	static bool get_instance_info(void *handle, FilterInstanceInfo &out_info);
	static std::vector<SceneItemSummary> get_instance_scene_items(void *handle);
	static bool apply_params_to_instance(void *handle, const FxParams &params, bool morph,
					     bool persist_to_obs = true);
	// Updates layer bypass/blur/exposure targets on an active morph WITHOUT aborting or snapping morph_progress_
	static bool update_morph_target_layers(void *handle, const std::string &ui_bypass,
					       const std::string &blur_bypass, const std::string &layer_blurs,
					       const std::string &layer_exposures, bool persist_to_obs = true);
	// Captures current BG & FG textures for silky GPU linear-light layer crossfade right before swapping layers
	static bool snapshot_layers_for_crossfade(void *handle, float duration_sec);

	// Cinema 2.5D Camera Shot & Parallax Transition Controls (silky GPU motion curves)
	static bool apply_camera_shot(void *handle, const CameraShot &shot, bool persist_to_obs = true);
	static bool reset_camera_to_wide(void *handle, bool persist_to_obs = true);
	static bool trigger_preset_transition_pulse(void *handle, float duration_override = -1.0f);
	static bool trigger_next_beat_shot(void *handle);
	static bool get_instance_beat_telemetry(void *handle, BeatTelemetry &out_tel, std::string &out_active_shot_id);

	// Multi-scene lookup & 1-click attach helpers (call from UI thread)
	static void *find_filter_on_source(obs_source_t *parent_source);
	static void *find_filter_for_scene(obs_source_t *scene_src, bool *out_is_nested = nullptr);
	static void *attach_filter_to_scene(obs_source_t *scene_src, const FxParams *seed_params = nullptr,
					    const FxParams *preset_params = nullptr);

	using AutoAdaptCallback = std::function<void(const FxParams &adapted, const std::string &summary)>;
	static bool request_auto_adapt(void *handle, AutoAdaptCallback cb);

	// Returns an addref'd parent scene source pointer (caller MUST obs_source_release if non-null)
	static obs_source_t *get_instance_parent_ref(void *handle);

	// Optional UI notification hook when instances are created/destroyed/updated from OBS Properties
	using RegistryCallback = std::function<void()>;
	static void set_registry_changed_callback(RegistryCallback cb);

	// Internal OBS callbacks
	explicit AnimeFilter(obs_data_t *settings, obs_source_t *context);
	~AnimeFilter();

	void update(obs_data_t *settings);
	void video_tick(float seconds);
	void video_render(gs_effect_t *effect);
	obs_properties_t *get_properties();

	obs_source_t *context() const { return context_; }

private:
	void sync_from_settings(obs_data_t *settings);
	void refresh_render_caches_if_needed();
	void sync_beat_detector_if_dirty();
	void start_camera_shot_locked(const CameraShot &shot, float duration_override = -1.0f);
	bool pick_next_beat_shot(const std::string &current_id, int order_mode, CameraShot &out_shot);

	obs_source_t *context_ = nullptr;
	SceneSplitter splitter_;
	RenderGraph graph_;
	BeatDetector beat_detector_;
	std::atomic<bool> beat_config_dirty_{true};
	int beat_pingpong_dir_ = 1;
	std::vector<std::string> beat_recent_ids_;
	std::mt19937 beat_rng_{0x52465831u};

	mutable std::mutex params_mutex_;
	FxParams current_params_;
	FxParams morph_from_;
	FxParams morph_target_;
	float morph_progress_ = 1.0f;
	float morph_duration_ = 0.0f;
	uint64_t params_revision_ = 1;

	struct CamPose {
		float pan_x = 0.0f;
		float pan_y = 0.0f;
		float zoom = 1.0f;
		float roll_deg = 0.0f;
		float parallax = 0.65f;
		float dof_rack = 0.0f;
		float handheld = 0.0f;
		int motion_mode = 0;
		float motion_speed = 0.45f;
		float motion_amp = 0.35f;
	};
	CamPose cam_from_{};
	CamPose cam_target_{};
	float cam_anim_t_ = 1.0f;
	float cam_anim_dur_ = 0.0f;
	int cam_anim_style_ = 0;

	// Integrated-phase continuous camera motion state (zero jump on speed edit or shot cut!)
	float cam_motion_phase_ = 0.0f;
	float cam_motion_elapsed_ = 0.0f;
	float cam_out_cont_px_ = 0.0f;
	float cam_out_cont_py_ = 0.0f;
	float cam_out_cont_zm_ = 0.0f;
	float cam_out_cont_rl_ = 0.0f;

	float preset_trans_t_ = 1.0f;
	float preset_trans_dur_ = 0.0f;
	int preset_trans_style_ = 0;
	TransitionFxState live_trans_fx_{};

	// Render-thread snapshot & pre-parsed lookup caches (zero allocations during steady streaming!)
	FxParams render_params_;
	TransitionFxState render_trans_fx_{};
	bool render_has_active_trans_ = false;
	uint64_t render_revision_ = 0;
	std::string cached_char_str_;
	std::string cached_ui_str_;
	std::string cached_blur_bypass_str_;
	std::string cached_mosaic_str_;
	std::string cached_blur_str_;
	std::string cached_exposure_str_;
	std::string cached_layer_mosaic_str_;
	FastStringSet cached_char_set_;
	FastStringSet cached_ui_set_;
	FastStringSet cached_blur_bypass_set_;
	FastStringSet cached_mosaic_set_;
	FastBlurMap cached_blur_map_;
	FastBlurMap cached_exposure_map_;
	FastBlurMap cached_layer_mosaic_map_;
	bool cached_is_passthrough_ = false;

	float elapsed_sec_ = 0.0f;
	std::atomic<float> last_frame_ms_{0.0f};
	std::atomic<bool> last_is_scene_mode_{false};
	std::atomic<bool> last_has_character_{false};
	std::atomic<uint32_t> last_width_{0};
	std::atomic<uint32_t> last_height_{0};

	std::atomic<bool> auto_adapt_pending_{false};
	std::mutex auto_adapt_mutex_;
	AutoAdaptCallback auto_adapt_cb_;
};

} // namespace ovfx
