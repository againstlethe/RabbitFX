/*
 * RabbitFX - Lightweight Runtime Bilingual i18n (zh-CN / en-US)
 * Copyright (C) 2026 RabbitFX Contributors (againstlethe) (GPL-2.0-or-later)
 */

#pragma once

#include <string>

namespace ovfx {

enum class UiLang : int {
	ZhCN = 0,
	EnUS = 1,
};

// Initialize UI language once on plugin load:
//   1) User preference file (%LOCALAPPDATA%/rabbitfx/language.txt -> "zh" or "en")
//   2) OBS Studio UI locale (obs_get_locale(): "zh*" -> ZhCN, otherwise EnUS)
void init_ui_lang();

UiLang current_ui_lang();
bool is_en();
void set_ui_lang(UiLang lang, bool persist = true);

inline const char *L(const char *zh, const char *en)
{
	return is_en() ? en : zh;
}

inline std::string LS(const char *zh, const char *en)
{
	return std::string(L(zh, en));
}

} // namespace ovfx

#ifdef QT_CORE_LIB
#include <QString>
namespace ovfx {
inline QString LQ(const char *zh, const char *en)
{
	return QString::fromUtf8(L(zh, en));
}
} // namespace ovfx
#endif
