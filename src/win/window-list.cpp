#include "win/window-list.hpp"
/* TODO: 由 Win32 幾何 agent 實作 */
namespace pc {
std::string window_setting_string(HWND) { return {}; }
void parse_window_setting(const std::string &, std::string *, std::string *, std::string *) {}
HWND find_window_by_setting(const std::string &, int, bool) { return nullptr; }
void fill_window_property_list(obs_property *, bool) {}
std::string window_title(HWND) { return {}; }
std::string window_class_name(HWND) { return {}; }
std::string window_exe(HWND) { return {}; }
HWND window_from_point_excluding(int32_t, int32_t, const std::vector<HWND> &) { return nullptr; }
std::vector<HWND> capturable_windows_z_order(const std::vector<HWND> &) { return {}; }
} // namespace pc
