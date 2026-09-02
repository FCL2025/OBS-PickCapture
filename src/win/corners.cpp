#include "win/corners.hpp"
/* TODO: 由 Win32 幾何 agent 實作 */
namespace pc {
float window_corner_radius(HWND) { return 0.0f; }
bool is_windows_11_or_later() { return false; }
CornerRadii radii_for_region(const Rect &, const Rect &, float, int32_t) { return CornerRadii{}; }
} // namespace pc
