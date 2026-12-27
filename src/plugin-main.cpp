#include <obs-module.h>

#include "monitor-pool.hpp"
#include "pick-capture-source.hpp"
#include "plugin-support.hpp"
#include "ui/window-toolbar.hpp"

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE(PLUGIN_NAME, "en-US")

MODULE_EXPORT const char *obs_module_description(void)
{
	return T_("PickCapture.Description");
}

bool obs_module_load(void)
{
	/* OBS 在載入模組時就已經呼叫過 obs_module_set_locale()，
	 * 所以這裡的語系字串已經可以用了。 */
	pc::preload_log_strings();

	PC_INFO(LT_("PickCapture.Log.Loading"), PLUGIN_VERSION, LIBOBS_API_MAJOR_VER, LIBOBS_API_MINOR_VER,
		LIBOBS_API_PATCH_VER, obs_get_version_string());

	pc::register_pick_capture_source();
	pc::register_window_toolbar();

	PC_INFO("%s", LT_("PickCapture.Log.Loaded"));
	return true;
}

void obs_module_unload(void)
{
	pc::monitor_pool_shutdown();

	/* 這時候模組語系已經被 OBS 釋放掉了，靠的是 preload_log_strings() 的快取。 */
	PC_INFO("%s", LT_("PickCapture.Log.Unloaded"));
}
