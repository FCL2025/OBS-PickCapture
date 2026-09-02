#include <obs-module.h>

#include "monitor-pool.hpp"
#include "pick-capture-source.hpp"
#include "plugin-support.hpp"

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE(PLUGIN_NAME, "en-US")

MODULE_EXPORT const char *obs_module_description(void)
{
	return T_("PickCapture.Description");
}

bool obs_module_load(void)
{
	PC_INFO("loading v%s (built against libobs %d.%d.%d, running on OBS %s)", PLUGIN_VERSION,
		LIBOBS_API_MAJOR_VER, LIBOBS_API_MINOR_VER, LIBOBS_API_PATCH_VER, obs_get_version_string());

	pc::register_pick_capture_source();

	PC_INFO("loaded");
	return true;
}

void obs_module_unload(void)
{
	pc::monitor_pool_shutdown();
	PC_INFO("unloaded");
}
