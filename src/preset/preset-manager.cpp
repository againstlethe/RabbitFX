/*
 * RabbitFX - Open Preset & Paid Preset Pack Manager (.ovfxpreset / .ovfxpack)
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "preset-manager.hpp"

#include <obs-module.h>
#include <plugin-support.h>

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>

#include "../ui/i18n.hpp"

#include <QUrl>

#include <algorithm>
#include <cmath>

namespace ovfx {

bool PresetAssetLayer::is_remote() const
{
	QString u = QString::fromStdString(url).trimmed().toLower();
	return u.startsWith("https://") || u.startsWith("http://");
}

bool PresetAssetLayer::is_video() const
{
	QString t = QString::fromStdString(type).trimmed().toLower();
	if (t == "video" || t == "media" || t == "movie")
		return true;
	if (t == "image" || t == "img" || t == "photo")
		return false;

	auto check_ext = [](const std::string &src) -> bool {
		QString s = QString::fromStdString(src);
		int q = s.indexOf('?');
		if (q >= 0)
			s = s.left(q);
		QString ext = QFileInfo(s).suffix().toLower();
		return ext == "mp4" || ext == "webm" || ext == "mov" || ext == "mkv" || ext == "avi" || ext == "flv" ||
		       ext == "m4v" || ext == "gif";
	};
	if (!filename.empty() && check_ext(filename))
		return true;
	if (!url.empty() && check_ext(url))
		return true;
	if (!local_path.empty() && check_ext(local_path))
		return true;
	return false;
}

namespace {

PresetAssetLayer parse_asset_layer_json(const QJsonObject &o, const QString &preset_dir,
					const QString &default_placement, const QString &default_name)
{
	PresetAssetLayer L;
	L.name = o.value("name").toString(default_name).trimmed().toStdString();
	if (L.name.empty())
		L.name = default_name.toStdString();
	L.placement = o.value("placement").toString(default_placement).trimmed().toLower().toStdString();
	if (L.placement != "bg" && L.placement != "fg" && L.placement != "ui")
		L.placement = default_placement.toStdString();
	L.type = o.value("type").toString("auto").trimmed().toLower().toStdString();
	L.url = o.value("url").toString("").trimmed().toStdString();
	L.filename = o.value("filename").toString("").trimmed().toStdString();
	L.sha256 = o.value("sha256").toString("").trimmed().toLower().toStdString();
	L.fit = o.value("fit").toString("cover").trimmed().toLower().toStdString();
	L.blend = o.value("blend").toString("normal").trimmed().toLower().toStdString();
	L.loop = o.value("loop").toBool(true);
	L.visible = o.value("visible").toBool(true);
	L.blur = static_cast<float>(o.value("blur").toDouble(0.0));
	L.brightness = static_cast<float>(o.value("brightness").toDouble(o.value("exposure").toDouble(0.0)));
	L.pos_x = static_cast<float>(o.value("pos_x").toDouble(0.5));
	L.pos_y = static_cast<float>(o.value("pos_y").toDouble(0.5));
	L.scale_x = static_cast<float>(o.value("scale_x").toDouble(1.0));
	L.scale_y = static_cast<float>(o.value("scale_y").toDouble(1.0));

	QString lp = o.value("path").toString(o.value("local_path").toString("")).trimmed();
	if (!lp.isEmpty()) {
		if (!QFileInfo(lp).isAbsolute() && !preset_dir.isEmpty()) {
			lp = QDir(preset_dir).absoluteFilePath(lp);
		}
		L.local_path = lp.toStdString();
	}
	return L;
}

QJsonObject asset_layer_to_json(const PresetAssetLayer &L, const QString &preset_dir)
{
	QJsonObject o;
	o["name"] = QString::fromStdString(L.name);
	o["placement"] = QString::fromStdString(L.placement);
	o["type"] = QString::fromStdString(L.type);
	if (!L.url.empty())
		o["url"] = QString::fromStdString(L.url);
	if (!L.local_path.empty()) {
		QString lp = QString::fromStdString(L.local_path);
		if (!preset_dir.isEmpty()) {
			QString rel = QDir(preset_dir).relativeFilePath(lp);
			if (!rel.startsWith(".."))
				lp = rel;
		}
		o["path"] = lp;
	}
	if (!L.filename.empty())
		o["filename"] = QString::fromStdString(L.filename);
	if (!L.sha256.empty())
		o["sha256"] = QString::fromStdString(L.sha256);
	o["fit"] = QString::fromStdString(L.fit);
	o["blend"] = QString::fromStdString(L.blend);
	o["loop"] = L.loop;
	o["visible"] = L.visible;
	o["blur"] = static_cast<double>(L.blur);
	if (std::abs(L.brightness) > 0.005f)
		o["brightness"] = static_cast<double>(L.brightness);
	if (L.fit == "none") {
		o["pos_x"] = static_cast<double>(L.pos_x);
		o["pos_y"] = static_cast<double>(L.pos_y);
		o["scale_x"] = static_cast<double>(L.scale_x);
		o["scale_y"] = static_cast<double>(L.scale_y);
	}
	return o;
}

QJsonArray color_to_json(const Color3 &c)
{
	QJsonArray a;
	a.append(static_cast<double>(c.r));
	a.append(static_cast<double>(c.g));
	a.append(static_cast<double>(c.b));
	return a;
}

Color3 color_from_json(const QJsonObject &obj, const QString &key, const Color3 &def)
{
	if (!obj.contains(key))
		return def;
	const QJsonValue v = obj.value(key);
	if (v.isArray()) {
		const QJsonArray a = v.toArray();
		if (a.size() >= 3) {
			return {
				static_cast<float>(a[0].toDouble(def.r)),
				static_cast<float>(a[1].toDouble(def.g)),
				static_cast<float>(a[2].toDouble(def.b)),
			};
		}
	} else if (v.isString()) {
		QString hex = v.toString().trimmed();
		if (hex.startsWith('#'))
			hex.remove(0, 1);
		bool ok = false;
		uint32_t rgb = hex.toUInt(&ok, 16);
		if (ok)
			return Color3::from_hex(rgb);
	}
	return def;
}

float f_get(const QJsonObject &o, const QString &k, float def)
{
	return static_cast<float>(o.value(k).toDouble(static_cast<double>(def)));
}

bool b_get(const QJsonObject &o, const QString &k, bool def)
{
	return o.value(k).toBool(def);
}

QJsonObject params_to_json(const FxParams &p, const QString &preset_dir)
{
	QJsonObject o;
	o["master_strength"] = p.master_strength;
	o["char_exposure"] = p.char_exposure;
	o["bg_exposure"] = p.bg_exposure;
	o["integration_mix"] = p.integration_mix;
	o["atmosphere_mix"] = p.atmosphere_mix;
	o["light_angle_deg"] = p.light_angle_deg;
	o["light_elevation"] = p.light_elevation;
	o["light_color"] = color_to_json(p.light_color);
	o["shadow_color"] = color_to_json(p.shadow_color);

	o["sculpture_enabled"] = p.sculpture_enabled;
	o["bg_ambient_dim"] = p.bg_ambient_dim;
	o["char_ambient_dim"] = p.char_ambient_dim;
	o["char_dir_shade"] = p.char_dir_shade;
	o["key_pool_strength"] = p.key_pool_strength;
	o["key_pool_radius"] = p.key_pool_radius;
	o["key_pool_x"] = p.key_pool_x;
	o["key_pool_y"] = p.key_pool_y;
	o["shadow_depth_tint"] = p.shadow_depth_tint;

	o["depth_enabled"] = p.depth_enabled;
	o["bg_blur_radius"] = p.bg_blur_radius;
	o["bg_bokeh_boost"] = p.bg_bokeh_boost;
	o["fg_blur_radius"] = p.fg_blur_radius;
	o["fg_bokeh_boost"] = p.fg_bokeh_boost;
	o["aerial_haze_strength"] = p.aerial_haze_strength;
	o["aerial_haze_gradient"] = p.aerial_haze_gradient;
	o["aerial_haze_color"] = color_to_json(p.aerial_haze_color);
	o["parallax_enabled"] = p.parallax_enabled;
	o["parallax_amount"] = p.parallax_amount;
	o["parallax_speed"] = p.parallax_speed;

	o["integration_enabled"] = p.integration_enabled;
	o["light_wrap_strength"] = p.light_wrap_strength;
	o["light_wrap_width"] = p.light_wrap_width;
	o["light_wrap_bg_tint"] = p.light_wrap_bg_tint;

	o["rim_strength"] = p.rim_strength;
	o["rim_width"] = p.rim_width;
	o["rim_softness"] = p.rim_softness;
	o["rim_opacity"] = p.rim_opacity;
	o["rim_bg_modulate"] = p.rim_bg_modulate;
	o["rim_color"] = color_to_json(p.rim_color);
	o["rim_use_master_light"] = p.rim_use_master_light;

	o["color_trace_strength"] = p.color_trace_strength;
	o["edge_soften"] = p.edge_soften;
	o["black_lift"] = p.black_lift;
	o["shadow_tint_strength"] = p.shadow_tint_strength;
	o["bg_color_match"] = p.bg_color_match;

	o["cast_shadow_strength"] = p.cast_shadow_strength;
	o["cast_shadow_offset"] = p.cast_shadow_offset;
	o["cast_shadow_blur"] = p.cast_shadow_blur;

	o["light_fx_enabled"] = p.light_fx_enabled;
	o["bloom_strength"] = p.bloom_strength;
	o["bloom_threshold"] = p.bloom_threshold;
	o["bloom_soft_knee"] = p.bloom_soft_knee;
	o["bloom_radius"] = p.bloom_radius;
	o["bloom_wide_veil"] = p.bloom_wide_veil;
	o["bloom_tint_strength"] = p.bloom_tint_strength;
	o["bloom_tint_color"] = color_to_json(p.bloom_tint_color);

	o["diffusion_strength"] = p.diffusion_strength;
	o["diffusion_softlight"] = p.diffusion_softlight;
	o["face_guard_strength"] = p.face_guard_strength;

	o["halation_strength"] = p.halation_strength;
	o["halation_color"] = color_to_json(p.halation_color);

	o["para_warm_strength"] = p.para_warm_strength;
	o["para_warm_color"] = color_to_json(p.para_warm_color);
	o["para_cool_strength"] = p.para_cool_strength;
	o["para_cool_color"] = color_to_json(p.para_cool_color);
	o["para_use_master_light"] = p.para_use_master_light;

	o["god_rays_strength"] = p.god_rays_strength;
	o["god_rays_spread"] = p.god_rays_spread;
	o["dust_back_strength"] = p.dust_back_strength;
	o["dust_front_strength"] = p.dust_front_strength;
	o["dust_speed"] = p.dust_speed;

	o["lens_enabled"] = p.lens_enabled;
	o["chromatic_aberration"] = p.chromatic_aberration;
	o["ca_center_guard"] = p.ca_center_guard;
	o["vignette_strength"] = p.vignette_strength;
	o["vignette_softness"] = p.vignette_softness;
	o["vignette_color"] = color_to_json(p.vignette_color);
	o["grain_strength"] = p.grain_strength;
	o["grain_size"] = p.grain_size;
	if (p.sharpen_strength > 0.001f)
		o["sharpen_strength"] = p.sharpen_strength;

	o["color_enabled"] = p.color_enabled;
	o["exposure"] = p.exposure;
	o["contrast"] = p.contrast;
	o["toe_crush"] = p.toe_crush;
	o["saturation"] = p.saturation;
	o["temperature"] = p.temperature;
	o["tint"] = p.tint;
	o["filmic_rolloff"] = p.filmic_rolloff;
	o["highlight_tint_strength"] = p.highlight_tint_strength;
	o["highlight_tint_color"] = color_to_json(p.highlight_tint_color);
	o["lift"] = color_to_json(p.lift);
	o["gamma"] = color_to_json(p.gamma);
	o["gain"] = color_to_json(p.gain);

	QString lut = QString::fromStdString(p.lut_path);
	if (!lut.isEmpty() && !preset_dir.isEmpty()) {
		QDir dir(preset_dir);
		QString rel = dir.relativeFilePath(lut);
		if (!rel.startsWith(".."))
			lut = rel;
	}
	o["lut_path"] = lut;
	o["lut_strength"] = p.lut_strength;

	o["special_fx_enabled"] = p.special_fx_enabled;
	o["fx_fisheye"] = p.fx_fisheye;
	o["fx_crt_curvature"] = p.fx_crt_curvature;
	o["fx_scanlines"] = p.fx_scanlines;
	o["fx_glitch"] = p.fx_glitch;
	o["fx_signal_wave"] = p.fx_signal_wave;
	o["fx_flicker"] = p.fx_flicker;
	if (p.fx_mosaic > 0.5f) {
		o["fx_mosaic"] = p.fx_mosaic;
		o["fx_mosaic_target"] = p.fx_mosaic_target;
	}

	o["stage_enabled"] = p.stage_enabled;
	o["stage_beam_strength"] = p.stage_beam_strength;
	o["stage_beam_count"] = p.stage_beam_count;
	o["stage_beam_width"] = p.stage_beam_width;
	o["stage_sweep_speed"] = p.stage_sweep_speed;
	o["stage_spotlight"] = p.stage_spotlight;
	o["stage_floor_glow"] = p.stage_floor_glow;
	o["stage_pulse"] = p.stage_pulse;
	o["stage_color_a"] = color_to_json(p.stage_color_a);
	o["stage_color_b"] = color_to_json(p.stage_color_b);

	o["spot_enabled"] = p.spot_enabled;
	o["spot_x"] = p.spot_x;
	o["spot_y"] = p.spot_y;
	o["spot_radius"] = p.spot_radius;
	o["spot_softness"] = p.spot_softness;
	o["spot_aspect"] = p.spot_aspect;
	o["spot_outside_darkness"] = p.spot_outside_darkness;
	o["spot_intensity"] = p.spot_intensity;
	o["spot_beam_haze"] = p.spot_beam_haze;
	o["spot_color"] = color_to_json(p.spot_color);
	return o;
}

FxParams params_from_json(const QJsonObject &o, const QString &preset_dir)
{
	FxParams p{};
	p.master_strength = f_get(o, "master_strength", p.master_strength);
	p.char_exposure = f_get(o, "char_exposure", p.char_exposure);
	p.bg_exposure = f_get(o, "bg_exposure", p.bg_exposure);
	p.integration_mix = f_get(o, "integration_mix", p.integration_mix);
	p.atmosphere_mix = f_get(o, "atmosphere_mix", p.atmosphere_mix);
	p.light_angle_deg = f_get(o, "light_angle_deg", p.light_angle_deg);
	p.light_elevation = f_get(o, "light_elevation", p.light_elevation);
	p.light_color = color_from_json(o, "light_color", p.light_color);
	p.shadow_color = color_from_json(o, "shadow_color", p.shadow_color);

	p.sculpture_enabled = b_get(o, "sculpture_enabled", p.sculpture_enabled);
	p.bg_ambient_dim = f_get(o, "bg_ambient_dim", p.bg_ambient_dim);
	p.char_ambient_dim = f_get(o, "char_ambient_dim", p.char_ambient_dim);
	p.char_dir_shade = f_get(o, "char_dir_shade", p.char_dir_shade);
	p.key_pool_strength = f_get(o, "key_pool_strength", p.key_pool_strength);
	p.key_pool_radius = f_get(o, "key_pool_radius", p.key_pool_radius);
	p.key_pool_x = f_get(o, "key_pool_x", p.key_pool_x);
	p.key_pool_y = f_get(o, "key_pool_y", p.key_pool_y);
	p.shadow_depth_tint = f_get(o, "shadow_depth_tint", p.shadow_depth_tint);

	p.depth_enabled = b_get(o, "depth_enabled", p.depth_enabled);
	p.bg_blur_radius = f_get(o, "bg_blur_radius", p.bg_blur_radius);
	p.bg_bokeh_boost = f_get(o, "bg_bokeh_boost", p.bg_bokeh_boost);
	p.fg_blur_radius = f_get(o, "fg_blur_radius", p.fg_blur_radius);
	p.fg_bokeh_boost = f_get(o, "fg_bokeh_boost", p.fg_bokeh_boost);
	p.aerial_haze_strength = f_get(o, "aerial_haze_strength", p.aerial_haze_strength);
	p.aerial_haze_gradient = f_get(o, "aerial_haze_gradient", p.aerial_haze_gradient);
	p.aerial_haze_color = color_from_json(o, "aerial_haze_color", p.aerial_haze_color);
	p.parallax_enabled = b_get(o, "parallax_enabled", p.parallax_enabled);
	p.parallax_amount = f_get(o, "parallax_amount", p.parallax_amount);
	p.parallax_speed = f_get(o, "parallax_speed", p.parallax_speed);

	p.integration_enabled = b_get(o, "integration_enabled", p.integration_enabled);
	p.light_wrap_strength = f_get(o, "light_wrap_strength", p.light_wrap_strength);
	p.light_wrap_width = f_get(o, "light_wrap_width", p.light_wrap_width);
	p.light_wrap_bg_tint = f_get(o, "light_wrap_bg_tint", p.light_wrap_bg_tint);

	p.rim_strength = f_get(o, "rim_strength", p.rim_strength);
	p.rim_width = f_get(o, "rim_width", p.rim_width);
	p.rim_softness = f_get(o, "rim_softness", p.rim_softness);
	p.rim_opacity = f_get(o, "rim_opacity", p.rim_opacity);
	p.rim_bg_modulate = f_get(o, "rim_bg_modulate", p.rim_bg_modulate);
	p.rim_color = color_from_json(o, "rim_color", p.rim_color);
	p.rim_use_master_light = b_get(o, "rim_use_master_light", p.rim_use_master_light);

	p.color_trace_strength = f_get(o, "color_trace_strength", p.color_trace_strength);
	p.edge_soften = f_get(o, "edge_soften", p.edge_soften);
	p.black_lift = f_get(o, "black_lift", p.black_lift);
	p.shadow_tint_strength = f_get(o, "shadow_tint_strength", p.shadow_tint_strength);
	p.bg_color_match = f_get(o, "bg_color_match", p.bg_color_match);

	p.cast_shadow_strength = f_get(o, "cast_shadow_strength", p.cast_shadow_strength);
	p.cast_shadow_offset = f_get(o, "cast_shadow_offset", p.cast_shadow_offset);
	p.cast_shadow_blur = f_get(o, "cast_shadow_blur", p.cast_shadow_blur);

	p.light_fx_enabled = b_get(o, "light_fx_enabled", p.light_fx_enabled);
	p.bloom_strength = f_get(o, "bloom_strength", p.bloom_strength);
	p.bloom_threshold = f_get(o, "bloom_threshold", p.bloom_threshold);
	p.bloom_soft_knee = f_get(o, "bloom_soft_knee", p.bloom_soft_knee);
	p.bloom_radius = f_get(o, "bloom_radius", p.bloom_radius);
	p.bloom_wide_veil = f_get(o, "bloom_wide_veil", p.bloom_wide_veil);
	p.bloom_tint_strength = f_get(o, "bloom_tint_strength", p.bloom_tint_strength);
	p.bloom_tint_color = color_from_json(o, "bloom_tint_color", p.bloom_tint_color);

	p.diffusion_strength = f_get(o, "diffusion_strength", p.diffusion_strength);
	p.diffusion_softlight = f_get(o, "diffusion_softlight", p.diffusion_softlight);
	p.face_guard_strength = f_get(o, "face_guard_strength", p.face_guard_strength);

	p.halation_strength = f_get(o, "halation_strength", p.halation_strength);
	p.halation_color = color_from_json(o, "halation_color", p.halation_color);

	p.para_warm_strength = f_get(o, "para_warm_strength", p.para_warm_strength);
	p.para_warm_color = color_from_json(o, "para_warm_color", p.para_warm_color);
	p.para_cool_strength = f_get(o, "para_cool_strength", p.para_cool_strength);
	p.para_cool_color = color_from_json(o, "para_cool_color", p.para_cool_color);
	p.para_use_master_light = b_get(o, "para_use_master_light", p.para_use_master_light);

	p.god_rays_strength = f_get(o, "god_rays_strength", p.god_rays_strength);
	p.god_rays_spread = f_get(o, "god_rays_spread", p.god_rays_spread);
	p.dust_back_strength = f_get(o, "dust_back_strength", p.dust_back_strength);
	p.dust_front_strength = f_get(o, "dust_front_strength", p.dust_front_strength);
	p.dust_speed = f_get(o, "dust_speed", p.dust_speed);

	p.lens_enabled = b_get(o, "lens_enabled", p.lens_enabled);
	p.chromatic_aberration = f_get(o, "chromatic_aberration", p.chromatic_aberration);
	p.ca_center_guard = f_get(o, "ca_center_guard", p.ca_center_guard);
	p.vignette_strength = f_get(o, "vignette_strength", p.vignette_strength);
	p.vignette_softness = f_get(o, "vignette_softness", p.vignette_softness);
	p.vignette_color = color_from_json(o, "vignette_color", p.vignette_color);
	p.grain_strength = f_get(o, "grain_strength", p.grain_strength);
	p.grain_size = f_get(o, "grain_size", p.grain_size);
	p.sharpen_strength = std::clamp(f_get(o, "sharpen_strength", p.sharpen_strength), 0.0f, 1.50f);

	p.color_enabled = b_get(o, "color_enabled", p.color_enabled);
	p.exposure = f_get(o, "exposure", p.exposure);
	p.contrast = f_get(o, "contrast", p.contrast);
	p.toe_crush = f_get(o, "toe_crush", p.toe_crush);
	p.saturation = f_get(o, "saturation", p.saturation);
	p.temperature = f_get(o, "temperature", p.temperature);
	p.tint = f_get(o, "tint", p.tint);
	p.filmic_rolloff = f_get(o, "filmic_rolloff", p.filmic_rolloff);
	p.highlight_tint_strength = f_get(o, "highlight_tint_strength", p.highlight_tint_strength);
	p.highlight_tint_color = color_from_json(o, "highlight_tint_color", p.highlight_tint_color);
	p.lift = color_from_json(o, "lift", p.lift);
	p.gamma = color_from_json(o, "gamma", p.gamma);
	p.gain = color_from_json(o, "gain", p.gain);

	QString lut = o.value("lut_path").toString();
	if (!lut.isEmpty() && !QFileInfo(lut).isAbsolute() && !preset_dir.isEmpty()) {
		lut = QDir(preset_dir).absoluteFilePath(lut);
	}
	p.lut_path = lut.toStdString();
	p.lut_strength = f_get(o, "lut_strength", p.lut_strength);

	p.special_fx_enabled = b_get(o, "special_fx_enabled", p.special_fx_enabled);
	p.fx_fisheye = f_get(o, "fx_fisheye", p.fx_fisheye);
	p.fx_crt_curvature = f_get(o, "fx_crt_curvature", p.fx_crt_curvature);
	p.fx_scanlines = f_get(o, "fx_scanlines", p.fx_scanlines);
	p.fx_glitch = f_get(o, "fx_glitch", p.fx_glitch);
	p.fx_signal_wave = f_get(o, "fx_signal_wave", p.fx_signal_wave);
	p.fx_flicker = f_get(o, "fx_flicker", p.fx_flicker);
	p.fx_mosaic = std::clamp(f_get(o, "fx_mosaic", p.fx_mosaic), 0.0f, 64.0f);
	p.fx_mosaic_target = std::clamp(o.value("fx_mosaic_target").toInt(p.fx_mosaic_target), 0, 3);

	p.stage_enabled = b_get(o, "stage_enabled", p.stage_enabled);
	p.stage_beam_strength = f_get(o, "stage_beam_strength", p.stage_beam_strength);
	p.stage_beam_count = f_get(o, "stage_beam_count", p.stage_beam_count);
	p.stage_beam_width = f_get(o, "stage_beam_width", p.stage_beam_width);
	p.stage_sweep_speed = f_get(o, "stage_sweep_speed", p.stage_sweep_speed);
	p.stage_spotlight = f_get(o, "stage_spotlight", p.stage_spotlight);
	p.stage_floor_glow = f_get(o, "stage_floor_glow", p.stage_floor_glow);
	p.stage_pulse = f_get(o, "stage_pulse", p.stage_pulse);
	p.stage_color_a = color_from_json(o, "stage_color_a", p.stage_color_a);
	p.stage_color_b = color_from_json(o, "stage_color_b", p.stage_color_b);

	p.spot_enabled = b_get(o, "spot_enabled", p.spot_enabled);
	p.spot_x = f_get(o, "spot_x", p.spot_x);
	p.spot_y = f_get(o, "spot_y", p.spot_y);
	p.spot_radius = f_get(o, "spot_radius", p.spot_radius);
	p.spot_softness = f_get(o, "spot_softness", p.spot_softness);
	p.spot_aspect = f_get(o, "spot_aspect", p.spot_aspect);
	p.spot_outside_darkness = f_get(o, "spot_outside_darkness", p.spot_outside_darkness);
	p.spot_intensity = f_get(o, "spot_intensity", p.spot_intensity);
	p.spot_beam_haze = f_get(o, "spot_beam_haze", p.spot_beam_haze);
	p.spot_color = color_from_json(o, "spot_color", p.spot_color);
	return p;
}

} // namespace

PresetManager &PresetManager::instance()
{
	static PresetManager mgr;
	return mgr;
}

std::string PresetManager::user_presets_dir() const
{
	QDir d(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation));
	QString path = d.filePath("rabbitfx/presets");
	QDir().mkpath(path);
	return path.toStdString();
}

std::string PresetManager::builtin_presets_dir() const
{
	char *p = obs_module_file("presets");
	if (!p)
		return "";
	std::string res(p);
	bfree(p);
	return res;
}

void PresetManager::reload()
{
	presets_.clear();
	scan_directory(builtin_presets_dir(), true);
	scan_directory(user_presets_dir(), false);

	// Backward compatibility: read-only scan of legacy pre-rename user preset folder if present
	QDir legacy_root(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation));
	QString legacy_path = legacy_root.filePath("obs-vtuber-fx/presets");
	if (QDir(legacy_path).exists()) {
		scan_directory(legacy_path.toStdString(), false);
	}

	std::sort(presets_.begin(), presets_.end(), [](const PresetEntry &a, const PresetEntry &b) {
		if (a.is_builtin != b.is_builtin)
			return a.is_builtin > b.is_builtin;
		if (a.pack_name != b.pack_name)
			return a.pack_name < b.pack_name;
		return a.file_path < b.file_path;
	});
}

void PresetManager::scan_directory(const std::string &dir_path, bool is_builtin)
{
	if (dir_path.empty())
		return;
	QDir root(QString::fromStdString(dir_path));
	if (!root.exists())
		return;

	QDirIterator it(root.absolutePath(), QStringList() << "*.ovfxpreset" << "*.rfxpreset" << "*.json", QDir::Files,
			QDirIterator::Subdirectories);
	while (it.hasNext()) {
		QString fp = it.next();
		if (QFileInfo(fp).fileName().compare("pack.json", Qt::CaseInsensitive) == 0)
			continue;

		PresetEntry entry;
		if (parse_preset_file(fp.toStdString(), is_builtin, entry)) {
			auto existing = std::find_if(presets_.begin(), presets_.end(),
						     [&](const PresetEntry &e) { return e.id == entry.id; });
			if (existing == presets_.end())
				presets_.push_back(std::move(entry));
		}
	}
}

bool PresetManager::parse_preset_file(const std::string &file_path, bool is_builtin, PresetEntry &out)
{
	QFile f(QString::fromStdString(file_path));
	if (!f.open(QIODevice::ReadOnly))
		return false;

	QJsonParseError err{};
	QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
	if (err.error != QJsonParseError::NoError || !doc.isObject())
		return false;

	QJsonObject root = doc.object();
	if (!root.contains("params") || !root.value("params").isObject())
		return false;

	QFileInfo fi(QString::fromStdString(file_path));
	QString preset_dir = fi.absolutePath();

	out.file_path = file_path;
	out.is_builtin = is_builtin;
	out.id = root.value("id").toString(fi.completeBaseName()).toStdString();
	out.name = root.value("name").toString(fi.completeBaseName()).toStdString();
	out.author = root.value("author").toString(LQ("未知作者", "Unknown")).toStdString();
	out.pack_name = root.value("pack")
				.toString(is_builtin ? LQ("内置免费预设", "Built-in Free")
						     : LQ("已导入预设", "Imported Presets"))
				.toStdString();
	out.category = root.value("category").toString(LQ("剧场影调", "Cinema")).toStdString();
	out.description = root.value("description").toString("").toStdString();
	out.version = root.value("version").toString("2.0").toStdString();
	out.store_url = root.value("store_url").toString("").toStdString();
	out.is_pack_item = !is_builtin && root.contains("pack");

	QString thumb = root.value("thumbnail").toString();
	if (!thumb.isEmpty()) {
		QString abs_t = QFileInfo(thumb).isAbsolute() ? thumb : QDir(preset_dir).absoluteFilePath(thumb);
		if (QFileInfo::exists(abs_t))
			out.thumbnail_path = abs_t.toStdString();
	}

	out.params = params_from_json(root.value("params").toObject(), preset_dir);
	out.params.active_preset_id = out.id;

	// Optional bundled / S3 cloud multi-layer scene assets (supports both "layers" array and shorthand background/foreground)
	out.asset_layers.clear();
	if (root.contains("assets") && root.value("assets").isObject()) {
		QJsonObject assets = root.value("assets").toObject();
		if (assets.contains("background") && assets.value("background").isObject()) {
			auto L = parse_asset_layer_json(assets.value("background").toObject(), preset_dir, "bg",
							LQ("预设背景", "Preset BG"));
			if (!L.url.empty() || !L.local_path.empty())
				out.asset_layers.push_back(std::move(L));
		}
		if (assets.contains("layers") && assets.value("layers").isArray()) {
			QJsonArray arr = assets.value("layers").toArray();
			int idx = 1;
			for (const QJsonValue &v : arr) {
				if (!v.isObject())
					continue;
				auto L = parse_asset_layer_json(v.toObject(), preset_dir, "bg",
								LQ("预设图层%1", "Preset Layer %1").arg(idx++));
				if (!L.url.empty() || !L.local_path.empty())
					out.asset_layers.push_back(std::move(L));
			}
		}
		if (assets.contains("foreground") && assets.value("foreground").isObject()) {
			auto L = parse_asset_layer_json(assets.value("foreground").toObject(), preset_dir, "fg",
							LQ("预设前景", "Preset FG"));
			if (!L.url.empty() || !L.local_path.empty())
				out.asset_layers.push_back(std::move(L));
		}
	}
	return true;
}

const PresetEntry *PresetManager::find_by_id(const std::string &id) const
{
	for (const auto &e : presets_) {
		if (e.id == id)
			return &e;
	}
	return nullptr;
}

bool PresetManager::save_preset_file(const PresetEntry &entry, const std::string &dest_path,
				     std::string &err_out) const
{
	QFileInfo fi(QString::fromStdString(dest_path));
	QDir().mkpath(fi.absolutePath());

	QJsonObject root;
	root["schema"] = "rabbitfx/preset/v2";
	root["id"] = QString::fromStdString(entry.id);
	root["name"] = QString::fromStdString(entry.name);
	root["author"] = QString::fromStdString(entry.author);
	root["pack"] = QString::fromStdString(entry.pack_name);
	root["category"] = QString::fromStdString(entry.category);
	root["description"] = QString::fromStdString(entry.description);
	root["version"] = QString::fromStdString(entry.version);
	if (!entry.store_url.empty())
		root["store_url"] = QString::fromStdString(entry.store_url);
	if (!entry.asset_layers.empty()) {
		QJsonArray arr;
		for (const auto &L : entry.asset_layers) {
			if (!L.url.empty() || !L.local_path.empty())
				arr.append(asset_layer_to_json(L, fi.absolutePath()));
		}
		if (!arr.isEmpty()) {
			QJsonObject assets;
			assets["layers"] = arr;
			root["assets"] = assets;
		}
	}
	root["params"] = params_to_json(entry.params, fi.absolutePath());

	QFile f(QString::fromStdString(dest_path));
	if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		err_out = L("无法写入预设文件，请检查路径权限。",
			    "Failed to write preset file. Please check folder permissions.");
		return false;
	}
	f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
	f.close();
	return true;
}

bool PresetManager::import_preset_or_pack(const std::string &src_path, std::string &msg_out)
{
	QFileInfo fi(QString::fromStdString(src_path));
	if (!fi.exists()) {
		msg_out = L("所选文件不存在。", "Selected file does not exist.");
		return false;
	}

	QString user_dir = QString::fromStdString(user_presets_dir());
	QString ext = fi.suffix().toLower();

	if (ext == "ovfxpreset" || ext == "rfxpreset" || ext == "json") {
		PresetEntry test;
		if (!parse_preset_file(src_path, false, test)) {
			msg_out = L("不是有效的 RabbitFX 预设文件。", "Not a valid RabbitFX preset file.");
			return false;
		}
		QString dst = QDir(user_dir).filePath(fi.fileName());
		QFile::remove(dst);
		if (!QFile::copy(fi.absoluteFilePath(), dst)) {
			msg_out = L("复制预设到用户目录失败。", "Failed to copy preset into user preset directory.");
			return false;
		}
		reload();
		msg_out = LS("已成功导入预设：", "Imported preset: ") + test.name;
		return true;
	}

	if (ext == "ovfxpack" || ext == "rfxpack" || ext == "zip") {
		QString pack_folder = QDir(user_dir).filePath("packs/" + fi.completeBaseName());
		QDir().mkpath(pack_folder);

		QProcess proc;
		proc.start("tar.exe", QStringList() << "-xf" << fi.absoluteFilePath() << "-C" << pack_folder);
		if (!proc.waitForFinished(15000) || proc.exitCode() != 0) {
			msg_out = L("解压预设包失败，请确认压缩包完整。",
				    "Failed to extract preset pack. Please verify the archive is intact.");
			return false;
		}

		reload();
		msg_out = LS("已成功导入预设包：", "Imported preset pack: ") + fi.completeBaseName().toStdString();
		return true;
	}

	msg_out = L("不支持的文件格式，请选择 .ovfxpreset、.rfxpreset、.ovfxpack、.rfxpack、.zip 或 .json 文件。",
		    "Unsupported format. Please select .ovfxpreset, .rfxpreset, .ovfxpack, .rfxpack, .zip, or .json.");
	return false;
}

bool PresetManager::delete_user_preset(const std::string &id)
{
	const PresetEntry *e = find_by_id(id);
	if (!e || e->is_builtin || e->file_path.empty())
		return false;
	bool ok = QFile::remove(QString::fromStdString(e->file_path));
	if (ok)
		reload();
	return ok;
}

std::string PresetManager::scene_bindings_path() const
{
	QDir d(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation));
	QString dir_path = d.filePath("rabbitfx");
	QDir().mkpath(dir_path);
	return QDir(dir_path).filePath("scene_presets.json").toStdString();
}

void PresetManager::ensure_scene_bindings_loaded() const
{
	if (scene_bindings_loaded_)
		return;
	scene_bindings_loaded_ = true;
	scene_bindings_.clear();
	auto_follow_scene_ = true;

	QFile f(QString::fromStdString(scene_bindings_path()));
	if (!f.open(QIODevice::ReadOnly))
		return;
	QJsonParseError err{};
	QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
	f.close();
	if (err.error != QJsonParseError::NoError || !doc.isObject())
		return;

	QJsonObject root = doc.object();
	auto_follow_scene_ = root.value("auto_follow_scene").toBool(true);
	QJsonObject cols = root.value("collections").toObject();
	for (auto cit = cols.begin(); cit != cols.end(); ++cit) {
		if (!cit.value().isObject())
			continue;
		std::string col_name = cit.key().toStdString();
		QJsonObject smap = cit.value().toObject();
		auto &dst = scene_bindings_[col_name];
		for (auto sit = smap.begin(); sit != smap.end(); ++sit) {
			QString pid = sit.value().toString("").trimmed();
			if (!pid.isEmpty())
				dst[sit.key().toStdString()] = pid.toStdString();
		}
	}
}

void PresetManager::save_scene_bindings() const
{
	QJsonObject cols;
	for (const auto &ckv : scene_bindings_) {
		if (ckv.second.empty())
			continue;
		QJsonObject smap;
		for (const auto &skv : ckv.second) {
			if (!skv.first.empty() && !skv.second.empty())
				smap[QString::fromStdString(skv.first)] = QString::fromStdString(skv.second);
		}
		if (!smap.isEmpty())
			cols[QString::fromStdString(ckv.first)] = smap;
	}

	QJsonObject root;
	root["schema"] = "rabbitfx/scene-presets/v1";
	root["auto_follow_scene"] = auto_follow_scene_;
	root["collections"] = cols;

	QFile f(QString::fromStdString(scene_bindings_path()));
	if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
		f.close();
	}
}

std::string PresetManager::get_scene_preset(const std::string &collection, const std::string &scene_name) const
{
	ensure_scene_bindings_loaded();
	auto cit = scene_bindings_.find(collection);
	if (cit == scene_bindings_.end())
		return "";
	auto sit = cit->second.find(scene_name);
	return (sit != cit->second.end()) ? sit->second : "";
}

void PresetManager::set_scene_preset(const std::string &collection, const std::string &scene_name,
				     const std::string &preset_id)
{
	ensure_scene_bindings_loaded();
	if (scene_name.empty())
		return;
	if (preset_id.empty()) {
		auto cit = scene_bindings_.find(collection);
		if (cit != scene_bindings_.end()) {
			cit->second.erase(scene_name);
			if (cit->second.empty())
				scene_bindings_.erase(cit);
		}
	} else {
		scene_bindings_[collection][scene_name] = preset_id;
	}
	save_scene_bindings();
}

std::unordered_map<std::string, std::string>
PresetManager::get_collection_scene_presets(const std::string &collection) const
{
	ensure_scene_bindings_loaded();
	auto cit = scene_bindings_.find(collection);
	return (cit != scene_bindings_.end()) ? cit->second : std::unordered_map<std::string, std::string>{};
}

bool PresetManager::auto_follow_scene() const
{
	ensure_scene_bindings_loaded();
	return auto_follow_scene_;
}

void PresetManager::set_auto_follow_scene(bool enabled)
{
	ensure_scene_bindings_loaded();
	if (auto_follow_scene_ == enabled)
		return;
	auto_follow_scene_ = enabled;
	save_scene_bindings();
}

std::vector<CameraShot> PresetManager::default_camera_shots()
{
	return {
		{"shot_wide", L("全景机位", "Wide Shot"), 0.0f, 0.0f, 1.00f, 0.0f, 0.65f, 0.0f, 0.0f, 0, 0.45f, 0.35f, ""},
		{"shot_medium", L("半身访谈", "Medium"), 0.0f, -0.07f, 1.28f, 0.0f, 0.75f, 3.0f, 0.06f, 0, 0.45f, 0.35f, ""},
		{"shot_closeup", L("表情特写", "Close-Up"), 0.0f, -0.14f, 1.68f, 0.0f, 0.95f, 8.5f, 0.10f, 0, 0.45f, 0.35f, ""},
		{"shot_left", L("左侧三分", "Left 1/3"), 0.14f, -0.05f, 1.26f, 0.0f, 0.80f, 3.5f, 0.05f, 0, 0.45f, 0.35f, ""},
		{"shot_right", L("右侧三分", "Right 1/3"), -0.14f, -0.05f, 1.26f, 0.0f, 0.80f, 3.5f, 0.05f, 0, 0.45f, 0.35f, ""},
		{"shot_dramatic", L("戏剧特写", "Dramatic"), 0.03f, -0.11f, 1.55f, -3.2f, 1.15f, 11.0f, 0.18f, 0, 0.45f, 0.35f, ""},
	};
}

std::string PresetManager::localized_shot_name(const CameraShot &shot)
{
	// Dynamic bilingual labels for unmodified built-in camera shots
	if (shot.id == "shot_wide" && (shot.name == "全景机位" || shot.name == "Wide Shot" || shot.name.empty()))
		return L("全景机位", "Wide Shot");
	if (shot.id == "shot_medium" && (shot.name == "半身访谈" || shot.name == "Medium" || shot.name.empty()))
		return L("半身访谈", "Medium");
	if (shot.id == "shot_closeup" && (shot.name == "表情特写" || shot.name == "Close-Up" || shot.name.empty()))
		return L("表情特写", "Close-Up");
	if (shot.id == "shot_left" && (shot.name == "左侧三分" || shot.name == "Left 1/3" || shot.name.empty()))
		return L("左侧三分", "Left 1/3");
	if (shot.id == "shot_right" && (shot.name == "右侧三分" || shot.name == "Right 1/3" || shot.name.empty()))
		return L("右侧三分", "Right 1/3");
	if (shot.id == "shot_dramatic" && (shot.name == "戏剧特写" || shot.name == "Dramatic" || shot.name.empty()))
		return L("戏剧特写", "Dramatic");
	return shot.name;
}

std::string PresetManager::camera_shots_path() const
{
	QDir d(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation));
	QString dir_path = d.filePath("rabbitfx");
	QDir().mkpath(dir_path);
	return QDir(dir_path).filePath("camera_shots.json").toStdString();
}

void PresetManager::ensure_camera_shots_loaded() const
{
	if (camera_shots_loaded_)
		return;
	camera_shots_loaded_ = true;
	camera_shots_.clear();

	QFile f(QString::fromStdString(camera_shots_path()));
	if (f.open(QIODevice::ReadOnly)) {
		QJsonParseError err{};
		QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
		f.close();
		if (err.error == QJsonParseError::NoError && doc.isObject()) {
			QJsonArray arr = doc.object().value("shots").toArray();
			for (const QJsonValue &v : arr) {
				if (!v.isObject())
					continue;
				QJsonObject o = v.toObject();
				CameraShot s;
				s.id = o.value("id").toString("").trimmed().toStdString();
				s.name = o.value("name").toString("").trimmed().toStdString();
				if (s.id.empty())
					continue;
				s.pan_x = std::clamp(f_get(o, "pan_x", 0.0f), -0.45f, 0.45f);
				s.pan_y = std::clamp(f_get(o, "pan_y", 0.0f), -0.45f, 0.45f);
				s.zoom = std::clamp(f_get(o, "zoom", 1.0f), 0.85f, 2.40f);
				s.roll_deg = std::clamp(f_get(o, "roll_deg", 0.0f), -15.0f, 15.0f);
				s.parallax = std::clamp(f_get(o, "parallax", 0.65f), 0.0f, 1.60f);
				s.dof_rack = std::clamp(f_get(o, "dof_rack", 0.0f), -8.0f, 24.0f);
				s.handheld = std::clamp(f_get(o, "handheld", 0.0f), 0.0f, 1.0f);
				s.motion_mode = std::clamp(o.value("motion_mode").toInt(0), 0, 7);
				s.motion_speed = std::clamp(f_get(o, "motion_speed", 0.45f), -2.0f, 2.0f);
				s.motion_amp = std::clamp(f_get(o, "motion_amp", 0.35f), 0.0f, 1.50f);
				s.linked_preset_id = o.value("linked_preset_id").toString("").trimmed().toStdString();
				camera_shots_.push_back(std::move(s));
			}
		}
	}

	if (camera_shots_.empty()) {
		camera_shots_ = default_camera_shots();
	}
}

void PresetManager::write_camera_shots_file() const
{
	QJsonArray arr;
	for (const auto &s : camera_shots_) {
		QJsonObject o;
		o["id"] = QString::fromStdString(s.id);
		o["name"] = QString::fromStdString(s.name);
		o["pan_x"] = static_cast<double>(s.pan_x);
		o["pan_y"] = static_cast<double>(s.pan_y);
		o["zoom"] = static_cast<double>(s.zoom);
		o["roll_deg"] = static_cast<double>(s.roll_deg);
		o["parallax"] = static_cast<double>(s.parallax);
		o["dof_rack"] = static_cast<double>(s.dof_rack);
		o["handheld"] = static_cast<double>(s.handheld);
		if (s.motion_mode != 0) {
			o["motion_mode"] = s.motion_mode;
			o["motion_speed"] = static_cast<double>(s.motion_speed);
			o["motion_amp"] = static_cast<double>(s.motion_amp);
		}
		if (!s.linked_preset_id.empty())
			o["linked_preset_id"] = QString::fromStdString(s.linked_preset_id);
		arr.append(o);
	}

	QJsonObject root;
	root["schema"] = "rabbitfx/camera-shots/v1";
	root["shots"] = arr;

	QFile f(QString::fromStdString(camera_shots_path()));
	if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
		f.close();
	}
}

const std::vector<CameraShot> &PresetManager::camera_shots() const
{
	std::lock_guard<std::mutex> lock(camera_shots_mutex_);
	ensure_camera_shots_loaded();
	return camera_shots_;
}

std::vector<CameraShot> PresetManager::camera_shots_copy() const
{
	std::lock_guard<std::mutex> lock(camera_shots_mutex_);
	ensure_camera_shots_loaded();
	return camera_shots_;
}

const CameraShot *PresetManager::find_camera_shot_by_id(const std::string &id) const
{
	std::lock_guard<std::mutex> lock(camera_shots_mutex_);
	ensure_camera_shots_loaded();
	for (const auto &s : camera_shots_) {
		if (s.id == id)
			return &s;
	}
	return nullptr;
}

const CameraShot *PresetManager::camera_shot_at(size_t index) const
{
	std::lock_guard<std::mutex> lock(camera_shots_mutex_);
	ensure_camera_shots_loaded();
	return (index < camera_shots_.size()) ? &camera_shots_[index] : nullptr;
}

void PresetManager::save_camera_shots(const std::vector<CameraShot> &shots)
{
	std::lock_guard<std::mutex> lock(camera_shots_mutex_);
	ensure_camera_shots_loaded();
	camera_shots_ = shots;
	if (camera_shots_.empty())
		camera_shots_ = default_camera_shots();
	write_camera_shots_file();
}

void PresetManager::reset_default_camera_shots()
{
	std::lock_guard<std::mutex> lock(camera_shots_mutex_);
	camera_shots_loaded_ = true;
	camera_shots_ = default_camera_shots();
	write_camera_shots_file();
}

} // namespace ovfx
