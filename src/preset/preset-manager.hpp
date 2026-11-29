/*
 * RabbitFX - Open Preset & Paid Preset Pack Manager (.ovfxpreset / .ovfxpack)
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include "../filter/fx-params.hpp"

#include <string>
#include <vector>

namespace ovfx {

struct PresetAssetLayer {
	std::string name;               // Display name -> OBS source "[OVFX] <name>"
	std::string placement = "bg";   // "bg" (under char), "fg" (above char, under UI), "ui" (topmost bypass)
	std::string type = "auto";      // "auto", "image", "video"
	std::string url;                // HTTPS/HTTP S3/R2/CDN URL (optional if local_path is set)
	std::string local_path;         // Local file path (resolved from relative path in .ovfxpack or disk)
	std::string filename;           // Preferred local cache filename (auto-inferred if empty)
	std::string sha256;             // Optional lowercase hex SHA-256 for cache integrity & updates
	std::string fit = "cover";      // "cover", "contain", "stretch", "none"
	std::string blend = "normal";   // "normal", "add", "screen", "multiply", "lighten", "darken"
	bool loop = true;               // Auto-loop video sources
	bool visible = true;
	float blur = 0.0f;              // Per-layer optical bokeh blur override (0..36 px)
	float brightness = 0.0f;        // Per-layer linear exposure override (-3.0..+2.0 EV)
	float pos_x = 0.5f;             // Normalized position when fit == "none"
	float pos_y = 0.5f;
	float scale_x = 1.0f;
	float scale_y = 1.0f;

	bool is_remote() const;
	bool is_video() const;
};

struct PresetEntry {
	std::string id;
	std::string name;
	std::string author;
	std::string pack_name;     // e.g. "Built-in Free", "Shinkai Golden Pack"
	std::string category;      // e.g. "Daily", "Cinematic", "Night", "Stylized"
	std::string description;
	std::string version = "1.0";
	std::string file_path;
	std::string thumbnail_path; // optional .png/.jpg preview beside preset
	std::string store_url;      // optional creator shop URL
	bool is_builtin = false;
	bool is_pack_item = false;
	std::vector<PresetAssetLayer> asset_layers;
	FxParams params;
};

class PresetManager {
public:
	static PresetManager &instance();

	// Scans built-in plugin data/presets/ and user %APPDATA%/obs-vtuber-fx/presets/
	void reload();

	const std::vector<PresetEntry> &presets() const { return presets_; }
	const PresetEntry *find_by_id(const std::string &id) const;

	// Save a preset into user preset directory (or custom export path)
	bool save_preset_file(const PresetEntry &entry, const std::string &dest_path, std::string &err_out) const;

	// Import a single .ovfxpreset/.json file or a .ovfxpack/.zip bundle into user presets dir
	bool import_preset_or_pack(const std::string &src_path, std::string &msg_out);

	// Delete a user-imported preset (refuses to delete built-ins)
	bool delete_user_preset(const std::string &id);

	std::string user_presets_dir() const;
	std::string builtin_presets_dir() const;

	// Convert FxParams <-> JSON string (used for .ovfxpreset files)
	static bool parse_preset_file(const std::string &file_path, bool is_builtin, PresetEntry &out);

private:
	PresetManager() = default;
	void scan_directory(const std::string &dir_path, bool is_builtin);

	std::vector<PresetEntry> presets_;
};

} // namespace ovfx
