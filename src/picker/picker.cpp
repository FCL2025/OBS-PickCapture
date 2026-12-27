#include "picker/picker.hpp"

#include <windowsx.h> /* GET_X_LPARAM / GET_Y_LPARAM */

#include <obs-module.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>

#include "picker/picker-paint.hpp"
#include "plugin-support.hpp"
#include "win/corners.hpp"
#include "win/geometry.hpp"
#include "win/window-list.hpp"

namespace pc {

namespace {

constexpr wchar_t kWindowClass[] = L"PickCaptureOverlay";

/* 拖曳位移小於這個值就當成「單擊」 */
constexpr int32_t kClickSlop = 3;

/* 邊緣吸附的容許距離 */
constexpr int32_t kSnapDistance = 6;

/* 截圖前等 DWM 把隱藏的視窗真的畫掉 */
constexpr DWORD kHideSettleMs = 140;

enum class DragMode {
	None,
	Creating,  /* 拉出新的矩形 */
	Moving,    /* 整塊搬移 */
	Resizing,  /* 拖把手 */
};

struct WindowSnapshot {
	HWND hwnd = nullptr;
	Rect frame;
	float radius = 0.0f;
	std::wstring label;
};

/* 隱藏本行程所有可見的 top-level 視窗，解構時原樣還原。
 * 沒有這個，凍結的截圖裡就會有 OBS 自己擋在前面。 */
class ObsWindowHider {
public:
	ObsWindowHider() = default;

	~ObsWindowHider() { restore(); }

	ObsWindowHider(const ObsWindowHider &) = delete;
	ObsWindowHider &operator=(const ObsWindowHider &) = delete;

	/* 覆蓋層自己也屬於這個行程，一定要排除，否則按空白鍵重新截圖時
	 * 會把自己也收進待還原清單裡。 */
	void set_exclude(HWND hwnd) { exclude_ = hwnd; }

	void hide()
	{
		if (!hidden_.empty())
			return;

		struct EnumContext {
			std::vector<HWND> *list;
			HWND exclude;
		} context{&hidden_, exclude_};

		EnumWindows(
			[](HWND hwnd, LPARAM param) -> BOOL {
				auto *ctx = reinterpret_cast<EnumContext *>(param);

				if (hwnd == ctx->exclude)
					return TRUE;

				DWORD pid = 0;
				GetWindowThreadProcessId(hwnd, &pid);
				if (pid != GetCurrentProcessId())
					return TRUE;

				if (!IsWindowVisible(hwnd))
					return TRUE;

				ctx->list->push_back(hwnd);
				return TRUE;
			},
			reinterpret_cast<LPARAM>(&context));

		for (HWND hwnd : hidden_)
			ShowWindow(hwnd, SW_HIDE);

		if (!hidden_.empty())
			Sleep(kHideSettleMs);
	}

	void restore()
	{
		/* 反著還原，維持原本的 Z 序 */
		for (auto it = hidden_.rbegin(); it != hidden_.rend(); ++it) {
			if (IsWindow(*it))
				ShowWindow(*it, SW_SHOW);
		}
		hidden_.clear();
	}

	bool hiding() const { return !hidden_.empty(); }

private:
	std::vector<HWND> hidden_;
	HWND exclude_ = nullptr;
};

/* ------------------------------------------------------------------------- */

struct Session {
	PickOptions options;
	PickResult result;

	HWND hwnd = nullptr;
	Rect bounds; /* 整個虛擬桌面 */

	PickerCanvas canvas;
	PickerViewState view;
	ObsWindowHider hider;

	std::vector<WindowSnapshot> windows;

	DragMode drag = DragMode::None;
	int drag_handle = -1;
	POINT press_point = {};  /* 按下滑鼠的實際位置，用來分辨單擊與拖曳 */
	POINT drag_origin = {};  /* 開始拖曳的桌面座標（可能已吸附） */
	Rect drag_start_rect;    /* 開始拖曳時的選取矩形 */
	bool snapping = true;

	/* 選取是從哪個視窗來的（單擊視窗或 Ctrl+拖曳）。
	 * 決定最終回傳的是 Window / WindowSubRect / Region。 */
	HWND anchor_window = nullptr;
	Rect anchor_frame;

