/*
 * RabbitFX - Adobe .cube 3D LUT Loader (2D Strip GPU Texture)
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include <graphics/graphics.h>

#include <string>
#include <vector>

namespace ovfx {

// Loads a standard Adobe .cube 3D LUT (17^3, 33^3, 65^3, etc.) into a
// cross-backend 2D horizontal strip texture (width = N*N, height = N, GS_RGBA)
// so trilinear LUT sampling works identically across D3D11 and OpenGL.
class CubeLutTexture {
public:
	CubeLutTexture() = default;
	~CubeLutTexture();

	CubeLutTexture(const CubeLutTexture &) = delete;
	CubeLutTexture &operator=(const CubeLutTexture &) = delete;

	// Must be called within OBS graphics context (video_render / enter_graphics)
	bool load_if_changed(const std::string &path);
	void destroy();

	gs_texture_t *texture() const { return tex_; }
	int lut_size() const { return lut_size_; }
	bool valid() const { return tex_ != nullptr && lut_size_ >= 2; }
	const std::string &loaded_path() const { return current_path_; }

private:
	bool parse_cube_file(const std::string &path, int &out_size, std::vector<uint8_t> &out_rgba);

	std::string current_path_;
	gs_texture_t *tex_ = nullptr;
	int lut_size_ = 0;
};

} // namespace ovfx
