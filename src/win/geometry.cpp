#include "win/geometry.hpp"

#include <dwmapi.h>
#include <shellscalingapi.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <iterator>

namespace pc {

namespace {

std::string wide_to_utf8(const wchar_t *text)
{
	if (!text || !*text)
		return {};

	const int needed = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
	if (needed <= 1)
		return {};

	std::string out(static_cast<size_t>(needed - 1), '\0');
	WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), needed, nullptr, nullptr);
	return out;
}

bool equals_ignore_case(const std::string &a, const std::string &b)
{
	if (a.size() != b.size())
		return false;

	for (size_t i = 0; i < a.size(); ++i) {
		const int ca = std::tolower(static_cast<unsigned char>(a[i]));
		const int cb = std::tolower(static_cast<unsigned char>(b[i]));
		if (ca != cb)
			return false;
	}
	return true;
}

/* 從 \\.\DISPLAY1 這種裝置名稱問出 OBS monitor_capture 使用的裝置介面路徑，
 * 形如 \\?\DISPLAY#AUS27FD#5&780646a&0&UID4355#{e6f07b5f-...}。 */
std::string device_interface_path(const wchar_t *device_name)
{
	DISPLAY_DEVICEW dd = {};
	dd.cb = sizeof(dd);

	if (!EnumDisplayDevicesW(device_name, 0, &dd, EDD_GET_DEVICE_INTERFACE_NAME))
		return {};

	return wide_to_utf8(dd.DeviceID);
}

UINT effective_monitor_dpi(HMONITOR monitor)
{
	UINT dpi_x = 96;
	UINT dpi_y = 96;
	if (SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi_x, &dpi_y)))
		return dpi_x;
	return 96;
}

BOOL CALLBACK collect_monitor(HMONITOR monitor, HDC, LPRECT, LPARAM param)
{
	auto *list = reinterpret_cast<std::vector<MonitorInfo> *>(param);

	MONITORINFOEXW mi = {};
	mi.cbSize = sizeof(mi);
	if (!GetMonitorInfoW(monitor, &mi))
		return TRUE;

	MonitorInfo info;
	info.handle = monitor;
	info.bounds = Rect::from_win(mi.rcMonitor);
	info.work_area = Rect::from_win(mi.rcWork);
	info.device = mi.szDevice;
	info.id = device_interface_path(mi.szDevice);
	info.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
	info.dpi = effective_monitor_dpi(monitor);

	char label[128];
	snprintf(label, sizeof(label), "%d: %dx%d @ %d,%d", static_cast<int>(list->size()) + 1, info.bounds.cx,
		 info.bounds.cy, info.bounds.x, info.bounds.y);
	info.label = label;

	list->push_back(std::move(info));
	return TRUE;
}

bool fill_from_handle(HMONITOR monitor, MonitorInfo *out)
{
	if (!monitor || !out)
		return false;

	for (const MonitorInfo &info : enumerate_monitors()) {
		if (info.handle == monitor) {
			*out = info;
			return true;
		}
	}
	return false;
}

std::string window_class_of(HWND hwnd)
{
	wchar_t buf[256] = {};
	if (!GetClassNameW(hwnd, buf, static_cast<int>(std::size(buf))))
		return {};
	return wide_to_utf8(buf);
}

} // namespace

/* ------------------------------------------------------------------------- */
/* Rect                                                                       */
/* ------------------------------------------------------------------------- */

Rect Rect::intersected(const Rect &o) const
{
	const int32_t l = (std::max)(x, o.x);
	const int32_t t = (std::max)(y, o.y);
	const int32_t r = (std::min)(right(), o.right());
	const int32_t b = (std::min)(bottom(), o.bottom());

	if (r <= l || b <= t)
		return Rect{};
	return Rect::from_ltrb(l, t, r, b);
}

Rect Rect::united(const Rect &o) const
{
	if (!valid())
		return o;
	if (!o.valid())
		return *this;

	return Rect::from_ltrb((std::min)(x, o.x), (std::min)(y, o.y), (std::max)(right(), o.right()),
			       (std::max)(bottom(), o.bottom()));
}

Rect Rect::inset(int32_t l, int32_t t, int32_t r, int32_t b) const
{
	const Rect result = Rect::from_ltrb(x + l, y + t, right() - r, bottom() - b);
	return result.valid() ? result : Rect{};
}

Rect Rect::normalized(int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
	if (x1 < x0)
		std::swap(x0, x1);
	if (y1 < y0)
		std::swap(y0, y1);
	return Rect::from_ltrb(x0, y0, x1, y1);
}

/* ------------------------------------------------------------------------- */
/* DpiScope                                                                   */
/* ------------------------------------------------------------------------- */

DpiScope::DpiScope()
{
	previous_ = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	changed_ = previous_ != nullptr;
}

DpiScope::~DpiScope()
{
	if (changed_)
		SetThreadDpiAwarenessContext(previous_);
}

