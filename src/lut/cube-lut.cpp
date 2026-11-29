/*
 * RabbitFX - Adobe .cube 3D LUT Loader (2D Strip GPU Texture)
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "cube-lut.hpp"

#include <plugin-support.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace ovfx {

CubeLutTexture::~CubeLutTexture()
{
	destroy();
}

void CubeLutTexture::destroy()
{
	if (tex_) {
		gs_texture_destroy(tex_);
		tex_ = nullptr;
	}
	lut_size_ = 0;
	current_path_.clear();
}

bool CubeLutTexture::load_if_changed(const std::string &path)
{
	if (path == current_path_)
		return valid();

	destroy();
	current_path_ = path;
	if (path.empty())
		return false;

	int n = 0;
	std::vector<uint8_t> rgba;
	if (!parse_cube_file(path, n, rgba)) {
		obs_log(LOG_WARNING, "Failed to parse .cube LUT: %s", path.c_str());
		return false;
	}

	const uint8_t *data_ptr = rgba.data();
	tex_ = gs_texture_create(static_cast<uint32_t>(n * n), static_cast<uint32_t>(n), GS_RGBA, 1, &data_ptr, 0);
	if (!tex_) {
		obs_log(LOG_WARNING, "Failed to allocate GPU texture for LUT: %s", path.c_str());
		return false;
	}

	lut_size_ = n;
	obs_log(LOG_INFO, "Loaded 3D .cube LUT (%dx%dx%d): %s", n, n, n, path.c_str());
	return true;
}

bool CubeLutTexture::parse_cube_file(const std::string &path, int &out_size, std::vector<uint8_t> &out_rgba)
{
	std::ifstream ifs(path);
	if (!ifs.is_open())
		return false;

	int n = 0;
	float dmin[3] = {0.0f, 0.0f, 0.0f};
	float dmax[3] = {1.0f, 1.0f, 1.0f};

	struct RGB {
		float r, g, b;
	};
	std::vector<RGB> entries;

	std::string line;
	while (std::getline(ifs, line)) {
		// Strip comments and leading whitespace
		auto hash = line.find('#');
		if (hash != std::string::npos)
			line.resize(hash);
		auto first = line.find_first_not_of(" \t\r\n");
		if (first == std::string::npos)
			continue;
		line = line.substr(first);

		std::istringstream iss(line);
		std::string tok;
		iss >> tok;

		if (tok == "TITLE" || tok == "LUT_1D_SIZE" || tok == "LUT_1D_INPUT_RANGE") {
			continue;
		} else if (tok == "LUT_3D_SIZE") {
			iss >> n;
			if (n < 2 || n > 65)
				return false;
			entries.reserve(static_cast<size_t>(n) * n * n);
		} else if (tok == "DOMAIN_MIN") {
			iss >> dmin[0] >> dmin[1] >> dmin[2];
		} else if (tok == "DOMAIN_MAX") {
			iss >> dmax[0] >> dmax[1] >> dmax[2];
		} else {
			// Try parsing 3 floats (R G B)
			try {
				float r = std::stof(tok);
				float g = 0.0f, b = 0.0f;
				if (iss >> g >> b) {
					entries.push_back({r, g, b});
				}
			} catch (...) {
				// Ignore unknown header tokens
			}
		}
	}

	if (n < 2 || entries.size() != static_cast<size_t>(n) * n * n)
		return false;

	// Standard Adobe .cube ordering: R changes fastest, then G, then B slowest.
	// Store as 2D strip of width (N * N) and height N:
	//   x = b * N + r, y = g
	out_size = n;
	out_rgba.assign(static_cast<size_t>(n) * n * n * 4, 255);

	auto to_u8 = [](float v, float mn, float mx) -> uint8_t {
		float denom = (mx - mn) > 1e-6f ? (mx - mn) : 1.0f;
		float norm = std::clamp((v - mn) / denom, 0.0f, 1.0f);
		return static_cast<uint8_t>(std::lround(norm * 255.0f));
	};

	size_t idx = 0;
	for (int b = 0; b < n; ++b) {
		for (int g = 0; g < n; ++g) {
			for (int r = 0; r < n; ++r) {
				const RGB &c = entries[idx++];
				size_t x = static_cast<size_t>(b) * n + r;
				size_t y = static_cast<size_t>(g);
				size_t dst = (y * static_cast<size_t>(n * n) + x) * 4;
				out_rgba[dst + 0] = to_u8(c.r, dmin[0], dmax[0]);
				out_rgba[dst + 1] = to_u8(c.g, dmin[1], dmax[1]);
				out_rgba[dst + 2] = to_u8(c.b, dmin[2], dmax[2]);
				out_rgba[dst + 3] = 255;
			}
		}
	}
	return true;
}

} // namespace ovfx
