/*
 * RabbitFX - Real-Time Multi-Band OBS Audio Beat & Tempo (BPM) Detector
 * Supports BOTH OBS Master Audio Mix Tracks (Track 1..6) AND any individual OBS Audio Source.
 * Deadlock-free, zero per-block heap allocation, volume-invariant spectral-flux onset + comb BPM tracker.
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include <media-io/audio-io.h>
#include <obs.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace ovfx {

struct BeatTelemetry {
	bool enabled = false;
	bool bound = false;         // Successfully attached to the selected track or audio source
	bool signal_active = false; // Live audio above silence floor
	float level_01 = 0.0f;      // Perceptual audio meter 0..1
	float beat_flash = 0.0f;    // Decaying visual pulse 0..1 on every detected beat
	float switch_flash = 0.0f;  // Decaying visual pulse 0..1 on every group camera-switch beat
	float bpm = 0.0f;           // Estimated tempo (65..185 BPM, 0 when unlocked)
	float bpm_confidence = 0.0f;
	int beat_in_group = 0;      // 1..group_size (0 before first beat)
	int group_in_cycle = 0;     // 1..switch_groups (0 before first beat)
	int group_size = 4;
	int switch_groups = 2;
	uint64_t total_beats = 0;
	uint64_t total_switches = 0;
};

class BeatDetector {
public:
	BeatDetector() = default;
	~BeatDetector();

	BeatDetector(const BeatDetector &) = delete;
	BeatDetector &operator=(const BeatDetector &) = delete;

	// Configure target channel ("__TRACK_0__".."__TRACK_5__" or OBS audio source name) and beat-group rules.
	// Safe to call from UI or video thread; rebinds OBS audio callbacks only when enable/channel changes.
	void configure(bool enabled, const std::string &channel_id, int group_size, int switch_groups,
		       float sensitivity);

	// Detach any OBS audio callbacks immediately (must be called before OBS shuts down audio).
	void detach();

	// Called from AnimeFilter::video_tick(dt): handles retry-binding, visual flash decay & silence timeout.
	void tick(float dt_sec);

	// Consumes pending camera-switch trigger fired by audio beat-group completion (returns true once per switch).
	bool consume_switch_trigger(float &out_estimated_bpm);

	// Thread-safe snapshot for Qt6 live beat monitor widget.
	BeatTelemetry telemetry() const;

	// Lists all active OBS audio-capable source names (call from UI thread).
	static std::vector<std::string> list_obs_audio_sources();

	// Helper: returns 0..5 if channel_id is "__TRACK_0__".."__TRACK_5__", else -1.
	static int parse_track_index(const std::string &channel_id);

private:
	struct Biquad {
		float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
		float a1 = 0.0f, a2 = 0.0f;
		float z1 = 0.0f, z2 = 0.0f;

		void reset() { z1 = z2 = 0.0f; }
		float process(float x)
		{
			float y = b0 * x + z1;
			z1 = b1 * x - a1 * y + z2;
			z2 = b2 * x - a2 * y;
			return y;
		}
	};

	static void on_mix_audio(void *param, size_t mix_idx, struct audio_data *data);
	static void on_source_audio(void *param, obs_source_t *source, const struct audio_data *data, bool muted);
	static void on_source_removed(void *param, calldata_t *cd);

	void try_attach();
	void update_filter_coeffs(uint32_t sample_rate);
	void reset_dsp_locked();
	void process_mono_samples(const float *samples, uint32_t count, uint32_t sample_rate);
	void process_hop_frame_locked();
	void estimate_bpm_locked();

	// Binding state (NEVER locked inside OBS audio callbacks -> deadlock impossible!)
	mutable std::mutex bind_mutex_;
	bool desired_enabled_ = false;
	std::string desired_channel_ = "__TRACK_0__";
	int bound_mix_idx_ = -1;
	obs_source_t *bound_src_ = nullptr;
	float retry_accum_sec_ = 0.0f;
	std::atomic<bool> source_removed_flag_{false};
	std::atomic<bool> is_bound_{false};
	std::atomic<uint32_t> cached_sample_rate_{48000};

	// DSP state (locked ONLY for pure math, NEVER across OBS API calls)
	mutable std::mutex dsp_mutex_;
	int group_size_ = 4;
	int switch_groups_ = 2;
	float sensitivity_ = 0.55f;

	uint32_t dsp_sample_rate_ = 0;
	uint32_t hop_samples_ = 480;
	Biquad f_low_{};
	Biquad f_mid_{};
	Biquad f_high_{};

	double acc_all2_ = 0.0;
	double acc_low2_ = 0.0;
	double acc_mid2_ = 0.0;
	double acc_high2_ = 0.0;
	uint32_t acc_count_ = 0;

	float prev_e_low_ = 0.0f;
	float prev_e_mid_ = 0.0f;
	float prev_e_high_ = 0.0f;
	float prev_onset_ = 0.0f;

	static constexpr int kOnsetRingSize = 400; // 4.0 seconds @ 100 Hz hop rate
	std::array<float, kOnsetRingSize> onset_ring_{};
	int onset_head_ = 0;
	int onset_filled_ = 0;
	int bpm_eval_countdown_ = 40;

	float level_01_ = 0.0f;
	float beat_flash_ = 0.0f;
	float switch_flash_ = 0.0f;
	float sec_since_audio_ = 10.0f;
	float sec_since_callback_ = 10.0f;
	float sec_since_beat_ = 10.0f;
	float est_bpm_ = 0.0f;
	float bpm_conf_ = 0.0f;

	bool have_anchor_ = false;
	int beats_since_switch_ = 0;
	uint64_t total_beats_ = 0;
	uint64_t total_switches_ = 0;
	uint32_t pending_switches_ = 0;
};

} // namespace ovfx
