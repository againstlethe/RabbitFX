/*
 * RabbitFX - OBS Scene Automatic Layer Splitter (Zero-Alloc Hot Path & Lazy VRAM Reclamation)
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "scene-splitter.hpp"

#include <graphics/matrix4.h>
#include <graphics/vec2.h>
#include <graphics/vec4.h>

#include <algorithm>
#include <cmath>

namespace ovfx {

namespace {

// Exact OBS obs-scene.c premultiplied blend table (used when drawing item_rt_ texture)
void apply_premul_blend_mode(enum obs_blending_type mode)
{
	switch (mode) {
	case OBS_BLEND_ADDITIVE:
		gs_blend_op(GS_BLEND_OP_ADD);
		gs_blend_function_separate(GS_BLEND_ONE, GS_BLEND_ONE, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		break;
	case OBS_BLEND_SUBTRACT:
		gs_blend_op(GS_BLEND_OP_REVERSE_SUBTRACT);
		gs_blend_function_separate(GS_BLEND_ONE, GS_BLEND_ONE, GS_BLEND_ONE, GS_BLEND_ONE);
		break;
	case OBS_BLEND_SCREEN:
		gs_blend_op(GS_BLEND_OP_ADD);
		gs_blend_function_separate(GS_BLEND_ONE, GS_BLEND_INVSRCCOLOR, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		break;
	case OBS_BLEND_MULTIPLY:
		gs_blend_op(GS_BLEND_OP_ADD);
		gs_blend_function_separate(GS_BLEND_DSTCOLOR, GS_BLEND_INVSRCALPHA, GS_BLEND_DSTALPHA,
					   GS_BLEND_INVSRCALPHA);
		break;
	case OBS_BLEND_LIGHTEN:
		gs_blend_op(GS_BLEND_OP_MAX);
		gs_blend_function_separate(GS_BLEND_ONE, GS_BLEND_ONE, GS_BLEND_ONE, GS_BLEND_ONE);
		break;
	case OBS_BLEND_DARKEN:
		gs_blend_op(GS_BLEND_OP_MIN);
		gs_blend_function_separate(GS_BLEND_ONE, GS_BLEND_ONE, GS_BLEND_ONE, GS_BLEND_ONE);
		break;
	case OBS_BLEND_NORMAL:
	default:
		gs_blend_op(GS_BLEND_OP_ADD);
		gs_blend_function_separate(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		break;
	}
}

bool is_matrix_degenerate(const struct matrix4 &m)
{
	float len_x2 = m.x.x * m.x.x + m.x.y * m.x.y + m.x.z * m.x.z;
	float len_y2 = m.y.x * m.y.x + m.y.y * m.y.y + m.y.z * m.y.z;
	return len_x2 < 1e-10f || len_y2 < 1e-10f;
}

bool needs_texrender_for_item(obs_sceneitem_t *item, obs_source_t *src, const obs_sceneitem_crop &crop)
{
	if (crop.left > 0 || crop.right > 0 || crop.top > 0 || crop.bottom > 0)
		return true;
	if (obs_sceneitem_get_blending_mode(item) != OBS_BLEND_NORMAL)
		return true;
	if (obs_sceneitem_get_scale_filter(item) != OBS_SCALE_DISABLE)
		return true;
	if (src && obs_source_get_type(src) == OBS_SOURCE_TYPE_SCENE && !obs_sceneitem_is_group(item))
		return true;
	return false;
}

struct EnumListCtx {
	std::vector<SceneItemSummary> items;
};

bool enum_summary_cb(obs_scene_t *, obs_sceneitem_t *item, void *param)
{
	auto *ctx = static_cast<EnumListCtx *>(param);
	obs_source_t *src = obs_sceneitem_get_source(item);
	if (!src)
		return true;
	const char *name = obs_source_get_name(src);
	if (!name || !name[0])
		return true;

	SceneItemSummary s;
	s.name = name;
	s.visible = obs_sceneitem_visible(item);
	s.is_group = obs_sceneitem_is_group(item);
	ctx->items.push_back(std::move(s));
	return true;
}

struct BucketCollectCtx {
	const FastStringSet *char_set = nullptr;
	const FastStringSet *fx_bypass_set = nullptr;
	std::vector<obs_sceneitem_t *> *bg_items = nullptr;
	std::vector<obs_sceneitem_t *> *bg_bypass_items = nullptr;
	std::vector<obs_sceneitem_t *> *char_items = nullptr;
	std::vector<obs_sceneitem_t *> *fg_items = nullptr;
	std::vector<obs_sceneitem_t *> *ui_items = nullptr;
	bool seen_character = false;
};

bool collect_bucket_cb(obs_scene_t *, obs_sceneitem_t *item, void *param)
{
	if (!obs_sceneitem_visible(item))
		return true;

	auto *ctx = static_cast<BucketCollectCtx *>(param);
	obs_source_t *src = obs_sceneitem_get_source(item);
	if (!src || obs_source_removed(src))
		return true;

	const char *raw_name = obs_source_get_name(src);
	std::string_view name(raw_name ? raw_name : "");

	obs_sceneitem_addref(item);
	const bool is_fx_bypass = !ctx->fx_bypass_set->empty() && ctx->fx_bypass_set->find(name) != ctx->fx_bypass_set->end();
	if (is_fx_bypass) {
		if (!ctx->seen_character && !ctx->char_set->empty()) {
			ctx->bg_bypass_items->push_back(item);
		} else {
			ctx->ui_items->push_back(item);
		}
	} else if (!ctx->char_set->empty() && ctx->char_set->find(name) != ctx->char_set->end()) {
		ctx->char_items->push_back(item);
		ctx->seen_character = true;
	} else if (!ctx->seen_character) {
		ctx->bg_items->push_back(item);
	} else {
		ctx->fg_items->push_back(item);
	}
	return true;
}

bool items_have_any_in_set(const std::vector<obs_sceneitem_t *> &items, const FastStringSet &set)
{
	if (set.empty() || items.empty())
		return false;
	for (obs_sceneitem_t *item : items) {
		obs_source_t *src = obs_sceneitem_get_source(item);
		const char *nm = src ? obs_source_get_name(src) : nullptr;
		if (nm && nm[0] && set.find(std::string_view(nm)) != set.end())
			return true;
	}
	return false;
}

bool items_have_any_mosaic(const std::vector<obs_sceneitem_t *> &items, const FastStringSet &mosaic_set,
			   const FastBlurMap &layer_mosaic_map, float global_selected_mosaic)
{
	if (items.empty())
		return false;
	const bool check_set = (global_selected_mosaic > 0.5f) && !mosaic_set.empty();
	if (!check_set && layer_mosaic_map.empty())
		return false;
	for (obs_sceneitem_t *item : items) {
		obs_source_t *src = obs_sceneitem_get_source(item);
		const char *nm = src ? obs_source_get_name(src) : nullptr;
		if (!nm || !nm[0])
			continue;
		std::string_view sv(nm);
		if (check_set && mosaic_set.find(sv) != mosaic_set.end())
			return true;
		if (!layer_mosaic_map.empty()) {
			auto it = layer_mosaic_map.find(sv);
			if (it != layer_mosaic_map.end() && it->second > 0.5f)
				return true;
		}
	}
	return false;
}

struct SyncChildrenCtx {
	SceneSplitter *splitter;
	bool scene_resized;
};

} // namespace

SceneSplitter::~SceneSplitter()
{
	destroy();
}

void SceneSplitter::destroy()
{
	bg_rt_.destroy();
	bg_bypass_rt_.destroy();
	char_rt_.destroy();
	fg_rt_.destroy();
	ui_rt_.destroy();
	item_rt_.destroy();
	layer_src_rt_.destroy();
	layer_pre_rt_.destroy();
	layer_blur_rt_.destroy();

	cached_bokeh_eff_ = nullptr;
	bokeh_p_image_ = nullptr;
	bokeh_p_texel_size_ = nullptr;
	bokeh_p_blur_radius_ = nullptr;
	bokeh_p_bokeh_boost_ = nullptr;
	bokeh_p_input_is_srgb_ = nullptr;
	bokeh_p_layer_exposure_ev_ = nullptr;
	bokeh_p_layer_mosaic_px_ = nullptr;
	bokeh_p_cam_zero_oob_ = nullptr;
	def_p_image_ = nullptr;

	cached_item_sizes_.clear();
	last_scene_w_ = 0;
	last_scene_h_ = 0;
}

void SceneSplitter::reclaim_idle_targets()
{
	bg_rt_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	bg_bypass_rt_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	char_rt_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	fg_rt_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	ui_rt_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	item_rt_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	layer_src_rt_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	layer_pre_rt_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
	layer_blur_rt_.reclaim_if_idle(frame_counter_, kIdleReclaimFrames);
}

void SceneSplitter::tick_passthrough_reclaim()
{
	++frame_counter_;
	if ((frame_counter_ % 60) == 0) {
		reclaim_idle_targets();
	}
}

void SceneSplitter::cache_bokeh_params(gs_effect_t *bokeh_eff)
{
	if (bokeh_eff && bokeh_eff != cached_bokeh_eff_) {
		cached_bokeh_eff_ = bokeh_eff;
		bokeh_p_image_ = gs_effect_get_param_by_name(bokeh_eff, "image");
		bokeh_p_texel_size_ = gs_effect_get_param_by_name(bokeh_eff, "texel_size");
		bokeh_p_blur_radius_ = gs_effect_get_param_by_name(bokeh_eff, "blur_radius");
		bokeh_p_bokeh_boost_ = gs_effect_get_param_by_name(bokeh_eff, "bokeh_boost");
		bokeh_p_input_is_srgb_ = gs_effect_get_param_by_name(bokeh_eff, "input_is_srgb");
		bokeh_p_layer_exposure_ev_ = gs_effect_get_param_by_name(bokeh_eff, "layer_exposure_ev");
		bokeh_p_layer_mosaic_px_ = gs_effect_get_param_by_name(bokeh_eff, "layer_mosaic_px");
		bokeh_p_cam_zero_oob_ = gs_effect_get_param_by_name(bokeh_eff, "cam_zero_oob");
	}
	if (!def_p_image_) {
		gs_effect_t *def_eff = obs_get_base_effect(OBS_EFFECT_DEFAULT);
		if (def_eff)
			def_p_image_ = gs_effect_get_param_by_name(def_eff, "image");
	}
}

std::vector<SceneItemSummary> SceneSplitter::list_scene_items(obs_source_t *filter_context)
{
	EnumListCtx ctx;
	if (!filter_context)
		return ctx.items;

	obs_source_t *parent = obs_filter_get_parent(filter_context);
	if (!parent)
		return ctx.items;

	obs_scene_t *scene = obs_scene_from_source(parent);
	if (!scene)
		return ctx.items;

	obs_scene_enum_items(scene, enum_summary_cb, &ctx);
	return ctx.items;
}

void SceneSplitter::sync_item_transform(obs_sceneitem_t *item, bool scene_resized)
{
	if (!item)
		return;

	obs_source_t *src = obs_sceneitem_get_source(item);
	if (!src || obs_source_removed(src))
		return;

	if (obs_sceneitem_is_group(item)) {
		SyncChildrenCtx child_ctx{this, scene_resized};
		obs_sceneitem_group_enum_items(
			item,
			[](obs_scene_t *, obs_sceneitem_t *child, void *p) -> bool {
				auto *c = static_cast<SyncChildrenCtx *>(p);
				c->splitter->sync_item_transform(child, c->scene_resized);
				return true;
			},
			&child_ctx);
	}

	obs_sceneitem_force_update_transform(item);

	uint32_t sw = obs_source_get_width(src);
	uint32_t sh = obs_source_get_height(src);
	int64_t id = obs_sceneitem_get_id(item);

	auto it = cached_item_sizes_.find(id);
	bool size_changed = (it == cached_item_sizes_.end()) || (it->second.first != sw) || (it->second.second != sh);

	struct matrix4 draw_xf;
	obs_sceneitem_get_draw_transform(item, &draw_xf);
	bool degen = (sw > 0 && sh > 0) && is_matrix_degenerate(draw_xf);

	if (size_changed || scene_resized || degen) {
		if (cached_item_sizes_.size() > 128 && it == cached_item_sizes_.end()) {
			cached_item_sizes_.clear();
		}
		cached_item_sizes_[id] = {sw, sh};
		if (sw > 0 && sh > 0) {
			struct obs_transform_info info = {};
			obs_sceneitem_get_info2(item, &info);
			obs_sceneitem_set_info2(item, &info);
			obs_sceneitem_force_update_transform(item);
		}
	}
}

void SceneSplitter::render_item_via_texrender(obs_sceneitem_t *item, obs_source_t *src, const obs_sceneitem_crop &crop,
					      uint32_t canvas_w, uint32_t canvas_h, bool force_normal_blend)
{
	uint32_t width = obs_source_get_width(src);
	uint32_t height = obs_source_get_height(src);
	if (!width || !height)
		return;

	uint32_t total_h_crop = static_cast<uint32_t>(std::max(0, crop.left) + std::max(0, crop.right));
	uint32_t total_v_crop = static_cast<uint32_t>(std::max(0, crop.top) + std::max(0, crop.bottom));
	if (total_h_crop >= width || total_v_crop >= height)
		return;

	uint32_t cx = width - total_h_crop;
	uint32_t cy = height - total_v_crop;

	gs_texrender_t *irt = item_rt_.acquire(frame_counter_);
	if (!irt)
		return;

	gs_texrender_reset(irt);
	if (gs_texrender_begin(irt, cx, cy)) {
		struct vec4 clear_color;
		vec4_zero(&clear_color);
		gs_clear(GS_CLEAR_COLOR, &clear_color, 0.0f, 0);
		gs_ortho(0.0f, static_cast<float>(width), 0.0f, static_cast<float>(height), -100.0f, 100.0f);

		gs_blend_state_push();
		gs_reset_blend_state();
		gs_enable_blending(true);
		gs_enable_depth_test(false);
		gs_set_cull_mode(GS_NEITHER);

		gs_matrix_push();
		gs_matrix_scale3f(static_cast<float>(width) / static_cast<float>(cx),
				  static_cast<float>(height) / static_cast<float>(cy), 1.0f);
		gs_matrix_translate3f(-static_cast<float>(crop.left), -static_cast<float>(crop.top), 0.0f);
		obs_source_video_render(src);
		gs_matrix_pop();

		gs_blend_state_pop();
		gs_texrender_end(irt);
	}

	gs_texture_t *tex = gs_texrender_get_texture(irt);
	if (!tex)
		return;

	struct matrix4 draw_xf;
	obs_sceneitem_get_draw_transform(item, &draw_xf);

	gs_effect_t *def_eff = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	if (!def_p_image_ && def_eff)
		def_p_image_ = gs_effect_get_param_by_name(def_eff, "image");

	gs_set_viewport(0, 0, canvas_w, canvas_h);
	gs_ortho(0.0f, static_cast<float>(canvas_w), 0.0f, static_cast<float>(canvas_h), -100.0f, 100.0f);
	gs_enable_depth_test(false);
	gs_set_cull_mode(GS_NEITHER);
	gs_enable_blending(true);

	gs_blend_state_push();
	apply_premul_blend_mode(force_normal_blend ? OBS_BLEND_NORMAL : obs_sceneitem_get_blending_mode(item));

	gs_matrix_push();
	gs_matrix_identity();
	gs_matrix_mul(&draw_xf);
	while (gs_effect_loop(def_eff, "Draw")) {
		gs_effect_set_texture(def_p_image_, tex);
		obs_source_draw(tex, 0, 0, 0, 0, 0);
	}
	gs_matrix_pop();
	gs_blend_state_pop();
}

void SceneSplitter::render_scene_item(obs_sceneitem_t *item, uint32_t canvas_w, uint32_t canvas_h,
				      bool force_normal_blend)
{
	if (!item || !obs_sceneitem_visible(item))
		return;

	obs_source_t *src = obs_sceneitem_get_source(item);
	if (!src || obs_source_removed(src))
		return;

	struct obs_sceneitem_crop crop = {};
	obs_sceneitem_get_crop(item, &crop);

	gs_viewport_push();
	gs_projection_push();
	gs_matrix_push();
	gs_blend_state_push();

	gs_set_viewport(0, 0, canvas_w, canvas_h);
	gs_ortho(0.0f, static_cast<float>(canvas_w), 0.0f, static_cast<float>(canvas_h), -100.0f, 100.0f);
	gs_matrix_identity();
	gs_enable_depth_test(false);
	gs_set_cull_mode(GS_NEITHER);
	gs_enable_blending(true);
	gs_reset_blend_state();

	const bool use_rt = needs_texrender_for_item(item, src, crop);
	if (use_rt && obs_source_get_width(src) > 0 && obs_source_get_height(src) > 0) {
		render_item_via_texrender(item, src, crop, canvas_w, canvas_h, force_normal_blend);
	} else {
		struct matrix4 draw_xf;
		obs_sceneitem_get_draw_transform(item, &draw_xf);
		gs_matrix_mul(&draw_xf);
		obs_source_video_render(src);
	}

	gs_blend_state_pop();
	gs_matrix_pop();
	gs_projection_pop();
	gs_viewport_pop();
}

void SceneSplitter::render_scene_item_with_exposure(obs_sceneitem_t *item, uint32_t canvas_w, uint32_t canvas_h,
						    float exposure_ev, float mosaic_px, gs_effect_t *bokeh_eff)
{
	cache_bokeh_params(bokeh_eff);

	gs_texrender_t *src_rt = layer_src_rt_.acquire(frame_counter_);
	if (!src_rt)
		return;

	// 1. Render this single item cleanly into an isolated full-canvas transparent target
	gs_texrender_reset(src_rt);
	if (!gs_texrender_begin(src_rt, canvas_w, canvas_h))
		return;
	struct vec4 clear_color;
	vec4_zero(&clear_color);
	gs_clear(GS_CLEAR_COLOR, &clear_color, 0.0f, 0);
	gs_ortho(0.0f, static_cast<float>(canvas_w), 0.0f, static_cast<float>(canvas_h), -100.0f, 100.0f);
	render_scene_item(item, canvas_w, canvas_h, true);
	gs_texrender_end(src_rt);

	gs_texture_t *src_tex = gs_texrender_get_texture(src_rt);
	if (!src_tex)
		return;

	// 2. Apply physical linear exposure and/or crisp anti-flicker square mosaic in a single pass onto the bucket RT
	gs_viewport_push();
	gs_projection_push();
	gs_matrix_push();
	gs_blend_state_push();

	gs_set_viewport(0, 0, canvas_w, canvas_h);
	gs_ortho(0.0f, static_cast<float>(canvas_w), 0.0f, static_cast<float>(canvas_h), -100.0f, 100.0f);
	gs_matrix_identity();
	gs_enable_depth_test(false);
	gs_set_cull_mode(GS_NEITHER);
	gs_enable_blending(true);
	apply_premul_blend_mode(obs_sceneitem_get_blending_mode(item));

	if (bokeh_p_image_)
		gs_effect_set_texture(bokeh_p_image_, src_tex);
	if (bokeh_p_texel_size_) {
		struct vec2 ts;
		vec2_set(&ts, 1.0f / static_cast<float>(canvas_w), 1.0f / static_cast<float>(canvas_h));
		gs_effect_set_vec2(bokeh_p_texel_size_, &ts);
	}
	if (bokeh_p_layer_exposure_ev_)
		gs_effect_set_float(bokeh_p_layer_exposure_ev_, exposure_ev);
	if (bokeh_p_layer_mosaic_px_) {
		const float res_scale = static_cast<float>(canvas_h) / 1080.0f;
		gs_effect_set_float(bokeh_p_layer_mosaic_px_, (mosaic_px > 0.5f) ? (mosaic_px * res_scale) : 0.0f);
	}

	while (gs_effect_loop(bokeh_eff, "LayerExposure")) {
		gs_draw_sprite(nullptr, 0, canvas_w, canvas_h);
	}

	if (bokeh_p_layer_mosaic_px_)
		gs_effect_set_float(bokeh_p_layer_mosaic_px_, 0.0f);

	gs_blend_state_pop();
	gs_matrix_pop();
	gs_projection_pop();
	gs_viewport_pop();
}

void SceneSplitter::render_scene_item_with_bokeh(obs_sceneitem_t *item, uint32_t canvas_w, uint32_t canvas_h,
						 float blur_px, float exposure_ev, float mosaic_px, float bokeh_boost,
						 int quality_tier, gs_effect_t *bokeh_eff)
{
	cache_bokeh_params(bokeh_eff);

	gs_texrender_t *src_rt = layer_src_rt_.acquire(frame_counter_);
	gs_texrender_t *blur_rt = layer_blur_rt_.acquire(frame_counter_);
	if (!src_rt || !blur_rt)
		return;

	// 1. Render this single item cleanly into an isolated full-canvas transparent target
	gs_texrender_reset(src_rt);
	if (!gs_texrender_begin(src_rt, canvas_w, canvas_h))
		return;
	struct vec4 clear_color;
	vec4_zero(&clear_color);
	gs_clear(GS_CLEAR_COLOR, &clear_color, 0.0f, 0);
	gs_ortho(0.0f, static_cast<float>(canvas_w), 0.0f, static_cast<float>(canvas_h), -100.0f, 100.0f);
	render_scene_item(item, canvas_w, canvas_h, true);
	gs_texrender_end(src_rt);

	gs_texture_t *src_tex = gs_texrender_get_texture(src_rt);
	if (!src_tex)
		return;

	// 2. 2-Stage Photographic Circular Iris Aperture Blur (anti-aliased pre-smooth + 19/37-tap hex iris!)
	const uint32_t div = (quality_tier < 2 || blur_px >= 6.0f) ? 2u : 1u;
	const uint32_t bw = std::max(canvas_w / div, 2u);
	const uint32_t bh = std::max(canvas_h / div, 2u);
	const float res_scale = static_cast<float>(canvas_h) / 1080.0f;
	const float eff_radius = (blur_px * res_scale) / static_cast<float>(div);
	const char *tech = (quality_tier == 0) ? "BokehLayer16" : "BokehLayer32";

	gs_texture_t *iris_in = src_tex;
	bool iris_in_srgb = true;
	if (blur_px >= 2.2f) {
		gs_texrender_t *pre_rt = layer_pre_rt_.acquire(frame_counter_, GS_RGBA16F);
		if (pre_rt) {
			gs_texrender_reset(pre_rt);
			if (gs_texrender_begin(pre_rt, bw, bh)) {
				gs_ortho(0.0f, static_cast<float>(bw), 0.0f, static_cast<float>(bh), -100.0f, 100.0f);
				gs_blend_state_push();
				gs_enable_blending(false);
				gs_enable_depth_test(false);
				gs_set_cull_mode(GS_NEITHER);
				if (bokeh_p_image_)
					gs_effect_set_texture(bokeh_p_image_, src_tex);
				if (bokeh_p_texel_size_) {
					struct vec2 ts;
					vec2_set(&ts, 1.0f / static_cast<float>(bw), 1.0f / static_cast<float>(bh));
					gs_effect_set_vec2(bokeh_p_texel_size_, &ts);
				}
				if (bokeh_p_cam_zero_oob_)
					gs_effect_set_float(bokeh_p_cam_zero_oob_, 0.0f);
				while (gs_effect_loop(bokeh_eff, "IrisLayerPre")) {
					gs_draw_sprite(nullptr, 0, bw, bh);
				}
				gs_blend_state_pop();
				gs_texrender_end(pre_rt);
				if (gs_texture_t *ptex = gs_texrender_get_texture(pre_rt)) {
					iris_in = ptex;
					iris_in_srgb = false;
				}
			}
		}
	}

	gs_texrender_reset(blur_rt);
	if (!gs_texrender_begin(blur_rt, bw, bh))
		return;
	gs_ortho(0.0f, static_cast<float>(bw), 0.0f, static_cast<float>(bh), -100.0f, 100.0f);
	gs_blend_state_push();
	gs_enable_blending(false);
	gs_enable_depth_test(false);
	gs_set_cull_mode(GS_NEITHER);

	if (bokeh_p_image_)
		gs_effect_set_texture(bokeh_p_image_, iris_in);
	if (bokeh_p_texel_size_) {
		struct vec2 ts;
		vec2_set(&ts, 1.0f / static_cast<float>(bw), 1.0f / static_cast<float>(bh));
		gs_effect_set_vec2(bokeh_p_texel_size_, &ts);
	}
	if (bokeh_p_blur_radius_)
		gs_effect_set_float(bokeh_p_blur_radius_, eff_radius);
	if (bokeh_p_bokeh_boost_)
		gs_effect_set_float(bokeh_p_bokeh_boost_, bokeh_boost);
	if (bokeh_p_input_is_srgb_)
		gs_effect_set_float(bokeh_p_input_is_srgb_, iris_in_srgb ? 1.0f : 0.0f);
	if (bokeh_p_layer_exposure_ev_)
		gs_effect_set_float(bokeh_p_layer_exposure_ev_, exposure_ev);
	if (bokeh_p_layer_mosaic_px_) {
		gs_effect_set_float(bokeh_p_layer_mosaic_px_,
				    (mosaic_px > 0.5f) ? ((mosaic_px * res_scale) / static_cast<float>(div)) : 0.0f);
	}
	if (bokeh_p_cam_zero_oob_)
		gs_effect_set_float(bokeh_p_cam_zero_oob_, 0.0f);

	while (gs_effect_loop(bokeh_eff, tech)) {
		gs_draw_sprite(nullptr, 0, bw, bh);
	}
	if (bokeh_p_layer_mosaic_px_)
		gs_effect_set_float(bokeh_p_layer_mosaic_px_, 0.0f);
	gs_blend_state_pop();
	gs_texrender_end(blur_rt);

	gs_texture_t *blurred_tex = gs_texrender_get_texture(blur_rt);
	if (!blurred_tex)
		return;

	// 3. Composite blurred premultiplied layer onto outer bucket RT honoring the item's OBS blend mode
	gs_effect_t *def_eff = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	if (!def_p_image_ && def_eff)
		def_p_image_ = gs_effect_get_param_by_name(def_eff, "image");

	gs_viewport_push();
	gs_projection_push();
	gs_matrix_push();
	gs_blend_state_push();

	gs_set_viewport(0, 0, canvas_w, canvas_h);
	gs_ortho(0.0f, static_cast<float>(canvas_w), 0.0f, static_cast<float>(canvas_h), -100.0f, 100.0f);
	gs_matrix_identity();
	gs_enable_depth_test(false);
	gs_set_cull_mode(GS_NEITHER);
	gs_enable_blending(true);
	apply_premul_blend_mode(obs_sceneitem_get_blending_mode(item));

	while (gs_effect_loop(def_eff, "Draw")) {
		gs_effect_set_texture(def_p_image_, blurred_tex);
		gs_draw_sprite(blurred_tex, 0, canvas_w, canvas_h);
	}

	gs_blend_state_pop();
	gs_matrix_pop();
	gs_projection_pop();
	gs_viewport_pop();
}

void SceneSplitter::clear_and_render_items(LazyRT &target_slot, uint32_t width, uint32_t height,
					   const std::vector<obs_sceneitem_t *> &items, bool scene_resized,
					   const FastStringSet &blur_bypass_set, const FastStringSet &mosaic_set,
					   const FastBlurMap &layer_blur_map, const FastBlurMap &layer_exposure_map,
					   const FastBlurMap &layer_mosaic_map, float global_selected_mosaic,
					   float fallback_global_blur, float bokeh_boost, int quality_tier,
					   gs_effect_t *bokeh_eff)
{
	for (obs_sceneitem_t *item : items) {
		sync_item_transform(item, scene_resized);
	}

	gs_texrender_t *target = target_slot.acquire(frame_counter_);
	if (!target)
		return;

	gs_texrender_reset(target);
	if (!gs_texrender_begin(target, width, height))
		return;

	struct vec4 clear_color;
	vec4_zero(&clear_color);
	gs_clear(GS_CLEAR_COLOR, &clear_color, 0.0f, 0);
	gs_ortho(0.0f, static_cast<float>(width), 0.0f, static_cast<float>(height), -100.0f, 100.0f);

	for (obs_sceneitem_t *item : items) {
		obs_source_t *src = obs_sceneitem_get_source(item);
		const char *nm = src ? obs_source_get_name(src) : nullptr;
		std::string_view sv(nm ? nm : "");

		const bool is_blur_exempt =
			!sv.empty() && !blur_bypass_set.empty() && blur_bypass_set.find(sv) != blur_bypass_set.end();

		float eff_mosaic = 0.0f;
		if (!sv.empty()) {
			if (!layer_mosaic_map.empty()) {
				auto mit = layer_mosaic_map.find(sv);
				if (mit != layer_mosaic_map.end() && mit->second > 0.5f)
					eff_mosaic = mit->second;
			}
			if (eff_mosaic <= 0.5f && global_selected_mosaic > 0.5f && !mosaic_set.empty() &&
			    mosaic_set.find(sv) != mosaic_set.end()) {
				eff_mosaic = global_selected_mosaic;
			}
		}

		float eff_blur = 0.0f;
		if (!is_blur_exempt && bokeh_eff) {
			float custom_blur = 0.0f;
			if (!sv.empty() && !layer_blur_map.empty()) {
				auto it = layer_blur_map.find(sv);
				if (it != layer_blur_map.end())
					custom_blur = it->second;
			}
			// Keep mosaic'd layers crisp against global BG/FG bokeh unless user explicitly added per-layer blur
			eff_blur = (custom_blur > 0.05f) ? custom_blur
							 : ((eff_mosaic > 0.5f) ? 0.0f : fallback_global_blur);
		}

		float eff_exposure = 0.0f;
		if (!sv.empty() && !layer_exposure_map.empty()) {
			auto eit = layer_exposure_map.find(sv);
			if (eit != layer_exposure_map.end())
				eff_exposure = eit->second;
		}

		if (eff_blur > 0.05f && bokeh_eff) {
			render_scene_item_with_bokeh(item, width, height, eff_blur, eff_exposure, eff_mosaic,
						     bokeh_boost, quality_tier, bokeh_eff);
		} else if ((std::abs(eff_exposure) > 0.005f || eff_mosaic > 0.5f) && bokeh_eff) {
			render_scene_item_with_exposure(item, width, height, eff_exposure, eff_mosaic, bokeh_eff);
		} else {
			render_scene_item(item, width, height);
		}
	}

	gs_texrender_end(target);
}

bool SceneSplitter::capture_scene_buckets(obs_source_t *filter_context, uint32_t width, uint32_t height,
					  const FastStringSet &character_set, const FastStringSet &fx_bypass_set,
					  const FastStringSet &blur_bypass_set, const FastStringSet &mosaic_set,
					  const FastBlurMap &layer_blur_map, const FastBlurMap &layer_exposure_map,
					  const FastBlurMap &layer_mosaic_map, float global_selected_mosaic,
					  float global_bg_blur, float global_fg_blur, float bg_bokeh_boost,
					  float fg_bokeh_boost, int quality_tier, gs_effect_t *bokeh_eff,
					  SceneBucketTextures &out_buckets)
{
	out_buckets = {};
	if (!filter_context || width == 0 || height == 0)
		return false;

	obs_source_t *parent = obs_filter_get_parent(filter_context);
	obs_source_t *target = obs_filter_get_target(filter_context);
	if (!parent || !target)
		return false;

	obs_scene_t *scene = obs_scene_from_source(parent);
	if (!scene || target != parent)
		return false;

	++frame_counter_;

	const bool scene_resized = (width != last_scene_w_ || height != last_scene_h_);
	last_scene_w_ = width;
	last_scene_h_ = height;

	obs_scene_prune_sources(scene);

	bg_items_.clear();
	bg_bypass_items_.clear();
	char_items_.clear();
	fg_items_.clear();
	ui_items_.clear();

	BucketCollectCtx ctx;
	ctx.char_set = &character_set;
	ctx.fx_bypass_set = &fx_bypass_set;
	ctx.bg_items = &bg_items_;
	ctx.bg_bypass_items = &bg_bypass_items_;
	ctx.char_items = &char_items_;
	ctx.fg_items = &fg_items_;
	ctx.ui_items = &ui_items_;

	obs_scene_enum_items(scene, collect_bucket_cb, &ctx);

	out_buckets.is_scene_mode = true;
	const bool has_char = !char_items_.empty();

	if (!bg_items_.empty()) {
		const bool bg_has_exempt = items_have_any_in_set(bg_items_, blur_bypass_set);
		const bool bg_has_mosaic =
			items_have_any_mosaic(bg_items_, mosaic_set, layer_mosaic_map, global_selected_mosaic);
		const bool bake_bg_blur =
			(bg_has_exempt || bg_has_mosaic) && has_char && global_bg_blur > 0.05f && bokeh_eff != nullptr;
		clear_and_render_items(bg_rt_, width, height, bg_items_, scene_resized, blur_bypass_set, mosaic_set,
				       layer_blur_map, layer_exposure_map, layer_mosaic_map, global_selected_mosaic,
				       bake_bg_blur ? global_bg_blur : 0.0f, bg_bokeh_boost, quality_tier, bokeh_eff);
		out_buckets.bg = bg_rt_.rt ? gs_texrender_get_texture(bg_rt_.rt) : nullptr;
		out_buckets.has_bg = (out_buckets.bg != nullptr);
		out_buckets.bg_blur_handled = bake_bg_blur;
	}

	if (!bg_bypass_items_.empty()) {
		const float eff_bg_blur = (has_char && global_bg_blur > 0.05f) ? global_bg_blur : 0.0f;
		clear_and_render_items(bg_bypass_rt_, width, height, bg_bypass_items_, scene_resized, blur_bypass_set,
				       mosaic_set, layer_blur_map, layer_exposure_map, layer_mosaic_map,
				       global_selected_mosaic, eff_bg_blur, bg_bokeh_boost, quality_tier, bokeh_eff);
		out_buckets.bg_bypass = bg_bypass_rt_.rt ? gs_texrender_get_texture(bg_bypass_rt_.rt) : nullptr;
		out_buckets.has_bg_bypass = (out_buckets.bg_bypass != nullptr);
	}

	if (!char_items_.empty()) {
		clear_and_render_items(char_rt_, width, height, char_items_, scene_resized, blur_bypass_set, mosaic_set,
				       layer_blur_map, layer_exposure_map, layer_mosaic_map, global_selected_mosaic,
				       0.0f, bg_bokeh_boost, quality_tier, bokeh_eff);
		out_buckets.character = char_rt_.rt ? gs_texrender_get_texture(char_rt_.rt) : nullptr;
		out_buckets.has_character = (out_buckets.character != nullptr);
	}

	if (!fg_items_.empty()) {
		const bool fg_has_exempt = items_have_any_in_set(fg_items_, blur_bypass_set);
		const bool fg_has_mosaic =
			items_have_any_mosaic(fg_items_, mosaic_set, layer_mosaic_map, global_selected_mosaic);
		const bool bake_fg_blur = (fg_has_exempt || fg_has_mosaic) && global_fg_blur > 0.05f && bokeh_eff != nullptr;
		clear_and_render_items(fg_rt_, width, height, fg_items_, scene_resized, blur_bypass_set, mosaic_set,
				       layer_blur_map, layer_exposure_map, layer_mosaic_map, global_selected_mosaic,
				       bake_fg_blur ? global_fg_blur : 0.0f, fg_bokeh_boost, quality_tier, bokeh_eff);
		out_buckets.fg = fg_rt_.rt ? gs_texrender_get_texture(fg_rt_.rt) : nullptr;
		out_buckets.has_fg = (out_buckets.fg != nullptr);
		out_buckets.fg_blur_handled = bake_fg_blur;
	}

	if (!ui_items_.empty()) {
		// FX-exempt layers above character skip all color/lighting/warp FX;
		// if NOT also marked blur-exempt, they can still receive global FG blur, per-layer blur, or per-layer mosaic!
		const float eff_ui_blur = (global_fg_blur > 0.05f) ? global_fg_blur : 0.0f;
		clear_and_render_items(ui_rt_, width, height, ui_items_, scene_resized, blur_bypass_set, mosaic_set,
				       layer_blur_map, layer_exposure_map, layer_mosaic_map, global_selected_mosaic,
				       eff_ui_blur, fg_bokeh_boost, quality_tier, bokeh_eff);
		out_buckets.ui = ui_rt_.rt ? gs_texrender_get_texture(ui_rt_.rt) : nullptr;
		out_buckets.has_ui = (out_buckets.ui != nullptr);
	}

	for (obs_sceneitem_t *it : bg_items_)
		obs_sceneitem_release(it);
	for (obs_sceneitem_t *it : bg_bypass_items_)
		obs_sceneitem_release(it);
	for (obs_sceneitem_t *it : char_items_)
		obs_sceneitem_release(it);
	for (obs_sceneitem_t *it : fg_items_)
		obs_sceneitem_release(it);
	for (obs_sceneitem_t *it : ui_items_)
		obs_sceneitem_release(it);

	if ((frame_counter_ % 60) == 0) {
		reclaim_idle_targets();
	}

	return true;
}

bool SceneSplitter::capture_single_source(obs_source_t *filter_context, uint32_t width, uint32_t height,
					  SceneBucketTextures &out_buckets)
{
	out_buckets = {};
	if (!filter_context || width == 0 || height == 0)
		return false;

	obs_source_t *target = obs_filter_get_target(filter_context);
	if (!target)
		return false;

	++frame_counter_;

	gs_texrender_t *crt = char_rt_.acquire(frame_counter_);
	if (!crt)
		return false;

	gs_texrender_reset(crt);
	if (!gs_texrender_begin(crt, width, height))
		return false;

	struct vec4 clear_color;
	vec4_zero(&clear_color);
	gs_clear(GS_CLEAR_COLOR, &clear_color, 0.0f, 0);
	gs_ortho(0.0f, static_cast<float>(width), 0.0f, static_cast<float>(height), -100.0f, 100.0f);

	gs_blend_state_push();
	gs_reset_blend_state();
	gs_enable_blending(true);
	gs_enable_depth_test(false);
	gs_set_cull_mode(GS_NEITHER);
	obs_source_video_render(target);
	gs_blend_state_pop();

	gs_texrender_end(crt);

	out_buckets.is_scene_mode = false;
	out_buckets.character = gs_texrender_get_texture(crt);
	out_buckets.has_character = (out_buckets.character != nullptr);

	if ((frame_counter_ % 60) == 0) {
		reclaim_idle_targets();
	}
	return out_buckets.has_character;
}

} // namespace ovfx