	std::wstring hint_idle;
	std::wstring hint_selected;

	bool done = false;

	/* 按空白鍵重新截圖時會自己把視窗藏起來再顯示，
	 * 這段期間的 WM_ACTIVATE 不能被當成「使用者切走了」。 */
	bool suppress_deactivate = false;
};

Session *session_from(HWND hwnd)
{
	return reinterpret_cast<Session *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
}

HINSTANCE this_module()
{
	HMODULE module = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			   reinterpret_cast<LPCWSTR>(&this_module), &module);
	return static_cast<HINSTANCE>(module);
}

void collect_windows(Session *session)
{
	session->windows.clear();

	std::vector<HWND> exclude;
	if (session->hwnd)
		exclude.push_back(session->hwnd);

	for (HWND hwnd : capturable_windows_z_order(exclude)) {
		WindowSnapshot snapshot;
		snapshot.hwnd = hwnd;
		if (!window_frame_rect(hwnd, &snapshot.frame))
			continue;

		/* 只留下跟虛擬桌面有交集的 */
		if (!snapshot.frame.intersected(session->bounds).valid())
			continue;

		snapshot.radius = window_corner_radius(hwnd);

		wchar_t title[256] = {};
		GetWindowTextW(hwnd, title, 256);

		wchar_t label[320];
		swprintf(label, 320, L"%s  —  %d × %d", title[0] ? title : L"(無標題)", snapshot.frame.cx,
			 snapshot.frame.cy);
		snapshot.label = label;

		session->windows.push_back(std::move(snapshot));
	}
}

const WindowSnapshot *window_at(const Session *session, int32_t x, int32_t y)
{
	for (const WindowSnapshot &snapshot : session->windows) {
		if (snapshot.frame.contains(x, y))
			return &snapshot;
	}
	return nullptr;
}

/* 把 value 吸附到 candidates 中最近的一個（在容許距離內） */
int32_t snap_value(int32_t value, const std::vector<int32_t> &candidates)
{
	int32_t best = value;
	int32_t best_distance = kSnapDistance + 1;

	for (int32_t candidate : candidates) {
		const int32_t distance = std::abs(candidate - value);
		if (distance < best_distance) {
			best_distance = distance;
			best = candidate;
		}
	}

	return best_distance <= kSnapDistance ? best : value;
}

void snap_candidates(const Session *session, std::vector<int32_t> &xs, std::vector<int32_t> &ys)
{
	for (const WindowSnapshot &snapshot : session->windows) {
		xs.push_back(snapshot.frame.x);
		xs.push_back(snapshot.frame.right());
		ys.push_back(snapshot.frame.y);
		ys.push_back(snapshot.frame.bottom());
	}

	for (const MonitorInfo &monitor : enumerate_monitors()) {
		xs.push_back(monitor.bounds.x);
		xs.push_back(monitor.bounds.right());
		ys.push_back(monitor.bounds.y);
		ys.push_back(monitor.bounds.bottom());
	}
}

POINT snapped_point(const Session *session, POINT pt)
{
	if (!session->snapping)
		return pt;

	std::vector<int32_t> xs;
	std::vector<int32_t> ys;
	snap_candidates(session, xs, ys);

	pt.x = snap_value(pt.x, xs);
	pt.y = snap_value(pt.y, ys);
	return pt;
}

void refresh(Session *session)
{
	if (session->hwnd)
		InvalidateRect(session->hwnd, nullptr, FALSE);
}

void set_selection(Session *session, const Rect &rect)
{
	session->view.selection = rect;
	session->view.has_selection = rect.valid();
	session->view.selection_is_initial = false;
	session->view.hint = session->view.has_selection ? session->hint_selected : session->hint_idle;
}

void clear_anchor(Session *session)
{
	session->anchor_window = nullptr;
	session->anchor_frame = Rect{};
	session->view.subrect_mode = false;
}

/* 拖把手時計算新的矩形 */
Rect resize_by_handle(const Rect &start, int handle, int32_t dx, int32_t dy)
{
	int32_t l = start.x;
	int32_t t = start.y;
	int32_t r = start.right();
	int32_t b = start.bottom();

	switch (handle) {
	case 0:
		l += dx;
		t += dy;
		break;
	case 1:
		t += dy;
		break;
	case 2:
		r += dx;
		t += dy;
		break;
	case 3:
		r += dx;
		break;
	case 4:
		r += dx;
		b += dy;
		break;
	case 5:
		b += dy;
		break;
	case 6:
		l += dx;
		b += dy;
		break;
	case 7:
		l += dx;
		break;
	default:
		break;
	}

	return Rect::normalized(l, t, r, b);
}

int handle_at(const Session *session, int32_t x, int32_t y)
{
	if (!session->view.has_selection || session->view.dragging)
		return -1;

	for (int i = 0; i < kHandleCount; ++i) {
		Rect hr = handle_rect(session->view.selection, i);
		/* 命中範圍比畫出來的稍微大一點，比較好抓 */
		hr = hr.inset(-3, -3, -3, -3);
		if (hr.contains(x, y))
			return i;
	}
	return -1;
}

LPCWSTR cursor_for_handle(int handle)
{
	switch (handle) {
	case 0:
	case 4:
		return IDC_SIZENWSE;
	case 2:
	case 6:
		return IDC_SIZENESW;
	case 1:
	case 5:
		return IDC_SIZENS;
	case 3:
	case 7:
		return IDC_SIZEWE;
	default:
		return IDC_CROSS;
	}
}

void finish(Session *session, bool accept)
{
	/* 視窗要等 WM_CLOSE 才真的關掉，這之間還可能收到雙擊的第二下之類的訊息 */
	if (session->done)
		return;

	if (accept && session->view.has_selection && session->view.selection.valid()) {
		Rect region = session->view.selection;

		/* 要在夾到桌面之前判斷：視窗有一部分在螢幕外時，夾過的矩形會跟外框不同 */
		const bool whole_window = region == session->anchor_frame;

		/* 夾到虛擬桌面內，避免拖出畫面產生無效座標 */
		region = region.intersected(session->bounds);

		if (region.valid()) {
			session->result.region = region;

			MonitorInfo monitor;
			if (monitor_from_rect(region, &monitor))
				session->result.monitor_id = monitor.id;

			if (session->anchor_window && IsWindow(session->anchor_window)) {
				session->result.window = session->anchor_window;
				session->result.window_setting = window_setting_string(session->anchor_window);
				session->result.window_frame = session->anchor_frame;

				if (whole_window) {
					session->result.kind = PickKind::Window;
				} else {
					session->result.kind = PickKind::WindowSubRect;
					session->result.sub_rect =
						Rect{region.x - session->anchor_frame.x,
						     region.y - session->anchor_frame.y, region.cx, region.cy};
				}
			} else {
				session->result.kind = PickKind::Region;
			}
		}
	}

	session->done = true;
	PostMessageW(session->hwnd, WM_CLOSE, 0, 0);
}

/* 從按下到現在幾乎沒有位移＝單擊。一定要拿實際按下的位置比，不能用吸附過的
 * drag_origin，否則點在視窗邊緣附近時會被誤判成拖曳。 */
bool is_click(const Session *session, POINT desktop)
{
	return std::abs(desktop.x - session->press_point.x) <= kClickSlop &&
	       std::abs(desktop.y - session->press_point.y) <= kClickSlop;
}

void on_mouse_move(Session *session, POINT desktop)
{
	session->view.cursor_x = desktop.x;
	session->view.cursor_y = desktop.y;

	switch (session->drag) {
	case DragMode::Creating: {
		const POINT end = snapped_point(session, desktop);
		set_selection(session, Rect::normalized(session->drag_origin.x, session->drag_origin.y, end.x, end.y));
		break;
	}
	case DragMode::Moving: {
		/* 手抖個一兩像素不算搬移，放開時還是當成單擊視窗 */
		if (session->view.selection_is_initial && is_click(session, desktop))
			break;

		const int32_t dx = desktop.x - session->drag_origin.x;
		const int32_t dy = desktop.y - session->drag_origin.y;
		set_selection(session, session->drag_start_rect.offset(dx, dy));
		break;
	}
	case DragMode::Resizing: {
		const int32_t dx = desktop.x - session->drag_origin.x;
		const int32_t dy = desktop.y - session->drag_origin.y;
		Rect resized = resize_by_handle(session->drag_start_rect, session->drag_handle, dx, dy);

		if (session->snapping) {
			std::vector<int32_t> xs;
			std::vector<int32_t> ys;
			snap_candidates(session, xs, ys);
			const int32_t l = snap_value(resized.x, xs);
			const int32_t t = snap_value(resized.y, ys);
			const int32_t r = snap_value(resized.right(), xs);
			const int32_t b = snap_value(resized.bottom(), ys);
			resized = Rect::normalized(l, t, r, b);
		}

		set_selection(session, resized);
		break;
	}
	case DragMode::None:
	default: {
		if ((!session->view.has_selection || session->view.selection_is_initial) &&
		    session->options.allow_window_pick) {
			const WindowSnapshot *hovered = window_at(session, desktop.x, desktop.y);
			if (hovered) {
				session->view.hover_window = hovered->hwnd;
				session->view.hover_frame = hovered->frame;
				session->view.hover_radii = radii_for_region(hovered->frame, hovered->frame,
									     hovered->radius);
				session->view.hover_label = hovered->label;
			} else {
				session->view.hover_window = nullptr;
				session->view.hover_label.clear();
			}
		}
		break;
	}
	}

	refresh(session);
}

void on_lbutton_down(Session *session, POINT desktop)
{
	SetCapture(session->hwnd);

	session->press_point = desktop;
	session->drag_origin = desktop;
	session->drag_start_rect = session->view.selection;

	const int handle = handle_at(session, desktop.x, desktop.y);
	if (handle >= 0) {
		session->drag = DragMode::Resizing;
		session->drag_handle = handle;
		session->view.dragging = true;
		return;
	}

	if (session->view.has_selection && session->view.selection.contains(desktop.x, desktop.y)) {
		session->drag = DragMode::Moving;
		session->view.dragging = true;
		return;
	}

	/* 開新的選取。按住 Ctrl 且游標在某個視窗上時，記下錨定視窗 ——
	 * 之後這個選取就會跟著那個視窗跑。 */
	session->drag = DragMode::Creating;
	session->view.dragging = true;

	const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
	const WindowSnapshot *hovered = window_at(session, desktop.x, desktop.y);

	if (ctrl && hovered) {
		session->anchor_window = hovered->hwnd;
		session->anchor_frame = hovered->frame;
		session->view.subrect_mode = true;
	} else {
		clear_anchor(session);
	}

	const POINT start = snapped_point(session, desktop);
	session->drag_origin = start;
	set_selection(session, Rect{});
}

void on_lbutton_up(Session *session, POINT desktop)
{
	if (session->drag == DragMode::None)
		return;

	ReleaseCapture();

	const bool was_creating = session->drag == DragMode::Creating;

	/* 單擊落在「重新選取」帶進來的舊範圍裡：使用者要的是底下那個視窗，
	 * 不是把舊範圍搬移零個像素。 */
	const bool was_on_initial = session->drag == DragMode::Moving && session->view.selection_is_initial;

	session->drag = DragMode::None;
	session->drag_handle = -1;
	session->view.dragging = false;

	if ((was_creating || was_on_initial) && is_click(session, desktop)) {
		const WindowSnapshot *hovered = window_at(session, desktop.x, desktop.y);
		if (session->options.allow_window_pick && hovered) {
			session->anchor_window = hovered->hwnd;
			session->anchor_frame = hovered->frame;
			session->view.subrect_mode = false;
			set_selection(session, hovered->frame);

			/* 單擊視窗就直接完成；按著 Ctrl 則留在畫面上，讓使用者用把手微調 */
			if ((GetKeyState(VK_CONTROL) & 0x8000) == 0) {
				finish(session, true);
				return;
			}
		} else if (was_creating) {
			clear_anchor(session);
			set_selection(session, Rect{});
		}
	}

	refresh(session);
}

void on_key_down(Session *session, WPARAM key)
{
	const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
	const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
	const int32_t step = shift ? 10 : 1;

	switch (key) {
	case VK_ESCAPE:
		finish(session, false);
		return;

	case VK_RETURN:
		finish(session, true);
		return;

	case VK_SPACE: {
		/* 顯示/隱藏 OBS 之後重新截圖，方便使用者確認框的位置 */
		session->suppress_deactivate = true;

		if (session->hider.hiding())
			session->hider.restore();
		else
			session->hider.hide();

		ShowWindow(session->hwnd, SW_HIDE);
		Sleep(kHideSettleMs);
		session->canvas.recapture();
		ShowWindow(session->hwnd, SW_SHOW);
		SetForegroundWindow(session->hwnd);
		SetFocus(session->hwnd);
		collect_windows(session);

		session->suppress_deactivate = false;
		refresh(session);
		return;
	}

	case 'M':
		session->view.magnifier = !session->view.magnifier;
		refresh(session);
		return;

	case VK_LEFT:
	case VK_RIGHT:
	case VK_UP:
	case VK_DOWN: {
		if (!session->view.has_selection)
			return;

		const int32_t dx = (key == VK_LEFT) ? -step : (key == VK_RIGHT) ? step : 0;
		const int32_t dy = (key == VK_UP) ? -step : (key == VK_DOWN) ? step : 0;

		Rect rect = session->view.selection;
		if (ctrl) {
			/* Ctrl：改變大小（拖右下角） */
			rect = Rect::normalized(rect.x, rect.y, rect.right() + dx, rect.bottom() + dy);
		} else {
			rect = rect.offset(dx, dy);
		}

		set_selection(session, rect);
		refresh(session);
		return;
	}

	default:
		return;
	}
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
	if (msg == WM_NCCREATE) {
		auto *create = reinterpret_cast<CREATESTRUCTW *>(lparam);
		SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
		return DefWindowProcW(hwnd, msg, wparam, lparam);
	}

	Session *session = session_from(hwnd);
	if (!session)
		return DefWindowProcW(hwnd, msg, wparam, lparam);

	/* 覆蓋層視窗放在虛擬桌面的原點上，所以客戶端座標 + 原點 = 桌面座標 */
	const auto desktop_point = [session, lparam]() {
		POINT pt = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
		pt.x += session->bounds.x;
		pt.y += session->bounds.y;
		return pt;
	};

	switch (msg) {
	case WM_ERASEBKGND:
		return 1;

	case WM_PAINT: {
		PAINTSTRUCT ps;
		HDC dc = BeginPaint(hwnd, &ps);
		session->canvas.paint(dc, session->view);
		EndPaint(hwnd, &ps);
		return 0;
	}

	case WM_MOUSEMOVE:
		on_mouse_move(session, desktop_point());
		return 0;

	case WM_LBUTTONDOWN:
		on_lbutton_down(session, desktop_point());
		return 0;

	case WM_LBUTTONUP:
		on_lbutton_up(session, desktop_point());
		return 0;

	case WM_LBUTTONDBLCLK:
		finish(session, true);
		return 0;

	case WM_RBUTTONUP:
		/* 右鍵＝清掉目前的選取，回到可以選視窗的狀態 */
		clear_anchor(session);
		set_selection(session, Rect{});
		refresh(session);
		return 0;

	case WM_SETCURSOR: {
		POINT pt;
		GetCursorPos(&pt);
		const int handle = handle_at(session, pt.x, pt.y);
		SetCursor(LoadCursorW(nullptr, cursor_for_handle(handle)));
		return TRUE;
	}

	case WM_KEYDOWN:
		on_key_down(session, wparam);
		return 0;

	case WM_SYSKEYDOWN:
		/* Alt 按住時暫停吸附 */
		if (wparam == VK_MENU) {
			session->snapping = false;
			return 0;
		}
		break;

	case WM_KEYUP:
	case WM_SYSKEYUP:
		if (wparam == VK_MENU) {
			session->snapping = true;
			return 0;
		}
		break;

	case WM_ACTIVATE:
		/* 被搶走焦點就取消，避免覆蓋層卡在畫面上 */
		if (LOWORD(wparam) == WA_INACTIVE && !session->done && !session->suppress_deactivate)
			finish(session, false);
		return 0;

	case WM_CLOSE:
		DestroyWindow(hwnd);
		return 0;

	case WM_DESTROY:
		PostQuitMessage(0);
		return 0;

	default:
		break;
	}

	return DefWindowProcW(hwnd, msg, wparam, lparam);
}

bool ensure_window_class()
{
	static bool registered = false;
	if (registered)
		return true;

	WNDCLASSEXW wc = {};
	wc.cbSize = sizeof(wc);
	wc.style = CS_DBLCLKS | CS_OWNDC;
	wc.lpfnWndProc = wnd_proc;
	wc.hInstance = this_module();
	wc.hCursor = nullptr; /* 自己在 WM_SETCURSOR 處理 */
	wc.lpszClassName = kWindowClass;

	if (!RegisterClassExW(&wc)) {
		const DWORD error = GetLastError();
		if (error != ERROR_CLASS_ALREADY_EXISTS) {
			PC_ERROR(LT_("PickCapture.Log.ClassFailed"), error);
			return false;
		}
	}

	registered = true;
	return true;
}

PickResult run_overlay(const PickOptions &options)
{
	DpiScope dpi;

	Session session;
	session.options = options;
	session.bounds = virtual_screen_rect();
	session.hint_idle = picker_label_for(obs_module_text("PickCapture.Picker.Hint.Idle"));
	session.hint_selected = picker_label_for(obs_module_text("PickCapture.Picker.Hint.Selected"));
	session.view.hint = session.hint_idle;

	if (!session.bounds.valid()) {
		PC_ERROR("%s", LT_("PickCapture.Log.NoVirtualScreen"));
		return PickResult{};
	}

	if (!ensure_window_class())
		return PickResult{};

	if (!picker_paint_startup())
		return PickResult{};

	if (options.hide_obs)
		session.hider.hide();

	if (!session.canvas.init(session.bounds)) {
		session.hider.restore();
		picker_paint_shutdown();
		return PickResult{};
	}

	session.hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kWindowClass, L"", WS_POPUP,
				       session.bounds.x, session.bounds.y, session.bounds.cx, session.bounds.cy,
				       nullptr, nullptr, this_module(), &session);

