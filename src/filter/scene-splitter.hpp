/*
 * RabbitFX - OBS Scene Automatic Layer Splitter (Zero-Alloc Hot Path & Lazy VRAM Reclamation)
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include <graphics/graphics.h>
#include <obs.h>

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ovfx {

using FastStringSet = std::set<std::string, std::less<>>;
using FastBlurMap = std::map<std::string, float, std::less<>>;

struct SceneBucketTextures {
	gs_texture_t *bg = nullptr;
	gs_texture_t *bg_bypass = nullptr; // FX-exempt layers located below character
	gs_texture_t *character = nullptr;
	gs_texture_t *fg = nullptr;
	gs_texture_t *ui = nullptr;        // FX-exempt layers located above character

	bool is_scene_mode = false;
	bool has_bg = false;
	bool has_bg_bypass = false;
	bool has_character = false;
	bool has_fg = false;
	bool has_ui = false;
	bool bg_blur_handled = false; // True when BG global blur was baked per-item to honor blur-exempt layers
	bool fg_blur_handled = false; // True when FG global blur was baked per-item to honor blur-exempt layers
};

struct SceneItemSummary {
	std::string name;
	bool visible = true;
	bool is_group = false;
};

// Intercepts an OBS Scene's item list and renders each visible source ONCE
// into its semantic depth bucket (BG / Character / FG / UI Bypass), with:
// - Zero per-frame heap allocations (reusable vectors + transparent string_view lookups)
// - Lazy RT allocation & automatic 3-second idle VRAM reclamation
// - Cached uniform handles for per-layer bokeh & default draw effect
class SceneSplitter {
public:
	SceneSplitter() = default;
	~SceneSplitter();

	SceneSplitter(const SceneSplitter &) = delete;
	SceneSplitter &operator=(const SceneSplitter &) = delete;

	void destroy();

	static std::vector<SceneItemSummary> list_scene_items(obs_source_t *filter_context);

	bool capture_scene_buckets(obs_source_t *filter_context, uint32_t width, uint32_t height,
				   const FastStringSet &character_set, const FastStringSet &fx_bypass_set,
				   const FastStringSet &blur_bypass_set, const FastStringSet &mosaic_set,
				   const FastBlurMap &layer_blur_map, const FastBlurMap &layer_exposure_map,
				   const FastBlurMap &layer_mosaic_map, float global_selected_mosaic,
				   float global_bg_blur, float global_fg_blur, float bg_bokeh_boost,
				   float fg_bokeh_boost, int quality_tier, gs_effect_t *bokeh_eff,
				   SceneBucketTextures &out_buckets);

	bool capture_single_source(obs_source_t *filter_context, uint32_t width, uint32_t height,
				   SceneBucketTextures &out_buckets);

	// Called during zero-cost passthrough bypass so unused bucket RTs release VRAM after ~3 seconds
	void tick_passthrough_reclaim();

	// Read-only accessors for GPU BG/FG crossfade snapshots (must be called inside obs_enter_graphics())
	gs_texture_t *last_bg_texture() const { return bg_rt_.rt ? gs_texrender_get_texture(bg_rt_.rt) : nullptr; }
	gs_texture_t *last_fg_texture() const { return fg_rt_.rt ? gs_texrender_get_texture(fg_rt_.rt) : nullptr; }
	uint32_t last_scene_width() const { return last_scene_w_; }
	uint32_t last_scene_height() const { return last_scene_h_; }

private:
	static constexpr uint64_t kIdleReclaimFrames = 180;

	struct LazyRT {
		gs_texrender_t *rt = nullptr;
		uint64_t last_frame = 0;

		gs_texrender_t *acquire(uint64_t frame, enum gs_color_format fmt = GS_RGBA)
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

	void reclaim_idle_targets();
	void cache_bokeh_params(gs_effect_t *bokeh_eff);
	void sync_item_transform(obs_sceneitem_t *item, bool scene_resized);
	void clear_and_render_items(LazyRT &target_slot, uint32_t width, uint32_t height,
				    const std::vector<obs_sceneitem_t *> &items, bool scene_resized,
				    const FastStringSet &blur_bypass_set, const FastStringSet &mosaic_set,
				    const FastBlurMap &layer_blur_map, const FastBlurMap &layer_exposure_map,
				    const FastBlurMap &layer_mosaic_map, float global_selected_mosaic,
				    float fallback_global_blur, float bokeh_boost, int quality_tier,
				    gs_effect_t *bokeh_eff);
	void render_scene_item(obs_sceneitem_t *item, uint32_t canvas_w, uint32_t canvas_h,
			       bool force_normal_blend = false);
	void render_scene_item_with_bokeh(obs_sceneitem_t *item, uint32_t canvas_w, uint32_t canvas_h, float blur_px,
					  float exposure_ev, float mosaic_px, float bokeh_boost, int quality_tier,
					  gs_effect_t *bokeh_eff);
	void render_scene_item_with_exposure(obs_sceneitem_t *item, uint32_t canvas_w, uint32_t canvas_h,
					     float exposure_ev, float mosaic_px, gs_effect_t *bokeh_eff);
	void render_item_via_texrender(obs_sceneitem_t *item, obs_source_t *src, const obs_sceneitem_crop &crop,
				       uint32_t canvas_w, uint32_t canvas_h, bool force_normal_blend = false);

	LazyRT bg_rt_;
	LazyRT bg_bypass_rt_;
	LazyRT char_rt_;
	LazyRT fg_rt_;
	LazyRT ui_rt_;
	LazyRT item_rt_;
	LazyRT layer_src_rt_;
	LazyRT layer_pre_rt_;
	LazyRT layer_blur_rt_;

	// Reusable per-frame bucket scratch vectors (zero heap allocations per frame)
	std::vector<obs_sceneitem_t *> bg_items_;
	std::vector<obs_sceneitem_t *> bg_bypass_items_;
	std::vector<obs_sceneitem_t *> char_items_;
	std::vector<obs_sceneitem_t *> fg_items_;
	std::vector<obs_sceneitem_t *> ui_items_;

	// Cached shader uniform handles (zero strcmp per frame)
	gs_effect_t *cached_bokeh_eff_ = nullptr;
	gs_eparam_t *bokeh_p_image_ = nullptr;
	gs_eparam_t *bokeh_p_texel_size_ = nullptr;
	gs_eparam_t *bokeh_p_blur_radius_ = nullptr;
	gs_eparam_t *bokeh_p_bokeh_boost_ = nullptr;
	gs_eparam_t *bokeh_p_input_is_srgb_ = nullptr;
	gs_eparam_t *bokeh_p_layer_exposure_ev_ = nullptr;
	gs_eparam_t *bokeh_p_layer_mosaic_px_ = nullptr;
	gs_eparam_t *bokeh_p_cam_zero_oob_ = nullptr;
	gs_eparam_t *def_p_image_ = nullptr;

	std::unordered_map<int64_t, std::pair<uint32_t, uint32_t>> cached_item_sizes_;
	uint32_t last_scene_w_ = 0;
	uint32_t last_scene_h_ = 0;
	uint64_t frame_counter_ = 0;
};

} // namespace ovfx