/* ------------------------------------------------------------------------- */
/* 螢幕                                                                        */
/* ------------------------------------------------------------------------- */

std::vector<MonitorInfo> enumerate_monitors()
{
	DpiScope dpi;

	std::vector<MonitorInfo> monitors;
	EnumDisplayMonitors(nullptr, nullptr, collect_monitor, reinterpret_cast<LPARAM>(&monitors));
	return monitors;
}

bool monitor_from_point(int32_t x, int32_t y, MonitorInfo *out)
{
	DpiScope dpi;
	const POINT pt = {x, y};
	return fill_from_handle(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), out);
}

bool monitor_from_rect(const Rect &r, MonitorInfo *out)
{
	DpiScope dpi;
	const RECT rc = r.to_win();
	return fill_from_handle(MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST), out);
}

bool monitor_from_window(HWND hwnd, MonitorInfo *out)
{
	if (!hwnd)
		return false;

	DpiScope dpi;
	return fill_from_handle(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), out);
}

bool monitor_from_handle(HMONITOR mon, MonitorInfo *out)
{
	return fill_from_handle(mon, out);
}

bool monitor_by_id(const std::string &id, MonitorInfo *out)
{
	if (id.empty() || !out)
		return false;

	/* Windows 的裝置介面路徑大小寫並不穩定（不同 API 可能回傳不同大小寫），
	 * 所以一律不分大小寫比對。 */
	for (const MonitorInfo &info : enumerate_monitors()) {
		if (equals_ignore_case(info.id, id)) {
			*out = info;
			return true;
		}
	}
	return false;
}

Rect virtual_screen_rect()
{
	DpiScope dpi;
	return Rect{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
		    GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN)};
}

/* ------------------------------------------------------------------------- */
/* 視窗                                                                        */
/* ------------------------------------------------------------------------- */

bool window_frame_rect(HWND hwnd, Rect *out)
{
	if (!hwnd || !out || !IsWindow(hwnd))
		return false;

	DpiScope dpi;

	/* DWM 的 extended frame bounds 才是「看得見的」外框。
	 * GetWindowRect 在 Win10/11 會多含每邊約 7px 的不可見調整邊框，
	 * 拿它來對齊會整整差一圈 —— 這正是使用者手動裁切時對不準的主因之一。 */
	RECT rc = {};
	if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc)))) {
		const Rect frame = Rect::from_win(rc);
		if (frame.valid()) {
			*out = frame;
			return true;
		}
	}

	if (!GetWindowRect(hwnd, &rc))
		return false;

	const Rect fallback = Rect::from_win(rc);
	if (!fallback.valid())
		return false;

	*out = fallback;
	return true;
}

bool window_client_rect(HWND hwnd, Rect *out)
{
	if (!hwnd || !out || !IsWindow(hwnd))
		return false;

	DpiScope dpi;

	RECT rc = {};
	if (!GetClientRect(hwnd, &rc))
		return false;

	POINT origin = {rc.left, rc.top};
	if (!ClientToScreen(hwnd, &origin))
		return false;

	const Rect client{origin.x, origin.y, rc.right - rc.left, rc.bottom - rc.top};
	if (!client.valid())
		return false;

	*out = client;
	return true;
}

bool window_is_capturable(HWND hwnd)
{
	if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd))
		return false;

	/* 工具視窗（浮動工具列之類）不該出現在選取結果裡 */
	if (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)
		return false;

	/* 排除自己 —— 覆蓋層與 OBS 主視窗都在同一個行程 */
	DWORD pid = 0;
	GetWindowThreadProcessId(hwnd, &pid);
	if (pid == GetCurrentProcessId())
		return false;

	/* UWP 應用會留下一堆被 DWM cloaked 的隱形殼視窗 */
	DWORD cloaked = 0;
	if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0)
		return false;

	/* 桌面本體：Progman 與 WorkerW。工作列等其他殼層視窗保留，
	 * 因為使用者有可能真的想框它們。 */
	const std::string cls = window_class_of(hwnd);
	if (cls == "Progman" || cls == "WorkerW")
		return false;

	Rect frame;
	return window_frame_rect(hwnd, &frame) && frame.valid();
}

bool window_is_maximized(HWND hwnd)
{
	if (!hwnd || !IsWindow(hwnd))
		return false;

	WINDOWPLACEMENT placement = {};
	placement.length = sizeof(placement);
	if (!GetWindowPlacement(hwnd, &placement))
		return IsZoomed(hwnd) != FALSE;

	return placement.showCmd == SW_SHOWMAXIMIZED;
}

bool window_is_minimized(HWND hwnd)
{
	return hwnd && IsWindow(hwnd) && IsIconic(hwnd) != FALSE;
}

UINT window_dpi(HWND hwnd)
{
	if (!hwnd || !IsWindow(hwnd))
		return 96;

	const UINT dpi = GetDpiForWindow(hwnd);
	return dpi != 0 ? dpi : 96;
}

} // namespace pc
