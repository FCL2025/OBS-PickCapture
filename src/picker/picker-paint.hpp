#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "win/corners.hpp"
#include "win/geometry.hpp"

namespace pc {

/* 覆蓋層目前的互動狀態，picker.cpp 維護、picker-paint.cpp 只讀。 */
struct PickerViewState {
	/* 目前的選取矩形（桌面座標）。無效＝尚未選取。 */
	Rect selection;
	bool has_selection = false;

	/* 滑鼠位置（桌面座標） */
	int32_t cursor_x = 0;
	int32_t cursor_y = 0;

	/* 滑鼠底下被高亮的視窗，nullptr＝沒有 */
	HWND hover_window = nullptr;
	Rect hover_frame;
	CornerRadii hover_radii;
	std::wstring hover_label; /* 例如 "記事本 — 1280x800" */

	/* 是否正在拖曳（拖曳中不顯示把手） */
	bool dragging = false;

	/* 目前是否處於「視窗子區域」模式（按住 Ctrl） */
	bool subrect_mode = false;

	/* 放大鏡開關 */
	bool magnifier = true;
};

/* 每個螢幕一份的繪製資源。 */
class PickerCanvas {
public:
	PickerCanvas() = default;
	~PickerCanvas();
	PickerCanvas(const PickerCanvas &) = delete;
	PickerCanvas &operator=(const PickerCanvas &) = delete;

	/* screenshot_dc 是整個虛擬桌面的凍結截圖，由呼叫端共用。
	 * bounds 是本螢幕在桌面座標中的矩形。 */
	bool init(HDC screenshot_dc, const Rect &bounds);

	/* 把整個覆蓋層畫進 target（通常是 WM_PAINT 的 HDC）。
	 * 內部使用離螢幕緩衝避免閃爍。 */
	void paint(HDC target, const PickerViewState &state);

private:
	Rect bounds_;
	HDC screenshot_dc_ = nullptr; /* 借用，不擁有 */
	HDC back_dc_ = nullptr;
	HBITMAP back_bmp_ = nullptr;
	HBITMAP back_old_ = nullptr;
};

/* GDI+ 的初始化/關閉，整個覆蓋層生命週期各呼叫一次。 */
bool picker_paint_startup();
void picker_paint_shutdown();

} // namespace pc
