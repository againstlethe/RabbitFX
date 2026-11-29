/*
 * RabbitFX - Native OBS Scene Multi-Layer Asset Injector (BG / FG / UI)
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe) (GPL-2.0-or-later)
 */

#include "scene-asset-loader.hpp"

#include "../filter/anime-filter.hpp"
#include "../ui/i18n.hpp"

#include <graphics/vec2.h>
#include <plugin-support.h>

#include <algorithm>
#include <set>
#include <unordered_set>

namespace ovfx {

namespace {

bool is_managed_item(obs_sceneitem_t *item)
{
	if (!item)
		return false;
	obs_data_t *priv = obs_sceneitem_get_private_settings(item);
	bool managed = priv && obs_data_get_bool(priv, SceneAssetLoader::kManagedTag);
	if (priv)
		obs_data_release(priv);
	return managed;
}

void mark_managed_item(obs_sceneitem_t *item)
{
	if (!item)
		return;
	obs_data_t *priv = obs_sceneitem_get_private_settings(item);
	if (priv) {
		obs_data_set_bool(priv, SceneAssetLoader::kManagedTag, true);
		obs_data_release(priv);
	}
}

enum obs_blending_type parse_blend_mode(const std::string &b)
{
	if (b == "add" || b == "additive")
		return OBS_BLEND_ADDITIVE;
	if (b == "subtract")
		return OBS_BLEND_SUBTRACT;
	if (b == "screen")
		return OBS_BLEND_SCREEN;
	if (b == "multiply")
		return OBS_BLEND_MULTIPLY;
	if (b == "lighten")
		return OBS_BLEND_LIGHTEN;
	if (b == "darken")
		return OBS_BLEND_DARKEN;
	return OBS_BLEND_NORMAL;
}

obs_source_t *create_or_update_media_or_image_source(const ResolvedAssetLayer &rl,
						     std::set<std::string> &used_names_this_batch,
						     std::string &out_obs_name)
{
	const bool want_video = rl.spec.is_video();
	const char *wanted_id = want_video ? "ffmpeg_source" : "image_source";

	std::string base_name = std::string(SceneAssetLoader::kNamePrefix) +
				(rl.spec.name.empty() ? L("预设图层", "Preset Layer") : rl.spec.name);
	std::string candidate = base_name;
	int suffix = 2;

	obs_source_t *src = nullptr;
	while (true) {
		if (used_names_this_batch.count(candidate) > 0) {
			candidate = base_name + " #" + std::to_string(suffix++);
			continue;
		}
		obs_source_t *existing = obs_get_source_by_name(candidate.c_str());
		if (existing) {
			const char *eid = obs_source_get_unversioned_id(existing);
			if (eid && std::string(eid) == wanted_id) {
				src = existing; // Reuse matching OBS source cleanly!
				break;
			}
			obs_source_release(existing);
			candidate = base_name + (want_video ? L(" (视频", " (Video ") : L(" (图", " (Image ")) +
				    std::to_string(suffix++) + ")";
			continue;
		}
		break;
	}

	obs_data_t *settings = obs_data_create();
	if (want_video) {
		obs_data_set_bool(settings, "is_local_file", true);
		obs_data_set_string(settings, "local_file", rl.resolved_file_path.c_str());
		obs_data_set_bool(settings, "looping", rl.spec.loop);
		obs_data_set_bool(settings, "hw_decode", true);
		obs_data_set_bool(settings, "clear_on_media_end", false);
		obs_data_set_bool(settings, "close_when_inactive", false);
		obs_data_set_bool(settings, "restart_on_activate", false);
	} else {
		obs_data_set_string(settings, "file", rl.resolved_file_path.c_str());
		obs_data_set_bool(settings, "unload", false);
	}

	if (src) {
		obs_source_update(src, settings);
	} else {
		src = obs_source_create(wanted_id, candidate.c_str(), settings, nullptr);
	}
	obs_data_release(settings);

	if (src) {
		used_names_this_batch.insert(candidate);
		out_obs_name = candidate;
	}
	return src;
}

void configure_item_transform(obs_sceneitem_t *item, const PresetAssetLayer &spec, uint32_t canvas_w, uint32_t canvas_h)
{
	struct obs_transform_info info = {};
	obs_sceneitem_get_info2(item, &info);

	const float cw = static_cast<float>(std::max(canvas_w, 16u));
	const float ch = static_cast<float>(std::max(canvas_h, 16u));

	info.rot = 0.0f;
	if (spec.fit == "none") {
		info.alignment = OBS_ALIGN_CENTER;
		vec2_set(&info.pos, spec.pos_x * cw, spec.pos_y * ch);
		vec2_set(&info.scale, spec.scale_x, spec.scale_y);
		info.bounds_type = OBS_BOUNDS_NONE;
		info.crop_to_bounds = false;
	} else if (spec.fit == "stretch") {
		info.alignment = OBS_ALIGN_TOP | OBS_ALIGN_LEFT;
		vec2_set(&info.pos, 0.0f, 0.0f);
		vec2_set(&info.scale, 1.0f, 1.0f);
		info.bounds_type = OBS_BOUNDS_STRETCH;
		info.bounds_alignment = OBS_ALIGN_CENTER;
		vec2_set(&info.bounds, cw, ch);
		info.crop_to_bounds = false;
	} else if (spec.fit == "contain") {
		info.alignment = OBS_ALIGN_CENTER;
		vec2_set(&info.pos, cw * 0.5f, ch * 0.5f);
		vec2_set(&info.scale, 1.0f, 1.0f);
		info.bounds_type = OBS_BOUNDS_SCALE_INNER;
		info.bounds_alignment = OBS_ALIGN_CENTER;
		vec2_set(&info.bounds, cw, ch);
		info.crop_to_bounds = false;
	} else {
		// Default "cover": crisp full-frame aspect fill (no black bars, no stretch distortion)
		info.alignment = OBS_ALIGN_CENTER;
		vec2_set(&info.pos, cw * 0.5f, ch * 0.5f);
		vec2_set(&info.scale, 1.0f, 1.0f);
		info.bounds_type = OBS_BOUNDS_SCALE_OUTER;
		info.bounds_alignment = OBS_ALIGN_CENTER;
		vec2_set(&info.bounds, cw, ch);
		info.crop_to_bounds = true;
	}

	obs_sceneitem_set_info2(item, &info);
	obs_sceneitem_set_blending_mode(item, parse_blend_mode(spec.blend));
	obs_sceneitem_set_visible(item, spec.visible);
	obs_sceneitem_force_update_transform(item);
}

struct FindBoundsCtx {
	std::unordered_set<std::string> char_set;
	std::unordered_set<std::string> ui_set;
	int index = 0;
	int first_char = -1;
	int last_char = -1;
	int first_ui = -1;
	int total = 0;
};

bool find_bounds_cb(obs_scene_t *, obs_sceneitem_t *item, void *param)
{
	auto *c = static_cast<FindBoundsCtx *>(param);
	obs_source_t *src = obs_sceneitem_get_source(item);
	const char *nm = src ? obs_source_get_name(src) : nullptr;
	std::string name = nm ? nm : "";

	if (c->char_set.count(name) > 0) {
		if (c->first_char < 0)
			c->first_char = c->index;
		c->last_char = c->index;
	}
	if (c->ui_set.count(name) > 0 && c->first_ui < 0) {
		c->first_ui = c->index;
	}
	++c->index;
	c->total = c->index;
	return true;
}

} // namespace

int SceneAssetLoader::clear_managed_layers(void *filter_handle)
{
	obs_source_t *parent = AnimeFilter::get_instance_parent_ref(filter_handle);
	if (!parent)
		return 0;

	obs_scene_t *scene = obs_scene_from_source(parent);
	int removed = 0;
	if (scene) {
		std::vector<obs_sceneitem_t *> to_remove;
		obs_scene_enum_items(
			scene,
			[](obs_scene_t *, obs_sceneitem_t *item, void *p) -> bool {
				if (is_managed_item(item)) {
					obs_sceneitem_addref(item);
					static_cast<std::vector<obs_sceneitem_t *> *>(p)->push_back(item);
				}
				return true;
			},
			&to_remove);

		for (obs_sceneitem_t *it : to_remove) {
			obs_sceneitem_remove(it);
			obs_sceneitem_release(it);
			++removed;
		}
	}
	obs_source_release(parent);
	return removed;
}

SceneAssetApplyReport SceneAssetLoader::apply_resolved_layers(void *filter_handle,
							      const std::vector<ResolvedAssetLayer> &layers,
							      const std::vector<std::string> &character_names,
							      const std::vector<std::string> &ui_bypass_names)
{
	SceneAssetApplyReport rep;
	obs_source_t *parent = AnimeFilter::get_instance_parent_ref(filter_handle);
	if (!parent) {
		rep.error_message = L("未找到绑定的 OBS 场景。", "Bound OBS scene not found.");
		return rep;
	}

	obs_scene_t *scene = obs_scene_from_source(parent);
	if (!scene) {
		obs_source_release(parent);
		rep.error_message = L("当前滤镜未挂载到「场景」上，无法自动插入多图层素材（请将滤镜添加到 OBS 场景）。",
				      "This filter is not attached to an OBS Scene. Attach RabbitFX to a Scene to auto-insert multi-layer assets.");
		return rep;
	}

	uint32_t cw = obs_source_get_base_width(parent);
	uint32_t ch = obs_source_get_base_height(parent);
	if (cw == 0 || ch == 0) {
		struct obs_video_info ovi = {};
		if (obs_get_video_info(&ovi)) {
			cw = ovi.base_width;
			ch = ovi.base_height;
		}
	}
	if (cw == 0 || ch == 0) {
		cw = 1920;
		ch = 1080;
	}

	// 1. Clean out old managed preset layers (leaving ALL user sources untouched!)
	clear_managed_layers(filter_handle);

	// 2. Partition resolved layers by placement while keeping author's exact bottom->top order
	std::vector<const ResolvedAssetLayer *> bg_layers;
	std::vector<const ResolvedAssetLayer *> fg_layers;
	std::vector<const ResolvedAssetLayer *> ui_layers;
	for (const auto &rl : layers) {
		if (rl.spec.placement == "fg")
			fg_layers.push_back(&rl);
		else if (rl.spec.placement == "ui")
			ui_layers.push_back(&rl);
		else
			bg_layers.push_back(&rl);
	}

	std::set<std::string> used_names;

	auto scan_positions = [&]() -> FindBoundsCtx {
		FindBoundsCtx c;
		for (const auto &n : character_names)
			c.char_set.insert(n);
		for (const auto &n : ui_bypass_names)
			c.ui_set.insert(n);
		obs_scene_enum_items(scene, find_bounds_cb, &c);
		return c;
	};

	auto insert_layer_at = [&](const ResolvedAssetLayer &rl, int target_pos, bool is_ui) -> bool {
		std::string obs_name;
		obs_source_t *src = create_or_update_media_or_image_source(rl, used_names, obs_name);
		if (!src)
			return false;

		obs_sceneitem_t *item = obs_scene_add(scene, src);
		obs_source_release(src);
		if (!item)
			return false;

		mark_managed_item(item);
		configure_item_transform(item, rl.spec, cw, ch);
		if (target_pos >= 0) {
			obs_sceneitem_set_order_position(item, target_pos);
		} else {
			obs_sceneitem_set_order(item, OBS_ORDER_MOVE_TOP);
		}

		if (rl.spec.blur > 0.05f) {
			rep.applied_blurs[obs_name] = std::clamp(rl.spec.blur, 0.0f, 36.0f);
		}
		if (std::abs(rl.spec.brightness) > 0.005f) {
			rep.applied_exposures[obs_name] = std::clamp(rl.spec.brightness, -3.0f, 2.0f);
		}
		if (is_ui) {
			rep.applied_ui_names.push_back(obs_name);
		}
		return true;
	};

	// 3. Insert BG layers directly below first character layer (or at bottom 0 if no character bound yet)
	{
		auto pos_info = scan_positions();
		int insert_pos = (pos_info.first_char >= 0) ? pos_info.first_char : 0;
		for (const ResolvedAssetLayer *rl : bg_layers) {
			if (insert_layer_at(*rl, insert_pos, false)) {
				++insert_pos;
				++rep.created_bg;
			}
		}
	}

	// 4. Insert FG layers directly above top-most character layer (strictly below UI bypass layers!)
	{
		auto pos_info = scan_positions();
		int insert_pos = -1;
		if (pos_info.last_char >= 0) {
			insert_pos = pos_info.last_char + 1;
		} else if (pos_info.first_ui >= 0) {
			insert_pos = pos_info.first_ui;
		}
		for (const ResolvedAssetLayer *rl : fg_layers) {
			if (insert_layer_at(*rl, insert_pos, false)) {
				if (insert_pos >= 0)
					++insert_pos;
				++rep.created_fg;
			}
		}
	}

	// 5. Insert UI layers at the very top
	for (const ResolvedAssetLayer *rl : ui_layers) {
		if (insert_layer_at(*rl, -1, true)) {
			++rep.created_ui;
		}
	}

	obs_source_release(parent);
	rep.ok = true;
	return rep;
}

std::vector<PresetAssetLayer> SceneAssetLoader::capture_current_scene_layers(void *filter_handle, const FxParams &params)
{
	std::vector<PresetAssetLayer> out;
	obs_source_t *parent = AnimeFilter::get_instance_parent_ref(filter_handle);
	if (!parent)
		return out;

	obs_scene_t *scene = obs_scene_from_source(parent);
	if (!scene) {
		obs_source_release(parent);
		return out;
	}

	auto char_list = split_source_list(params.character_sources);
	auto ui_list = split_source_list(params.ui_bypass_sources);
	auto blur_map = parse_layer_blur_map(params.layer_blur_overrides);
	auto exposure_map = parse_layer_exposure_map(params.layer_exposure_overrides);

	std::unordered_set<std::string> char_set(char_list.begin(), char_list.end());
	std::unordered_set<std::string> ui_set(ui_list.begin(), ui_list.end());

	struct RawItem {
		std::string name;
		std::string unversioned_id;
		std::string file_path;
		bool loop = true;
		bool visible = true;
		std::string blend = "normal";
		std::string fit = "cover";
		int index = 0;
	};

	struct CaptureCtx {
		std::vector<RawItem> items;
		std::unordered_set<std::string> *char_set = nullptr;
		int last_char = -1;
		int idx = 0;
	};

	auto blend_to_str = [](enum obs_blending_type b) -> std::string {
		switch (b) {
		case OBS_BLEND_ADDITIVE:
			return "add";
		case OBS_BLEND_SUBTRACT:
			return "subtract";
		case OBS_BLEND_SCREEN:
			return "screen";
		case OBS_BLEND_MULTIPLY:
			return "multiply";
		case OBS_BLEND_LIGHTEN:
			return "lighten";
		case OBS_BLEND_DARKEN:
			return "darken";
		default:
			return "normal";
		}
	};

	auto bounds_to_fit = [](enum obs_bounds_type bt) -> std::string {
		switch (bt) {
		case OBS_BOUNDS_SCALE_INNER:
			return "contain";
		case OBS_BOUNDS_STRETCH:
			return "stretch";
		case OBS_BOUNDS_NONE:
			return "cover";
		default:
			return "cover";
		}
	};

	CaptureCtx ctx;
	ctx.char_set = &char_set;

	obs_scene_enum_items(
		scene,
		[](obs_scene_t *, obs_sceneitem_t *item, void *p) -> bool {
			auto *c = static_cast<CaptureCtx *>(p);
			obs_source_t *src = obs_sceneitem_get_source(item);
			const char *nm = src ? obs_source_get_name(src) : nullptr;
			const char *id = src ? obs_source_get_unversioned_id(src) : nullptr;
			std::string name = nm ? nm : "";
			std::string sid = id ? id : "";

			if (c->char_set->count(name) > 0) {
				c->last_char = c->idx;
			} else if (sid == "image_source" || sid == "ffmpeg_source") {
				RawItem ri;
				ri.name = name;
				ri.unversioned_id = sid;
				ri.visible = obs_sceneitem_visible(item);
				ri.index = c->idx;

				obs_data_t *s = obs_source_get_settings(src);
				if (s) {
					if (sid == "ffmpeg_source") {
						const char *fp = obs_data_get_string(s, "local_file");
						if (fp)
							ri.file_path = fp;
						ri.loop = obs_data_get_bool(s, "looping");
					} else {
						const char *fp = obs_data_get_string(s, "file");
						if (fp)
							ri.file_path = fp;
					}
					obs_data_release(s);
				}

				struct obs_transform_info ti = {};
				obs_sceneitem_get_info2(item, &ti);
				switch (ti.bounds_type) {
				case OBS_BOUNDS_SCALE_INNER:
					ri.fit = "contain";
					break;
				case OBS_BOUNDS_STRETCH:
					ri.fit = "stretch";
					break;
				default:
					ri.fit = "cover";
					break;
				}
				switch (obs_sceneitem_get_blending_mode(item)) {
				case OBS_BLEND_ADDITIVE:
					ri.blend = "add";
					break;
				case OBS_BLEND_SCREEN:
					ri.blend = "screen";
					break;
				case OBS_BLEND_MULTIPLY:
					ri.blend = "multiply";
					break;
				case OBS_BLEND_LIGHTEN:
					ri.blend = "lighten";
					break;
				case OBS_BLEND_DARKEN:
					ri.blend = "darken";
					break;
				default:
					ri.blend = "normal";
					break;
				}
				c->items.push_back(std::move(ri));
			}
			++c->idx;
			return true;
		},
		&ctx);

	(void)blend_to_str;
	(void)bounds_to_fit;

	const std::string prefix(kNamePrefix);
	for (const auto &ri : ctx.items) {
		PresetAssetLayer L;
		std::string clean_name = ri.name;
		if (clean_name.rfind(prefix, 0) == 0)
			clean_name = clean_name.substr(prefix.size());
		L.name = clean_name.empty() ? ovfx::L("场景图层", "Scene Layer") : clean_name;
		L.type = (ri.unversioned_id == "ffmpeg_source") ? "video" : "image";
		L.local_path = ri.file_path;
		L.loop = ri.loop;
		L.visible = ri.visible;
		L.fit = ri.fit;
		L.blend = ri.blend;

		if (ui_set.count(ri.name) > 0) {
			L.placement = "ui";
		} else if (ctx.last_char >= 0 && ri.index > ctx.last_char) {
			L.placement = "fg";
		} else {
			L.placement = "bg";
		}

		auto bit = blur_map.find(ri.name);
		if (bit != blur_map.end())
			L.blur = std::clamp(bit->second, 0.0f, 36.0f);

		auto eit = exposure_map.find(ri.name);
		if (eit != exposure_map.end())
			L.brightness = std::clamp(eit->second, -3.0f, 2.0f);

		out.push_back(std::move(L));
	}

	obs_source_release(parent);
	return out;
}

} // namespace ovfx
