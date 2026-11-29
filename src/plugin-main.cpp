/*
 * RabbitFX - Native Anime Photography Scene Filter for OBS Studio
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "filter/anime-filter.hpp"
#include "preset/preset-manager.hpp"
#include "ui/i18n.hpp"
#include "ui/optics-dock.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>
#include <plugin-support.h>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE(PLUGIN_NAME, "en-US")

MODULE_EXPORT const char *obs_module_description(void)
{
	return "RabbitFX: Native anime photography & cinema compositing scene filter for OBS Studio (zero external software).";
}

extern "C" bool obs_module_load(void)
{
	ovfx::init_ui_lang();
	ovfx::PresetManager::instance().reload();
	ovfx::AnimeFilter::register_source();
	ovfx::OpticsDock::register_dock();

	obs_log(LOG_INFO, "RabbitFX loaded successfully (v%s, %zu presets discovered)", PLUGIN_VERSION,
		ovfx::PresetManager::instance().presets().size());
	return true;
}

extern "C" void obs_module_unload(void)
{
	ovfx::OpticsDock::unregister_dock();
	obs_log(LOG_INFO, "RabbitFX unloaded");
}
