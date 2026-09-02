#include "win/corners.hpp"

#include <algorithm>
#include <cmath>

namespace pc {

namespace {

/* Windows 11 的 DWM 圓角半徑（DIP）。微軟文件給的是視窗 8epx、選單/flyout 4epx。 */
constexpr float kLargeRadiusDip = 8.0f;
constexpr float kSmallRadiusDip = 4.0f;

bool query_is_windows_11()
{
	/* GetVersionEx 會被相容性外殼騙成 6.2，一定要走 ntdll 的 RtlGetVersion。 */
	using PFN_RtlGetVersion = LONG(WINAPI *)(PRTL_OSVERSIONINFOW);

	const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
	if (!ntdll)
		return false;

	const auto rtl_get_version = reinterpret_cast<PFN_RtlGetVersion>(
		reinterpret_cast<void *>(GetProcAddress(ntdll, "RtlGetVersion")));
	if (!rtl_get_version)
		return false;

	RTL_OSVERSIONINFOW info = {};
	info.dwOSVersionInfoSize = sizeof(info);
	if (rtl_get_version(&info) != 0)
		return false;

	return info.dwMajorVersion > 10 || (info.dwMajorVersion == 10 && info.dwBuildNumber >= 22000);
}

bool near_enough(int32_t a, int32_t b, int32_t tolerance)
{
	return std::abs(a - b) <= tolerance;
}

} // namespace

bool is_windows_11_or_later()
{
	static const bool result = query_is_windows_11();
	return result;
}

float window_corner_radius(HWND hwnd)
{
	if (!hwnd || !IsWindow(hwnd))
		return 0.0f;

	if (!is_windows_11_or_later())
		return 0.0f;

	/* 最大化與貼齊全螢幕的視窗不圓角 */
	if (window_is_maximized(hwnd))
		return 0.0f;

	Rect frame;
	if (!window_frame_rect(hwnd, &frame))
		return 0.0f;

	MonitorInfo monitor;
	if (monitor_from_window(hwnd, &monitor) && monitor.bounds.valid()) {
		const bool covers_monitor = frame.x <= monitor.bounds.x && frame.y <= monitor.bounds.y &&
					    frame.right() >= monitor.bounds.right() &&
					    frame.bottom() >= monitor.bounds.bottom();
		if (covers_monitor)
			return 0.0f;
	}

	/* DWM 沒有「讀取圓角半徑」的 API（DWMWA_WINDOW_CORNER_PREFERENCE 只能 Set），
	 * 所以只能依視窗樣式推導：有標題列或可調整大小的一般視窗用大圓角，
	 * 其餘（彈出視窗、選單、flyout）用小圓角。 */
	const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
	const bool framed = (style & WS_CAPTION) == WS_CAPTION || (style & WS_THICKFRAME) != 0;
	const float radius_dip = framed ? kLargeRadiusDip : kSmallRadiusDip;

	return radius_dip * static_cast<float>(window_dpi(hwnd)) / 96.0f;
}

CornerRadii radii_for_region(const Rect &region, const Rect &window_frame, float radius, int32_t tolerance)
{
	CornerRadii radii;

	if (radius <= 0.0f || !region.valid() || !window_frame.valid())
		return radii;

	/* 半徑不能超過區域短邊的一半，否則 SDF 會塌掉 */
	const float limit = static_cast<float>((std::min)(region.cx, region.cy)) * 0.5f;
	const float r = (std::min)(radius, limit);
	if (r <= 0.0f)
		return radii;

	const bool left = near_enough(region.x, window_frame.x, tolerance);
	const bool top = near_enough(region.y, window_frame.y, tolerance);
	const bool right = near_enough(region.right(), window_frame.right(), tolerance);
	const bool bottom = near_enough(region.bottom(), window_frame.bottom(), tolerance);

	/* 只有同時貼齊兩條相鄰邊的角才是視窗真正的圓角。
	 * 這樣選視窗內的子區域、或四邊內縮之後，不在角落的邊角就不會被誤削。 */
	if (left && top)
		radii.tl = r;
	if (right && top)
		radii.tr = r;
	if (right && bottom)
		radii.br = r;
	if (left && bottom)
		radii.bl = r;

	return radii;
}

} // namespace pc