	if (!session.hwnd) {
		PC_ERROR(LT_("PickCapture.Log.WindowFailed"), GetLastError());
		session.hider.restore();
		picker_paint_shutdown();
		return PickResult{};
	}

	/* 視窗建好之後才收集視窗清單，這樣才能把覆蓋層自己排除掉 */
	session.hider.set_exclude(session.hwnd);
	collect_windows(&session);

	if (options.initial.valid()) {
		set_selection(&session, options.initial);
		clear_anchor(&session);
		session.view.selection_is_initial = true;
		session.view.hint = session.hint_idle;
	}

	POINT cursor = {};
	GetCursorPos(&cursor);
	session.view.cursor_x = cursor.x;
	session.view.cursor_y = cursor.y;

	ShowWindow(session.hwnd, SW_SHOW);
	SetForegroundWindow(session.hwnd);
	SetFocus(session.hwnd);

	MSG msg;
	while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
		TranslateMessage(&msg);
		DispatchMessageW(&msg);
	}

	session.canvas.release();
	session.hider.restore();
	picker_paint_shutdown();

	return session.result;
}

std::atomic<bool> g_running{false};

} // namespace

PickResult run_picker(const PickOptions &options)
{
	bool expected = false;
	if (!g_running.compare_exchange_strong(expected, true)) {
		PC_WARN("%s", LT_("PickCapture.Log.PickerBusy"));
		return PickResult{};
	}

	PickResult result;

	HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	if (!done) {
		g_running = false;
		return result;
	}

	/* 覆蓋層跑在自己的執行緒與訊息迴圈上，呼叫端（通常是 OBS 的 UI 執行緒）
	 * 一邊等一邊繼續抽訊息，所以 OBS 不會假死。 */
	std::thread worker([&options, &result, done]() {
		result = run_overlay(options);
		SetEvent(done);
	});

	for (;;) {
		const DWORD wait = MsgWaitForMultipleObjects(1, &done, FALSE, INFINITE, QS_ALLINPUT);
		if (wait == WAIT_OBJECT_0)
			break;

		if (wait == WAIT_OBJECT_0 + 1) {
			MSG msg;
			while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
				TranslateMessage(&msg);
				DispatchMessageW(&msg);
			}
			continue;
		}

		/* WAIT_FAILED 之類：別卡死，直接退出等待 */
		PC_ERROR(LT_("PickCapture.Log.WaitFailed"), GetLastError());
		break;
	}

	worker.join();
	CloseHandle(done);
	g_running = false;

	return result;
}

} // namespace pc
