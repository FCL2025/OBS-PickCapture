#pragma once

#include <windows.h>

#include "win/geometry.hpp"

namespace pc {

/* 四角半徑（實體像素）。順序固定為 左上 / 右上 / 右下 / 左下，
 * 與 rounded-corners.effect 的 float4 radii 一致。 */
struct CornerRadii {
	float tl = 0.0f;
	float tr = 0.0f;
	float br = 0.0f;
	float bl = 0.0f;

	bool any() const { return tl > 0.0f || tr > 0.0f || br > 0.0f || bl > 0.0f; }
	static CornerRadii uniform(float r) { return CornerRadii{r, r, r, r}; }

	friend bool operator==(const CornerRadii &a, const CornerRadii &b)
	{
		return a.tl == b.tl && a.tr == b.tr && a.br == b.br && a.bl == b.bl;
	}
	friend bool operator!=(const CornerRadii &a, const CornerRadii &b) { return !(a == b); }
};

/* Windows 11 才有 DWM 圓角。DWM 沒有「讀取圓角半徑」的 API
 * （DWMWA_WINDOW_CORNER_PREFERENCE 只能 Set），所以依視窗樣式與 DPI 推導：
 *   - 非 Win11（build < 22000）、最大化、或外框已覆蓋整個螢幕 → 0
 *   - 一般有標題列/可調整大小的視窗 → 8 DIP
 *   - WS_POPUP 類彈出視窗、選單、flyout → 4 DIP
 * 回傳值已依 GetDpiForWindow 換算成實體像素。 */
float window_corner_radius(HWND hwnd);

/* 系統是否為 Windows 11（build >= 22000） */
bool is_windows_11_or_later();

/* 把視窗的圓角投射到實際擷取矩形上：
 * 只有「同時貼齊視窗外框兩條邊」的角才套用半徑，其餘為 0。
 * 這樣子區域擷取、或四邊內縮之後不在角落的邊角就不會被誤削。
 * tolerance 是允許的像素誤差。 */
CornerRadii radii_for_region(const Rect &region, const Rect &window_frame, float radius, int32_t tolerance = 2);

} // namespace pc
