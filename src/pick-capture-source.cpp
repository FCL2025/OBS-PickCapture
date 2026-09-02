#include "pick-capture-source.hpp"

#include <obs-module.h>

#include "plugin-support.hpp"

/* 最小骨架：先確認外掛能被 OBS 載入、來源出現在清單中。
 * 完整實作由 OBS 來源 agent 接手。 */

namespace {

const char *pc_get_name(void *)
{
	return T_("PickCapture.SourceName");
}

void *pc_create(obs_data_t *, obs_source_t *source)
{
	return source;
}

void pc_destroy(void *) {}

uint32_t pc_get_width(void *)
{
	return 0;
}

uint32_t pc_get_height(void *)
{
	return 0;
}

void pc_render(void *, gs_effect_t *) {}

obs_source_info make_info()
{
	obs_source_info info = {};
	info.id = "pick_capture";
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB;
	info.icon_type = OBS_ICON_TYPE_DESKTOP_CAPTURE;
	info.get_name = pc_get_name;
	info.create = pc_create;
	info.destroy = pc_destroy;
	info.get_width = pc_get_width;
	info.get_height = pc_get_height;
	info.video_render = pc_render;
	return info;
}

} // namespace

namespace pc {

void register_pick_capture_source()
{
	static obs_source_info info = make_info();
	obs_register_source(&info);
}

} // namespace pc
