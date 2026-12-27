#pragma once

#include <windows.h>

#include <string>

#include "win/corners.hpp"
#include "win/geometry.hpp"

namespace pc {

/* 把手的邊長（實體像素）。繪製與命中測試共用同一組座標，
 * 免得看到的位置跟摸得到的位置對不上。 */
constexpr int32_t kHandleSize = 9;

/* 把手索引：0=左上 1=上 2=右上 3=右 4=右下 5=下 6=左下 7=左 */
constexpr int kHandleCount = 8;

Rect handle_rect(const Rect &selection, int index);

/* 覆蓋層目前的互動狀態。picker.cpp 維護，picker-paint.cpp 只讀。 */
struct PickerViewState {
	/* 目前的選取矩形（桌面座標） */
	Rect selection;
	bool has_selection = false;

	/* 選取是「重新選取」帶進來的舊範圍，使用者還沒動過它。
	 * 這時仍然可以挑視窗，所以照樣要高亮游標底下的視窗。 */
	bool selection_is_initial = false;

	/* 滑鼠位置（桌面座標） */
	int32_t cursor_x = 0;
	int32_t cursor_y = 0;

	/* 滑鼠底下被高亮的視窗，nullptr＝沒有 */
	HWND hover_window = nullptr;
	Rect hover_frame;
	CornerRadii hover_radii;
	std::wstring hover_label;

	/* 拖曳中不畫把手 */
	bool dragging = false;

	/* 按住 Ctrl 的「視窗子區域」模式 */
	bool subrect_mode = false;

	bool magnifier = true;

	/* HUD 下方的操作提示 */
	std::wstring hint;
};

/* 覆蓋層的繪圖資源，涵蓋整個虛擬桌面。
 *
 * 效能上的關鍵：變暗後的底圖只做一次，之後每次重繪都只是
 * 兩個 BitBlt 加上少量圖形，即使 4K 多螢幕也不會卡。 */
class PickerCanvas {
public:
	PickerCanvas() = default;
	~PickerCanvas();

	PickerCanvas(const PickerCanvas &) = delete;
	PickerCanvas &operator=(const PickerCanvas &) = delete;

	bool init(const Rect &virtual_rect);

	/* 重新抓一次桌面（顯示/隱藏 OBS 之後用） */
	bool recapture();

	void paint(HDC target, const PickerViewState &state);

	void release();

private:
	bool capture_screen();
	bool build_dimmed();

	Rect bounds_;

	HDC screen_dc_ = nullptr; /* 原始截圖 */
	HBITMAP screen_bmp_ = nullptr;
	HBITMAP screen_old_ = nullptr;

	HDC dim_dc_ = nullptr; /* 已經變暗的底圖 */
	HBITMAP dim_bmp_ = nullptr;
	HBITMAP dim_old_ = nullptr;

	HDC back_dc_ = nullptr; /* 雙緩衝 */
	HBITMAP back_bmp_ = nullptr;
	HBITMAP back_old_ = nullptr;
};

/* GDI+ 的初始化/關閉，整個覆蓋層生命週期各呼叫一次 */
bool picker_paint_startup();
void picker_paint_shutdown();

/* 語系字串是 UTF-8，GDI+ 要 UTF-16 */
std::wstring picker_label_for(const char *utf8);

} // namespace pc
