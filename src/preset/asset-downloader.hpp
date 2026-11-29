/*
 * RabbitFX - Async S3/CDN Asset Downloader & Local Cache Manager (WinHTTP)
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe) (GPL-2.0-or-later)
 */

#pragma once

#include "preset-manager.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ovfx {

struct ResolvedAssetLayer {
	PresetAssetLayer spec;
	std::string resolved_file_path;
};

struct AssetBatchResult {
	bool ok = false;
	bool cancelled = false;
	std::string error_message;
	std::vector<ResolvedAssetLayer> layers;
};

using AssetProgressCallback =
	std::function<void(int layer_index, int total_layers, const std::string &layer_name, int percent)>;
using AssetDoneCallback = std::function<void(const AssetBatchResult &result)>;

// Downloads remote S3/R2/HTTP(S) preset assets asynchronously via native Windows WinHTTP
// with permanent local SHA-256 / filename caching, atomic .part writes & cancellation support.
class AssetDownloader {
public:
	static std::string cache_root_dir();

	// Cancels any in-flight batch download started via this instance
	void cancel();

	// Resolves all layers (local paths + S3 URLs -> local cached files) on a background thread.
	// Invokes on_progress and on_done from the worker thread (UI callers should queue to main thread).
	void fetch_layers_async(const std::string &preset_id, const std::vector<PresetAssetLayer> &layers,
				AssetProgressCallback on_progress, AssetDoneCallback on_done);

private:
	std::shared_ptr<std::atomic<bool>> active_cancel_;
};

} // namespace ovfx
