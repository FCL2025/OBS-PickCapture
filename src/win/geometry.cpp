#include "win/geometry.hpp"
/* TODO: 由 Win32 幾何 agent 實作 */
namespace pc {
Rect Rect::intersected(const Rect &) const { return Rect{}; }
Rect Rect::united(const Rect &) const { return Rect{}; }
Rect Rect::inset(int32_t, int32_t, int32_t, int32_t) const { return Rect{}; }
Rect Rect::normalized(int32_t, int32_t, int32_t, int32_t) { return Rect{}; }
DpiScope::DpiScope() {}
DpiScope::~DpiScope() {}
std::vector<MonitorInfo> enumerate_monitors() { return {}; }
bool monitor_from_point(int32_t, int32_t, MonitorInfo *) { return false; }
bool monitor_from_rect(const Rect &, MonitorInfo *) { return false; }
bool monitor_from_window(HWND, MonitorInfo *) { return false; }
bool monitor_from_handle(HMONITOR, MonitorInfo *) { return false; }
bool monitor_by_id(const std::string &, MonitorInfo *) { return false; }
Rect virtual_screen_rect() { return Rect{}; }
bool window_frame_rect(HWND, Rect *) { return false; }
bool window_client_rect(HWND, Rect *) { return false; }
bool window_is_capturable(HWND) { return false; }
bool window_is_maximized(HWND) { return false; }
bool window_is_minimized(HWND) { return false; }
UINT window_dpi(HWND) { return 96; }
} // namespace pc
