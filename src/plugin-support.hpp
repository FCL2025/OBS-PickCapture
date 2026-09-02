#pragma once

#include <obs-module.h>
#include <util/base.h>

#include <cstdarg>
#include <cstdio>

#include "plugin-support.generated.hpp"

namespace pc {

/* blog() 沒有前綴，這裡統一加上 "[obs-pickcapture] " 方便在 OBS log 中過濾。 */
inline void log_va(int level, const char *format, va_list args)
{
	char buf[1024];
	vsnprintf(buf, sizeof(buf), format, args);
	blog(level, "[" PLUGIN_NAME "] %s", buf);
}

inline void log_msg(int level, const char *format, ...)
{
	va_list args;
	va_start(args, format);
	log_va(level, format, args);
	va_end(args);
}

/* 取得 log 用的語系字串。
 *
 * 跟 UI 字串一樣跟隨 OBS 的「設定 → 一般 → 語言」，但多了一層快取：
 * OBS 在呼叫 obs_module_unload() 之前就會先釋放模組語系
 * （見 libobs/obs-module.c 的 free_module），所以卸載階段要用的字串
 * 如果沒先翻好，就只會印出鍵名。 */
const char *log_text(const char *key);

/* 預先翻好卸載階段還會用到的字串。由 obs_module_load() 呼叫。 */
void preload_log_strings();

} // namespace pc

#define PC_ERROR(...) ::pc::log_msg(LOG_ERROR, __VA_ARGS__)
#define PC_WARN(...)  ::pc::log_msg(LOG_WARNING, __VA_ARGS__)
#define PC_INFO(...)  ::pc::log_msg(LOG_INFO, __VA_ARGS__)
#define PC_DEBUG(...) ::pc::log_msg(LOG_DEBUG, __VA_ARGS__)

/* UI 字串：直接查，語言改了立刻反映。 */
#define T_(key) obs_module_text(key)

/* log 字串：查過就快取，卸載階段也還在。
 *
 * 注意這些值是從語系檔讀進來的 printf 格式字串。沒有帶參數的訊息請寫成
 * PC_INFO("%s", LT_(key))，不要直接當格式字串用 —— 萬一某個翻譯裡出現 '%'
 * 就會變成未定義行為。 */
#define LT_(key) ::pc::log_text(key)
