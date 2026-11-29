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
	if (p.master_strength <= 0.001f)
		return true;

	auto nz = [](float v) { return std::abs(v) > 0.001f; };
	if (nz(p.char_exposure) || nz(p.bg_exposure))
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
	next.layer_blur_overrides = cur.layer_blur_overrides;
	next.layer_exposure_overrides = cur.layer_exposure_overrides;
	next.quality_tier = cur.quality_tier;
	next.ab_compare_enabled = cur.ab_compare_enabled;
	next.ab_split_pos = cur.ab_split_pos;
	next.morph_duration = cur.morph_duration;
	next.active_preset_id = entry->id;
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
	++params_revision_;
}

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

	std::lock_guard<std::mutex> lock(params_mutex_);
	if (morph_progress_ < 1.0f) {
		if (morph_duration_ <= 0.001f) {
			morph_progress_ = 1.0f;
			current_params_ = morph_target_;
		} else {
			morph_progress_ = std::min(1.0f, morph_progress_ + seconds / morph_duration_);
			current_params_ = lerp_params(morph_from_, morph_target_, morph_progress_);
		}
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
	cached_is_passthrough_ =
		compute_is_passthrough(render_params_, !cached_blur_map_.empty() || !cached_exposure_map_.empty());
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

	// True zero-cost GPU/CPU bypass when reset to clean or master_strength == 0 (skip bypass during BG/FG crossfade!)
	if (cached_is_passthrough_ && !want_auto_adapt && !graph_.is_crossfading()) {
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
	const float global_bg_blur = p.depth_enabled ? p.bg_blur_radius : 0.0f;
	const float global_fg_blur = p.depth_enabled ? p.fg_blur_radius : 0.0f;
	bool split_ok = splitter_.capture_scene_buckets(context_, cx, cy, cached_char_set_, cached_ui_set_,
							cached_blur_bypass_set_, cached_blur_map_,
							cached_exposure_map_, global_bg_blur, global_fg_blur,
							p.bg_bokeh_boost, p.fg_bokeh_boost, p.quality_tier,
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

	float ms = graph_.render(buckets, cx, cy, p, elapsed_sec_);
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
			} else {
				f->current_params_ = params;
				f->morph_from_ = params;
				f->morph_target_ = params;
				f->morph_progress_ = 1.0f;
				f->morph_duration_ = 0.0f;
			}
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
