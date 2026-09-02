#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace pc {

/* ---------------------------------------------------------------------------
 * 座標約定（整個外掛一致）
 *   - 所有 Rect 都是「桌面座標的實體像素」（physical pixels, virtual-desktop space）。
 *   - 取得任何 Win32 幾何資訊前，必須先建立 DpiScope，否則在非 100% 縮放的
 *     螢幕上會拿到被虛擬化的邏輯座標。
 * ------------------------------------------------------------------------- */

struct Rect {
	int32_t x = 0;
	int32_t y = 0;
	int32_t cx = 0;
	int32_t cy = 0;

	constexpr bool valid() const { return cx > 0 && cy > 0; }
	constexpr int32_t right() const { return x + cx; }
	constexpr int32_t bottom() const { return y + cy; }

	static Rect from_ltrb(int32_t l, int32_t t, int32_t r, int32_t b) { return Rect{l, t, r - l, b - t}; }
	static Rect from_win(const RECT &r) { return from_ltrb(r.left, r.top, r.right, r.bottom); }
	RECT to_win() const { return RECT{x, y, right(), bottom()}; }

	bool contains(int32_t px, int32_t py) const { return px >= x && py >= y && px < right() && py < bottom(); }

	Rect intersected(const Rect &o) const;
	Rect united(const Rect &o) const;

	/* 四邊內縮（負值＝外擴）。內縮到寬高 <= 0 時回傳無效矩形。 */
	Rect inset(int32_t l, int32_t t, int32_t r, int32_t b) const;

	/* 平移 */
	Rect offset(int32_t dx, int32_t dy) const { return Rect{x + dx, y + dy, cx, cy}; }

	/* 正規化：把負寬高轉成正的（拖曳時會產生負值） */
	static Rect normalized(int32_t x0, int32_t y0, int32_t x1, int32_t y1);

	friend bool operator==(const Rect &a, const Rect &b)
	{
		return a.x == b.x && a.y == b.y && a.cx == b.cx && a.cy == b.cy;
	}
	friend bool operator!=(const Rect &a, const Rect &b) { return !(a == b); }
};

/* RAII：把目前執行緒切成 per-monitor-v2 DPI 感知，離開作用域自動還原。
 * OBS 主執行緒本來就是 per-monitor aware，但繪圖執行緒與我們自己開的執行緒
 * 不保證，所以一律包起來。 */
class DpiScope {
public:
	DpiScope();
	~DpiScope();
	DpiScope(const DpiScope &) = delete;
	DpiScope &operator=(const DpiScope &) = delete;

private:
	DPI_AWARENESS_CONTEXT previous_ = nullptr;
	bool changed_ = false;
};

struct MonitorInfo {
	HMONITOR handle = nullptr;
	Rect bounds;         /* rcMonitor：桌面座標，已含旋轉 */
	Rect work_area;      /* rcWork */
	std::wstring device; /* \.\DISPLAY1 */
	std::string id;      /* OBS monitor_capture 的 monitor_id（裝置介面路徑） */
	std::string label;   /* 給 UI 顯示，例如 "1: 2560x1440 @ 0,0 (主要)" */
	bool primary = false;
	UINT dpi = 96;
};

/* 依 EnumDisplayMonitors 的順序回傳。索引即 label 中的編號。 */
std::vector<MonitorInfo> enumerate_monitors();

bool monitor_from_point(int32_t x, int32_t y, MonitorInfo *out);
bool monitor_from_rect(const Rect &r, MonitorInfo *out);
bool monitor_from_window(HWND hwnd, MonitorInfo *out);
bool monitor_from_handle(HMONITOR mon, MonitorInfo *out);

/* 依 OBS 的 monitor_id 字串查回螢幕；找不到回 false。 */
bool monitor_by_id(const std::string &id, MonitorInfo *out);

/* 整個虛擬桌面（所有螢幕的聯集） */
Rect virtual_screen_rect();

/* ---------------------------------------------------------------------------
 * 視窗幾何
 * ------------------------------------------------------------------------- */

/* 視窗的「可見外框」：DWMWA_EXTENDED_FRAME_BOUNDS。
 * 這是精準對齊的關鍵 —— GetWindowRect 會多含 Win10/11 每邊約 7px 的
 * 不可見調整邊框。取不到時（例如舊式視窗）才回退 GetWindowRect。 */
bool window_frame_rect(HWND hwnd, Rect *out);

/* 用戶區（不含標題列與邊框），轉成桌面座標 */
bool window_client_rect(HWND hwnd, Rect *out);

/* 可以被使用者挑選的視窗：可見、未被 DWM cloaked、非 WS_EX_TOOLWINDOW、
 * 非本行程、有非零大小。 */
bool window_is_capturable(HWND hwnd);

bool window_is_maximized(HWND hwnd);
bool window_is_minimized(HWND hwnd);

/* GetDpiForWindow，失敗回 96 */
UINT window_dpi(HWND hwnd);

} // namespace pc
