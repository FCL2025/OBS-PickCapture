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

} // namespace pc

#define PC_ERROR(...) ::pc::log_msg(LOG_ERROR, __VA_ARGS__)
#define PC_WARN(...)  ::pc::log_msg(LOG_WARNING, __VA_ARGS__)
#define PC_INFO(...)  ::pc::log_msg(LOG_INFO, __VA_ARGS__)
#define PC_DEBUG(...) ::pc::log_msg(LOG_DEBUG, __VA_ARGS__)

/* 語系字串 */
#define T_(key) obs_module_text(key)
