/*
 * RabbitFX - Lightweight Runtime Bilingual i18n (zh-CN / en-US)
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe) (GPL-2.0-or-later)
 */

#include "i18n.hpp"

#include <obs.h>

#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QString>

#include <atomic>
#include <cstring>

namespace ovfx {

namespace {

std::atomic<int> g_ui_lang{static_cast<int>(UiLang::EnUS)};

QString lang_pref_file_path()
{
	QDir base(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation));
	return base.filePath("rabbitfx/language.txt");
}

bool read_saved_lang(UiLang &out)
{
	QFile f(lang_pref_file_path());
	if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
		return false;
	QString txt = QString::fromUtf8(f.readAll()).trimmed().toLower();
	if (txt.startsWith("zh")) {
		out = UiLang::ZhCN;
		return true;
	}
	if (txt.startsWith("en")) {
		out = UiLang::EnUS;
		return true;
	}
	return false;
}

void write_saved_lang(UiLang lang)
{
	QString p = lang_pref_file_path();
	QDir().mkpath(QFileInfo(p).absolutePath());
	QFile f(p);
	if (f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
		f.write(lang == UiLang::EnUS ? "en\n" : "zh\n");
	}
}

} // namespace

void init_ui_lang()
{
	UiLang saved = UiLang::EnUS;
	if (read_saved_lang(saved)) {
		g_ui_lang.store(static_cast<int>(saved), std::memory_order_relaxed);
		return;
	}

	const char *obs_loc = obs_get_locale();
	if (obs_loc && (std::strncmp(obs_loc, "zh", 2) == 0 || std::strncmp(obs_loc, "ZH", 2) == 0)) {
		g_ui_lang.store(static_cast<int>(UiLang::ZhCN), std::memory_order_relaxed);
	} else {
		g_ui_lang.store(static_cast<int>(UiLang::EnUS), std::memory_order_relaxed);
	}
}

UiLang current_ui_lang()
{
	return static_cast<UiLang>(g_ui_lang.load(std::memory_order_relaxed));
}

bool is_en()
{
	return current_ui_lang() == UiLang::EnUS;
}

void set_ui_lang(UiLang lang, bool persist)
{
	g_ui_lang.store(static_cast<int>(lang), std::memory_order_relaxed);
	if (persist) {
		write_saved_lang(lang);
	}
}

} // namespace ovfx
