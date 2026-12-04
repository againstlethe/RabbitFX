/*
 * RabbitFX - Real-Time Multi-Band OBS Audio Beat & Tempo (BPM) Detector
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "beat-detector.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ovfx {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kHopRateHz = 100.0f;
constexpr float kHopDtSec = 1.0f / kHopRateHz;

} // namespace

BeatDetector::~BeatDetector()
{
	detach();
}

int BeatDetector::parse_track_index(const std::string &channel_id)
{
	if (channel_id.empty())
		return 0;
	constexpr const char *kPrefix = "__TRACK_";
	constexpr size_t kPrefixLen = 8;
	if (channel_id.size() >= kPrefixLen + 3 && channel_id.compare(0, kPrefixLen, kPrefix) == 0 &&
	    channel_id.compare(channel_id.size() - 2, 2, "__") == 0) {
		char digit = channel_id[kPrefixLen];
		if (digit >= '0' && digit <= '5' && channel_id.size() == kPrefixLen + 3) {
			return static_cast<int>(digit - '0');
		}
	}
	return -1;
}

std::vector<std::string> BeatDetector::list_obs_audio_sources()
{
	std::vector<std::string> names;
	obs_enum_sources(
		[](void *param, obs_source_t *src) -> bool {
			if (!src || obs_source_removed(src))
				return true;
			const uint32_t flags = obs_source_get_output_flags(src);
			if ((flags & OBS_SOURCE_AUDIO) == 0)
				return true;
			const char *nm = obs_source_get_name(src);
			if (!nm || !nm[0])
				return true;
			auto *out = static_cast<std::vector<std::string> *>(param);
			out->emplace_back(nm);
			return true;
		},
		&names);

	std::sort(names.begin(), names.end());
	names.erase(std::unique(names.begin(), names.end()), names.end());
	return names;
}

void BeatDetector::configure(bool enabled, const std::string &channel_id, int group_size, int switch_groups,
			     float sensitivity)
{
	const std::string norm_ch = channel_id.empty() ? "__TRACK_0__" : channel_id;
	const int gs = std::clamp(group_size, 1, 16);
	const int sg = std::clamp(switch_groups, 1, 16);
	const float sens = std::clamp(sensitivity, 0.0f, 1.0f);

	{
		std::lock_guard<std::mutex> dlock(dsp_mutex_);
		const bool rules_changed = (group_size_ != gs || switch_groups_ != sg);
		group_size_ = gs;
		switch_groups_ = sg;
		sensitivity_ = sens;
		if (rules_changed) {
			const int total_need = std::max(1, group_size_ * switch_groups_);
			if (beats_since_switch_ >= total_need) {
				beats_since_switch_ %= total_need;
			}
		}
	}

	bool need_rebind = false;
	{
		std::lock_guard<std::mutex> block(bind_mutex_);
		if (desired_enabled_ != enabled || desired_channel_ != norm_ch) {
			desired_enabled_ = enabled;
			desired_channel_ = norm_ch;
			need_rebind = true;
		}
	}

	if (need_rebind) {
		detach();
		{
			std::lock_guard<std::mutex> dlock(dsp_mutex_);
			reset_dsp_locked();
		}
		if (enabled) {
			try_attach();
		}
	}
}

void BeatDetector::detach()
{
	int old_mix = -1;
	obs_source_t *old_src = nullptr;

	{
		std::lock_guard<std::mutex> block(bind_mutex_);
		old_mix = bound_mix_idx_;
		old_src = bound_src_;
		bound_mix_idx_ = -1;
		bound_src_ = nullptr;
		retry_accum_sec_ = 0.0f;
	}

	is_bound_.store(false, std::memory_order_release);
	source_removed_flag_.store(false, std::memory_order_release);

	// Disconnect OBS audio callbacks OUTSIDE bind_mutex_ and dsp_mutex_ (deadlock impossible!)
	if (old_mix >= 0) {
		if (audio_t *audio = obs_get_audio()) {
			audio_output_disconnect(audio, static_cast<size_t>(old_mix), &BeatDetector::on_mix_audio, this);
		}
	}
	if (old_src) {
		if (signal_handler_t *sh = obs_source_get_signal_handler(old_src)) {
			signal_handler_disconnect(sh, "remove", &BeatDetector::on_source_removed, this);
		}
		obs_source_remove_audio_capture_callback(old_src, &BeatDetector::on_source_audio, this);
		obs_source_release(old_src);
	}
}

void BeatDetector::try_attach()
{
	std::string target_ch;
	{
		std::lock_guard<std::mutex> block(bind_mutex_);
		if (!desired_enabled_ || bound_mix_idx_ >= 0 || bound_src_ != nullptr)
			return;
		target_ch = desired_channel_;
	}

	struct obs_audio_info oai = {};
	if (obs_get_audio_info(&oai) && oai.samples_per_sec >= 8000) {
		cached_sample_rate_.store(oai.samples_per_sec, std::memory_order_relaxed);
	}

	const int track_idx = parse_track_index(target_ch);
	if (track_idx >= 0) {
		audio_t *audio = obs_get_audio();
		if (!audio)
			return;

		uint32_t sr = audio_output_get_sample_rate(audio);
		if (sr >= 8000)
			cached_sample_rate_.store(sr, std::memory_order_relaxed);

		struct audio_convert_info conv = {};
		conv.format = AUDIO_FORMAT_FLOAT_PLANAR;
		conv.speakers = SPEAKERS_MONO;
		conv.samples_per_sec = 0; // Keep native OBS rate

		if (audio_output_connect(audio, static_cast<size_t>(track_idx), &conv, &BeatDetector::on_mix_audio,
					 this)) {
			bool keep = false;
			{
				std::lock_guard<std::mutex> block(bind_mutex_);
				if (desired_enabled_ && desired_channel_ == target_ch && bound_mix_idx_ < 0 &&
				    !bound_src_) {
					bound_mix_idx_ = track_idx;
					keep = true;
				}
			}
			if (keep) {
				is_bound_.store(true, std::memory_order_release);
			} else {
				audio_output_disconnect(audio, static_cast<size_t>(track_idx),
							&BeatDetector::on_mix_audio, this);
			}
		}
		return;
	}

	// Named OBS audio source capture
	obs_source_t *src = obs_get_source_by_name(target_ch.c_str());
	if (!src)
		return;

	const uint32_t flags = obs_source_get_output_flags(src);
	if (obs_source_removed(src) || (flags & OBS_SOURCE_AUDIO) == 0) {
		obs_source_release(src);
		return;
	}

	obs_source_add_audio_capture_callback(src, &BeatDetector::on_source_audio, this);
	if (signal_handler_t *sh = obs_source_get_signal_handler(src)) {
		signal_handler_connect(sh, "remove", &BeatDetector::on_source_removed, this);
	}

	bool keep = false;
	{
		std::lock_guard<std::mutex> block(bind_mutex_);
		if (desired_enabled_ && desired_channel_ == target_ch && bound_mix_idx_ < 0 && !bound_src_) {
			bound_src_ = src;
			keep = true;
		}
	}
	if (keep) {
		is_bound_.store(true, std::memory_order_release);
	} else {
		if (signal_handler_t *sh = obs_source_get_signal_handler(src)) {
			signal_handler_disconnect(sh, "remove", &BeatDetector::on_source_removed, this);
		}
		obs_source_remove_audio_capture_callback(src, &BeatDetector::on_source_audio, this);
		obs_source_release(src);
	}
}

void BeatDetector::on_source_removed(void *param, calldata_t *)
{
	auto *self = static_cast<BeatDetector *>(param);
	if (self) {
		self->source_removed_flag_.store(true, std::memory_order_release);
	}
}

void BeatDetector::on_mix_audio(void *param, size_t, struct audio_data *data)
{
	auto *self = static_cast<BeatDetector *>(param);
	if (!self || !data || data->frames == 0 || !data->data[0])
		return;
	const float *mono = reinterpret_cast<const float *>(data->data[0]);
	const uint32_t sr = self->cached_sample_rate_.load(std::memory_order_relaxed);
	self->process_mono_samples(mono, data->frames, sr);
}

void BeatDetector::on_source_audio(void *param, obs_source_t *, const struct audio_data *data, bool muted)
{
	auto *self = static_cast<BeatDetector *>(param);
	if (!self || muted || !data || data->frames == 0 || !data->data[0])
		return;

	int planes = 0;
	for (int ch = 0; ch < MAX_AUDIO_CHANNELS && ch < MAX_AV_PLANES; ++ch) {
		if (data->data[ch])
			++planes;
		else
			break;
	}
	if (planes <= 0)
		return;

	const uint32_t sr = self->cached_sample_rate_.load(std::memory_order_relaxed);
	if (planes == 1) {
		self->process_mono_samples(reinterpret_cast<const float *>(data->data[0]), data->frames, sr);
		return;
	}

	const float inv_planes = 1.0f / static_cast<float>(planes);
	float tmp[256];
	uint32_t offset = 0;
	while (offset < data->frames) {
		const uint32_t chunk = std::min<uint32_t>(256u, data->frames - offset);
		for (uint32_t i = 0; i < chunk; ++i) {
			float sum = 0.0f;
			for (int ch = 0; ch < planes; ++ch) {
				sum += reinterpret_cast<const float *>(data->data[ch])[offset + i];
			}
			tmp[i] = sum * inv_planes;
		}
		self->process_mono_samples(tmp, chunk, sr);
		offset += chunk;
	}
}

void BeatDetector::update_filter_coeffs(uint32_t sample_rate)
{
	const uint32_t sr = std::clamp(sample_rate, 8000u, 192000u);
	if (dsp_sample_rate_ == sr)
		return;
	dsp_sample_rate_ = sr;
	hop_samples_ = std::max(64u, static_cast<uint32_t>(std::lround(static_cast<float>(sr) / kHopRateHz)));

	const float fs = static_cast<float>(sr);

	// 1. Sub-Bass / Kick Low-Pass @ 150 Hz (Q = 0.707)
	{
		const float w0 = 2.0f * kPi * (150.0f / fs);
		const float cw = std::cos(w0);
		const float sw = std::sin(w0);
		const float alpha = sw / (2.0f * 0.70710678f);
		const float a0 = 1.0f + alpha;
		f_low_.b0 = ((1.0f - cw) * 0.5f) / a0;
		f_low_.b1 = (1.0f - cw) / a0;
		f_low_.b2 = ((1.0f - cw) * 0.5f) / a0;
		f_low_.a1 = (-2.0f * cw) / a0;
		f_low_.a2 = (1.0f - alpha) / a0;
		f_low_.reset();
	}

	// 2. Snare / Chord Rhythm Band-Pass @ 460 Hz (Q = 0.85)
	{
		const float w0 = 2.0f * kPi * (460.0f / fs);
		const float cw = std::cos(w0);
		const float sw = std::sin(w0);
		const float alpha = sw / (2.0f * 0.85f);
		const float a0 = 1.0f + alpha;
		f_mid_.b0 = alpha / a0;
		f_mid_.b1 = 0.0f;
		f_mid_.b2 = -alpha / a0;
		f_mid_.a1 = (-2.0f * cw) / a0;
		f_mid_.a2 = (1.0f - alpha) / a0;
		f_mid_.reset();
	}

	// 3. Percussive / Hi-Hat High-Pass @ 1500 Hz (Q = 0.707)
	{
		const float w0 = 2.0f * kPi * (1500.0f / fs);
		const float cw = std::cos(w0);
		const float sw = std::sin(w0);
		const float alpha = sw / (2.0f * 0.70710678f);
		const float a0 = 1.0f + alpha;
		f_high_.b0 = ((1.0f + cw) * 0.5f) / a0;
		f_high_.b1 = -(1.0f + cw) / a0;
		f_high_.b2 = ((1.0f + cw) * 0.5f) / a0;
		f_high_.a1 = (-2.0f * cw) / a0;
		f_high_.a2 = (1.0f - alpha) / a0;
		f_high_.reset();
	}
}

void BeatDetector::reset_dsp_locked()
{
	f_low_.reset();
	f_mid_.reset();
	f_high_.reset();
	acc_all2_ = acc_low2_ = acc_mid2_ = acc_high2_ = 0.0;
	acc_count_ = 0;
	prev_e_low_ = prev_e_mid_ = prev_e_high_ = prev_onset_ = 0.0f;
	onset_ring_.fill(0.0f);
	onset_head_ = 0;
	onset_filled_ = 0;
	bpm_eval_countdown_ = 40;
	level_01_ = 0.0f;
	beat_flash_ = 0.0f;
	switch_flash_ = 0.0f;
	sec_since_audio_ = 10.0f;
	sec_since_callback_ = 10.0f;
	sec_since_beat_ = 10.0f;
	est_bpm_ = 0.0f;
	bpm_conf_ = 0.0f;
	have_anchor_ = false;
	beats_since_switch_ = 0;
	pending_switches_ = 0;
}

void BeatDetector::process_mono_samples(const float *samples, uint32_t count, uint32_t sample_rate)
{
	std::lock_guard<std::mutex> dlock(dsp_mutex_);
	sec_since_callback_ = 0.0f;
	update_filter_coeffs(sample_rate);

	for (uint32_t i = 0; i < count; ++i) {
		float x = samples[i];
		if (!std::isfinite(x))
			x = 0.0f;
		x = std::clamp(x, -4.0f, 4.0f);

		const float xl = f_low_.process(x);
		const float xm = f_mid_.process(x);
		const float xh = f_high_.process(x);

		acc_all2_ += static_cast<double>(x) * static_cast<double>(x);
		acc_low2_ += static_cast<double>(xl) * static_cast<double>(xl);
		acc_mid2_ += static_cast<double>(xm) * static_cast<double>(xm);
		acc_high2_ += static_cast<double>(xh) * static_cast<double>(xh);
		++acc_count_;

		if (acc_count_ >= hop_samples_) {
			process_hop_frame_locked();
			acc_all2_ = acc_low2_ = acc_mid2_ = acc_high2_ = 0.0;
			acc_count_ = 0;
		}
	}
}

void BeatDetector::process_hop_frame_locked()
{
	const double inv_n = 1.0 / static_cast<double>(std::max(acc_count_, 1u));
	const float rms_all = static_cast<float>(std::sqrt(acc_all2_ * inv_n));
	const float rms_low = static_cast<float>(std::sqrt(acc_low2_ * inv_n));
	const float rms_mid = static_cast<float>(std::sqrt(acc_mid2_ * inv_n));
	const float rms_high = static_cast<float>(std::sqrt(acc_high2_ * inv_n));

	// Perceptual live audio meter (-54 dBFS .. -4 dBFS -> 0..1)
	const float db = (rms_all > 1e-6f) ? (20.0f * std::log10(rms_all)) : -96.0f;
	const float target_lvl = std::clamp((db + 54.0f) / 50.0f, 0.0f, 1.0f);
	const float alpha = (target_lvl > level_01_) ? 0.48f : 0.10f;
	level_01_ += (target_lvl - level_01_) * alpha;

	sec_since_beat_ += kHopDtSec;

	const bool audible = (rms_all > 0.0028f); // ~ -51 dBFS silence gate
	if (audible) {
		sec_since_audio_ = 0.0f;
	} else {
		sec_since_audio_ += kHopDtSec;
		if (sec_since_audio_ > 3.5f) {
			have_anchor_ = false;
			beats_since_switch_ = 0;
			bpm_conf_ *= 0.94f;
			if (bpm_conf_ < 0.08f) {
				est_bpm_ = 0.0f;
				bpm_conf_ = 0.0f;
			}
		}
	}

	// Log-compressed sub-band energies -> volume-invariant half-wave rectified spectral flux
	const float e_low = std::log1p(34.0f * rms_low);
	const float e_mid = std::log1p(28.0f * rms_mid);
	const float e_high = std::log1p(22.0f * rms_high);

	const float flux_low = std::max(0.0f, e_low - prev_e_low_);
	const float flux_mid = std::max(0.0f, e_mid - prev_e_mid_);
	const float flux_high = std::max(0.0f, e_high - prev_e_high_);

	prev_e_low_ = e_low;
	prev_e_mid_ = e_mid;
	prev_e_high_ = e_high;

	const float onset = audible ? (1.75f * flux_low + 1.00f * flux_mid + 0.38f * flux_high) : 0.0f;

	onset_ring_[onset_head_] = onset;
	onset_head_ = (onset_head_ + 1) % kOnsetRingSize;
	if (onset_filled_ < kOnsetRingSize)
		++onset_filled_;

	// Periodic autocorrelation BPM tracker (every 0.35s)
	if (--bpm_eval_countdown_ <= 0) {
		bpm_eval_countdown_ = 35;
		if (audible && onset_filled_ >= 160) {
			estimate_bpm_locked();
		}
	}

	// Local adaptive threshold over recent 0.45s window (45 frames)
	const int win = std::min(onset_filled_, 45);
	float sum = 0.0f;
	for (int i = 0; i < win; ++i) {
		int idx = (onset_head_ - 1 - i + kOnsetRingSize) % kOnsetRingSize;
		sum += onset_ring_[idx];
	}
	const float mu = sum / static_cast<float>(std::max(win, 1));

	float var_sum = 0.0f;
	for (int i = 0; i < win; ++i) {
		int idx = (onset_head_ - 1 - i + kOnsetRingSize) % kOnsetRingSize;
		float d = onset_ring_[idx] - mu;
		var_sum += d * d;
	}
	const float sigma = std::sqrt(var_sum / static_cast<float>(std::max(win, 1)));

	const float sens = sensitivity_;
	const float k_thresh = 2.55f - 1.50f * sens;       // 2.55 (strict) .. 1.05 (sensitive)
	const float min_flux = 0.110f - 0.075f * sens;     // 0.110 .. 0.035
	const float threshold = std::max(mu + k_thresh * sigma, min_flux);

	// Dynamic refractory period locked to estimated BPM to suppress off-beat 16th-note double triggers
	float min_gap = 0.27f;
	if (bpm_conf_ > 0.32f && est_bpm_ >= 65.0f && est_bpm_ <= 190.0f) {
		const float period = 60.0f / est_bpm_;
		min_gap = std::clamp(period * 0.68f, 0.23f, 0.66f);
	}

	// Rising transient peak check
	if (audible && onset > threshold && onset >= prev_onset_ * 0.92f && sec_since_beat_ >= min_gap) {
		sec_since_beat_ = 0.0f;
		beat_flash_ = 1.0f;
		++total_beats_;

		const int total_beats_per_switch = std::max(1, group_size_ * switch_groups_);
		if (!have_anchor_) {
			have_anchor_ = true;
			beats_since_switch_ = 0; // Anchor on phrase Downbeat 1
		} else {
			++beats_since_switch_;
			if (beats_since_switch_ >= total_beats_per_switch) {
				beats_since_switch_ = 0;
				switch_flash_ = 1.0f;
				++total_switches_;
				++pending_switches_;
			}
		}
	}

	prev_onset_ = onset;
}

void BeatDetector::estimate_bpm_locked()
{
	const int n = onset_filled_;
	if (n < 160)
		return;

	// Build contiguous zero-mean onset series (stack-allocated, zero heap allocations)
	float s[kOnsetRingSize];
	float mean = 0.0f;
	const int start = (onset_head_ - n + kOnsetRingSize) % kOnsetRingSize;
	for (int i = 0; i < n; ++i) {
		float v = onset_ring_[(start + i) % kOnsetRingSize];
		s[i] = v;
		mean += v;
	}
	mean /= static_cast<float>(n);

	float energy = 0.0f;
	for (int i = 0; i < n; ++i) {
		s[i] -= mean;
		energy += s[i] * s[i];
	}
	if (energy < 1e-4f)
		return;

	auto autocorr_at = [&](int lag) -> float {
		if (lag <= 0 || lag >= n - 20)
			return 0.0f;
		float acc = 0.0f;
		const int cnt = n - lag;
		for (int i = 0; i < cnt; ++i) {
			acc += s[i] * s[i + lag];
		}
		return std::max(0.0f, acc / static_cast<float>(cnt));
	};

	// Evaluate lags 32..92 (187.5 BPM .. 65.2 BPM at 100 Hz hop rate)
	constexpr int kMinLag = 32;
	constexpr int kMaxLag = 92;
	float best_score = 0.0f;
	float score_sum = 0.0f;
	int best_lag = 50; // 120 BPM fallback

	for (int lag = kMinLag; lag <= kMaxLag; ++lag) {
		const float bpm_cand = 60.0f * kHopRateHz / static_cast<float>(lag);
		// Musical tempo prior favoring 90..175 BPM (pop/EDM/anime sweet spot) over half-time sub-harmonics
		const float diff = (bpm_cand - 128.0f) / 46.0f;
		const float prior = 0.60f + 0.40f * std::exp(-0.5f * diff * diff);

		float r1 = autocorr_at(lag);
		float r2 = autocorr_at(lag * 2);
		float score = (r1 + 0.38f * r2) * prior;
		score_sum += score;
		if (score > best_score) {
			best_score = score;
			best_lag = lag;
		}
	}

	// Half-time octave disambiguation: on kick-snare-kick-snare grooves (e.g. 140-185 BPM anime/rock),
	// lag=2T (half-time) can peak higher than lag=T. If lag=T/2 also has strong periodic energy, promote to true tempo!
	if (best_lag >= kMinLag * 2) {
		const int half_lag = static_cast<int>(std::lround(best_lag * 0.5f));
		if (half_lag >= kMinLag) {
			const float r_base = autocorr_at(best_lag);
			const float r_half = std::max(
				{autocorr_at(half_lag - 1), autocorr_at(half_lag), autocorr_at(half_lag + 1)});
			if (r_base > 1e-6f && r_half >= 0.52f * r_base) {
				int refined_half = half_lag;
				if (autocorr_at(half_lag - 1) > autocorr_at(refined_half))
					refined_half = half_lag - 1;
				if (autocorr_at(half_lag + 1) > autocorr_at(refined_half))
					refined_half = half_lag + 1;
				best_lag = refined_half;
			}
		}
	}

	const float avg_score = score_sum / static_cast<float>(kMaxLag - kMinLag + 1);
	if (best_score <= 1e-6f)
		return;

	const float conf = std::clamp((best_score - avg_score) / (best_score + 1e-5f), 0.0f, 1.0f);
	if (conf < 0.24f) {
		bpm_conf_ *= 0.92f;
		return;
	}

	// Parabolic refinement around best_lag for sub-frame BPM precision
	float refined_lag = static_cast<float>(best_lag);
	if (best_lag > kMinLag && best_lag < kMaxLag) {
		const float ym = autocorr_at(best_lag - 1);
		const float y0 = autocorr_at(best_lag);
		const float yp = autocorr_at(best_lag + 1);
		const float denom = (ym - 2.0f * y0 + yp);
		if (std::abs(denom) > 1e-6f) {
			const float delta = std::clamp(0.5f * (ym - yp) / denom, -0.5f, 0.5f);
			refined_lag += delta;
		}
	}

	const float new_bpm = std::clamp(60.0f * kHopRateHz / refined_lag, 65.0f, 188.0f);
	if (est_bpm_ < 1.0f || bpm_conf_ < 0.20f) {
		est_bpm_ = new_bpm;
	} else {
		est_bpm_ = est_bpm_ * 0.78f + new_bpm * 0.22f;
	}
	bpm_conf_ = bpm_conf_ * 0.70f + conf * 0.30f;
}

void BeatDetector::tick(float dt_sec)
{
	if (source_removed_flag_.exchange(false, std::memory_order_acq_rel)) {
		detach();
	}

	bool want_retry = false;
	{
		std::lock_guard<std::mutex> block(bind_mutex_);
		if (desired_enabled_ && bound_mix_idx_ < 0 && !bound_src_) {
			retry_accum_sec_ += dt_sec;
			if (retry_accum_sec_ >= 1.5f) {
				retry_accum_sec_ = 0.0f;
				want_retry = true;
			}
		}
	}
	if (want_retry) {
		try_attach();
	}

	std::lock_guard<std::mutex> dlock(dsp_mutex_);
	const float decay = std::exp(-dt_sec * 8.5f);
	beat_flash_ *= decay;
	if (beat_flash_ < 0.005f)
		beat_flash_ = 0.0f;
	switch_flash_ *= std::exp(-dt_sec * 4.5f);
	if (switch_flash_ < 0.005f)
		switch_flash_ = 0.0f;

	// Smoothly decay level meter if audio callback stops firing (e.g. muted/unplugged source)
	sec_since_callback_ += dt_sec;
	if (sec_since_callback_ > 0.20f) {
		sec_since_audio_ += dt_sec;
		level_01_ *= std::exp(-dt_sec * 6.0f);
		if (level_01_ < 0.002f)
			level_01_ = 0.0f;
		if (sec_since_audio_ > 3.5f) {
			have_anchor_ = false;
			beats_since_switch_ = 0;
			bpm_conf_ *= std::exp(-dt_sec * 1.5f);
			if (bpm_conf_ < 0.08f) {
				est_bpm_ = 0.0f;
				bpm_conf_ = 0.0f;
			}
		}
	}
}

bool BeatDetector::consume_switch_trigger(float &out_estimated_bpm)
{
	std::lock_guard<std::mutex> dlock(dsp_mutex_);
	if (pending_switches_ == 0)
		return false;
	pending_switches_ = 0;
	out_estimated_bpm = (bpm_conf_ >= 0.22f) ? est_bpm_ : 0.0f;
	return true;
}

BeatTelemetry BeatDetector::telemetry() const
{
	BeatTelemetry t{};
	{
		std::lock_guard<std::mutex> block(bind_mutex_);
		t.enabled = desired_enabled_;
	}
	t.bound = is_bound_.load(std::memory_order_acquire);

	std::lock_guard<std::mutex> dlock(dsp_mutex_);
	t.signal_active = (sec_since_audio_ < 0.45f) && (level_01_ > 0.01f);
	t.level_01 = level_01_;
	t.beat_flash = beat_flash_;
	t.switch_flash = switch_flash_;
	t.bpm = (bpm_conf_ >= 0.22f) ? est_bpm_ : 0.0f;
	t.bpm_confidence = bpm_conf_;
	t.group_size = group_size_;
	t.switch_groups = switch_groups_;
	t.total_beats = total_beats_;
	t.total_switches = total_switches_;

	if (have_anchor_) {
		const int gs = std::max(1, group_size_);
		t.beat_in_group = (beats_since_switch_ % gs) + 1;
		t.group_in_cycle = std::clamp((beats_since_switch_ / gs) + 1, 1, std::max(1, switch_groups_));
	} else {
		t.beat_in_group = 0;
		t.group_in_cycle = 0;
	}
	return t;
}

} // namespace ovfx
