#pragma once

#include <string>
#include <vector>

struct obs_source; /* obs_source_t */

namespace pc {

/* 註冊 "pick_capture" 來源。由 obs_module_load() 呼叫。 */
void register_pick_capture_source();

/* ---- 給來源工具列用的介面，設定鍵不外流 ---- */

bool is_pick_capture_source(obs_source *source);

struct WindowChoice {
	std::string name;  /* 顯示文字，格式同 OBS："[exe]: 標題" */
	std::string value; /* OBS 的 "title:class:exe" 設定字串 */
	bool current = false;
	bool available = true; /* false＝已選好但目前不在桌面上，只供顯示 */
};

/* 目前可以選的視窗，內容與屬性頁的下拉選單相同。 */
std::vector<WindowChoice> window_choices(obs_source *source);

/* 改成跟隨指定的整個視窗，效果等同用滑鼠單擊它。
 * 本來就是這個視窗時不做事（保留使用者設好的子區域）並回傳 false。 */
bool select_window(obs_source *source, const std::string &window);

} // namespace pc
