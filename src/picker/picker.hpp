#pragma once

#include <windows.h>

#include <string>

#include "win/geometry.hpp"

namespace pc {

enum class PickKind {
	Cancelled,     /* 使用者按 Esc 或沒選任何東西 */
	Region,        /* 自由拖曳的固定區域 */
	Window,        /* 整個視窗 */
	WindowSubRect, /* 視窗內的相對子區域 */
};

struct PickResult {
	PickKind kind = PickKind::Cancelled;

	/* 最終選取的矩形，桌面座標實體像素。三種 kind 都會填。 */
	Rect region;

	/* region 落在哪個螢幕（OBS monitor_capture 的 monitor_id）。 */
	std::string monitor_id;

	/* kind == Window / WindowSubRect 時有效 */
	HWND window = nullptr;
	std::string window_setting; /* OBS "title:class:exe" */
	Rect window_frame;          /* 選取當下的視窗外框 */
	Rect sub_rect;              /* WindowSubRect：相對 window_frame 左上角的位移與大小 */
};

struct PickOptions {
	/* 重新選取時帶入目前的區域，覆蓋層會以它為初始選取。無效矩形＝從零開始。 */
	Rect initial;

	/* 開始前先隱藏 OBS 自己的視窗（截圖才不會拍到 OBS）。
	 * 使用者可在覆蓋層中按空白鍵切換。 */
	bool hide_obs = true;

	/* 是否啟用「滑過視窗自動高亮、單擊即選取整個視窗並結束」。 */
	bool allow_window_pick = true;
};

/* 顯示全螢幕選取覆蓋層，阻塞直到使用者確認或取消。
 *
 * 可以從任意執行緒呼叫（實際上是從 OBS 的 UI 執行緒，屬性頁按鈕的回呼）。
 * 內部會另開一條執行緒跑自己的訊息迴圈，呼叫端以 MsgWaitForMultipleObjects
 * 等待，因此 OBS 的 UI 執行緒仍會持續抽訊息、不會假死。
 *
 * 同一時間只允許一個覆蓋層；重複呼叫會直接回傳 Cancelled。 */
PickResult run_picker(const PickOptions &options);

} // namespace pc
