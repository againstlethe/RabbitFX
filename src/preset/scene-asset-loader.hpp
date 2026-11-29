/*
 * RabbitFX - Native OBS Scene Multi-Layer Asset Injector (BG / FG / UI)
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe) (GPL-2.0-or-later)
 */

#pragma once

#include "../filter/fx-params.hpp"
#include "asset-downloader.hpp"

#include <obs.h>

#include <string>
#include <unordered_map>
#include <vector>

namespace ovfx {

struct SceneAssetApplyReport {
	bool ok = false;
	int created_bg = 0;
	int created_fg = 0;
	int created_ui = 0;
	std::unordered_map<std::string, float> applied_blurs;     // OBS source name -> custom blur px
	std::unordered_map<std::string, float> applied_exposures; // OBS source name -> custom brightness EV
	std::vector<std::string> applied_ui_names;                // OBS source names to mark as UI bypass
	std::string error_message;
};

// Manages preset-injected OBS scene layers cleanly via a private sceneitem tag
// ("ovfx_managed_asset"), guaranteeing user's own VTuber models, alerts & sources are NEVER touched.
class SceneAssetLoader {
public:
	static constexpr const char *kManagedTag = "ovfx_managed_asset";
	static constexpr const char *kNamePrefix = "[OVFX] ";

	// Removes all previously injected [OVFX] preset layers from the filter's parent scene.
	static int clear_managed_layers(void *filter_handle);

	// Replaces previously injected [OVFX] layers with the newly resolved multi-layer preset assets,
	// automatically placing BG layers beneath character sources, FG layers directly above character
	// sources (under UI bypass), and UI layers on top, with cover/contain/stretch fit & blend modes.
	static SceneAssetApplyReport apply_resolved_layers(void *filter_handle,
							   const std::vector<ResolvedAssetLayer> &layers,
							   const std::vector<std::string> &character_names,
							   const std::vector<std::string> &ui_bypass_names);

	// Captures existing non-character image/media layers from the current OBS scene (bottom->top)
	// so creators can turn an already-arranged OBS scene into a multi-layer S3 .ovfxpreset in 1 click.
	static std::vector<PresetAssetLayer> capture_current_scene_layers(void *filter_handle, const FxParams &params);
};

} // namespace ovfx
