/* 選取覆蓋層的煙霧測試（不是外掛的一部分）。
 *
 * 覆蓋層是整包程式裡唯一無法靠 OBS 的 log 驗證的部分 —— 它需要真的被開起來、
 * 收到滑鼠鍵盤事件、畫出東西、然後回傳結果。這支程式把它單獨跑起來：
 *
 *   picker-probe.exe                    手動操作（自己拖、自己按 Enter）
 *   picker-probe.exe --auto             自動拉一個已知的框，再比對回傳值
 *   picker-probe.exe --auto-window <關鍵字>
 *                                       自動單擊標題含該關鍵字的視窗，驗證單擊後
 *                                       不必按 Enter 就直接完成，以及視窗命中測試
 *                                       與 OBS 視窗字串編碼
 *     後面可再加：
 *       --initial                       模擬「重新選取」：先帶入一塊蓋住點擊位置的舊範圍
 *       --ctrl                          Ctrl+單擊，驗證它會停下來等 Enter
 *
 * 內建看門狗：不管發生什麼事，12 秒後一定強制結束，
 * 絕不會把一個全螢幕覆蓋層卡在使用者畫面上。
 */

#include <windows.h>

#include <clocale>
#include <cstdio>
#include <cwchar>
#include <string>
#include <thread>

#include "picker/picker.hpp"
#include "win/geometry.hpp"
#include "win/window-list.hpp"

/* 覆蓋層會呼叫 obs_module_text() 取語系字串。那是每個 OBS 模組自己定義的函式，
 * 獨立執行時我們直接回傳鍵名即可。 */
extern "C" const char *obs_module_text(const char *val)
{
	return val;
}

namespace {

constexpr DWORD kWatchdogMs = 12000;

/* 自動測試要拉出來的框（桌面座標） */
constexpr int kDragX0 = 500;
constexpr int kDragY0 = 400;
constexpr int kDragX1 = 1100;
constexpr int kDragY1 = 800;

void send_mouse(DWORD flags)
{
	INPUT input = {};
	input.type = INPUT_MOUSE;
	input.mi.dwFlags = flags;
	SendInput(1, &input, sizeof(input));
}

void send_key(WORD vk)
{
	INPUT input[2] = {};
	input[0].type = INPUT_KEYBOARD;
	input[0].ki.wVk = vk;
	input[1] = input[0];
	input[1].ki.dwFlags = KEYEVENTF_KEYUP;
	SendInput(2, input, sizeof(INPUT));
}

void send_ctrl(bool down)
{
	INPUT input = {};
	input.type = INPUT_KEYBOARD;
	input.ki.wVk = VK_CONTROL;
	input.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
	SendInput(1, &input, sizeof(input));
}

void synthesise_drag()
{
	/* 等覆蓋層真的出現 */
	Sleep(1200);

	SetCursorPos(kDragX0, kDragY0);
	Sleep(80);
	send_mouse(MOUSEEVENTF_LEFTDOWN);
	Sleep(60);

	/* 分幾步移動，讓 WM_MOUSEMOVE 真的一路跑過狀態機 */
	for (int step = 1; step <= 8; ++step) {
		const int x = kDragX0 + (kDragX1 - kDragX0) * step / 8;
		const int y = kDragY0 + (kDragY1 - kDragY0) * step / 8;
		SetCursorPos(x, y);
		Sleep(30);
	}

	Sleep(80);
	send_mouse(MOUSEEVENTF_LEFTUP);
	Sleep(250);

	send_key(VK_RETURN);
}

HWND overlay_window()
{
	return FindWindowW(L"PickCaptureOverlay", nullptr);
}

/* --ctrl 時，單擊後覆蓋層應該還開著 */
bool g_overlay_waited = false;

/* 單擊視窗中央。一般單擊不送 Enter —— 覆蓋層應該自己結束。 */
void synthesise_window_click(int x, int y, bool ctrl)
{
	Sleep(1200);

	SetCursorPos(x, y);
	Sleep(250); /* 讓 WM_MOUSEMOVE 先跑過命中測試、畫出高亮 */

	if (ctrl)
		send_ctrl(true);
	send_mouse(MOUSEEVENTF_LEFTDOWN);
	Sleep(60);
	send_mouse(MOUSEEVENTF_LEFTUP);
	Sleep(300);

	if (ctrl) {
		send_ctrl(false);
		Sleep(100);

		/* 直接送給覆蓋層而不是用 SendInput：萬一它已經關了，
		 * Enter 才不會打進使用者的其他視窗。 */
		if (HWND overlay = overlay_window()) {
			g_overlay_waited = true;
			PostMessageW(overlay, WM_KEYDOWN, VK_RETURN, 0);
		}
	}
}

/* 找出標題含有 needle 的可挑選視窗，回傳它的外框 */
bool find_window_frame(const wchar_t *needle, pc::Rect *out, std::wstring *title_out, HWND *hwnd_out)
{
	for (HWND hwnd : pc::capturable_windows_z_order({})) {
		wchar_t title[512] = {};
		GetWindowTextW(hwnd, title, 512);

		if (!needle || !*needle || std::wcsstr(title, needle) == nullptr)
			continue;

		if (!pc::window_frame_rect(hwnd, out))
			continue;

		if (title_out)
			*title_out = title;
		if (hwnd_out)
			*hwnd_out = hwnd;
		return true;
	}
	return false;
}

DWORD WINAPI watchdog(LPVOID)
{
	Sleep(kWatchdogMs);
	fprintf(stderr, "\n看門狗逾時 —— 強制結束，避免覆蓋層卡在畫面上。\n");
	ExitProcess(2);
}

const char *kind_name(pc::PickKind kind)
{
	switch (kind) {
	case pc::PickKind::Region:
		return "Region（固定區域）";
	case pc::PickKind::Window:
		return "Window（整個視窗）";
	case pc::PickKind::WindowSubRect:
		return "WindowSubRect（視窗子區域）";
	case pc::PickKind::Cancelled:
	default:
		return "Cancelled（取消）";
	}
}

} // namespace

/* 用 wmain 而不是 main：命令列參數在 main 裡是主控台字碼頁編碼，
 * 中文關鍵字會被轉壞。wmain 直接拿到 UTF-16。 */
int wmain(int argc, wchar_t **argv)
{
	SetConsoleOutputCP(CP_UTF8);
	setlocale(LC_ALL, ".UTF8");

	const bool drag_mode = argc > 1 && std::wcscmp(argv[1], L"--auto") == 0;
	const bool window_mode = argc > 2 && std::wcscmp(argv[1], L"--auto-window") == 0;

	bool with_initial = false;
	bool with_ctrl = false;
	for (int i = 3; i < argc; ++i) {
		with_initial = with_initial || std::wcscmp(argv[i], L"--initial") == 0;
		with_ctrl = with_ctrl || std::wcscmp(argv[i], L"--ctrl") == 0;
	}

	CreateThread(nullptr, 0, watchdog, nullptr, 0, nullptr);

	/* SetForegroundWindow 只有在自己已經是前景行程時才會成功，
	 * 否則覆蓋層拿不到鍵盤焦點，Enter 就沒作用。 */
	if (HWND console = GetConsoleWindow())
		SetForegroundWindow(console);

	pc::Rect expected_frame;
	std::wstring expected_title;
	std::string expected_setting;

	std::thread input_thread;

	pc::PickOptions options;
	options.hide_obs = false; /* 沒有 OBS 要藏 */

	if (drag_mode) {
		printf("自動模式：將拉出 %d,%d → %d,%d 的框\n", kDragX0, kDragY0, kDragX1, kDragY1);
		input_thread = std::thread(synthesise_drag);
	} else if (window_mode) {
		HWND target = nullptr;
		if (!find_window_frame(argv[2], &expected_frame, &expected_title, &target)) {
			printf("找不到標題含有「%ls」的視窗\n", argv[2]);
			return 1;
		}

		/* 用這個視窗的中央當作點擊位置，但**不能**假設它就是答案 ——
		 * 它可能被別的視窗蓋住，而覆蓋層的契約是「回傳該點 Z 序最上層的視窗」。
		 * 所以預期值改用同一個命中測試函式在該點的判定。 */
		const int cx = expected_frame.x + expected_frame.cx / 2;
		const int cy = expected_frame.y + expected_frame.cy / 2;

		HWND topmost = pc::window_from_point_excluding(cx, cy, {});
		if (!topmost || !pc::window_frame_rect(topmost, &expected_frame)) {
			printf("點 %d,%d 上找不到任何可挑選的視窗\n", cx, cy);
			return 1;
		}

		expected_setting = pc::window_setting_string(topmost);

		wchar_t topmost_title[512] = {};
		GetWindowTextW(topmost, topmost_title, 512);

		printf("自動視窗模式：以「%ls」的中央 %d,%d 為點擊位置\n", expected_title.c_str(), cx, cy);
		printf("該點 Z 序最上層的視窗是「%ls」，外框 %d,%d %dx%d\n", topmost_title, expected_frame.x,
		       expected_frame.y, expected_frame.cx, expected_frame.cy);

		input_thread = std::thread(synthesise_window_click, cx, cy, with_ctrl);

		if (with_initial)
			options.initial = pc::Rect{cx - 200, cy - 150, 400, 300};
	} else {
		printf("手動模式：自己拖一個框，Enter 確認、Esc 取消（12 秒後自動結束）\n");
	}

	const pc::PickResult result = pc::run_picker(options);

	if (input_thread.joinable())
		input_thread.join();

	printf("\n=== 結果 ===\n");
	printf("類型      : %s\n", kind_name(result.kind));
	printf("區域      : %d,%d %dx%d\n", result.region.x, result.region.y, result.region.cx, result.region.cy);
	printf("monitor_id: %s\n", result.monitor_id.empty() ? "(空)" : result.monitor_id.c_str());

	if (result.window) {
		printf("視窗字串  : %s\n", result.window_setting.c_str());
		printf("視窗外框  : %d,%d %dx%d\n", result.window_frame.x, result.window_frame.y,
		       result.window_frame.cx, result.window_frame.cy);
		printf("子區域    : %d,%d %dx%d\n", result.sub_rect.x, result.sub_rect.y, result.sub_rect.cx,
		       result.sub_rect.cy);
	}

	if (window_mode) {
		const bool ok = result.kind == pc::PickKind::Window && result.region == expected_frame &&
				result.window_setting == expected_setting && g_overlay_waited == with_ctrl;
		printf("\n預期      : Window，區域 %d,%d %dx%d\n", expected_frame.x, expected_frame.y,
		       expected_frame.cx, expected_frame.cy);
		printf("預期字串  : %s\n", expected_setting.c_str());
		printf("判定      : %s\n", ok ? "通過" : "不符");
		return ok ? 0 : 1;
	}

	if (!drag_mode)
		return result.kind == pc::PickKind::Cancelled ? 1 : 0;

	/* 自動模式：比對回傳值。允許一點誤差，因為邊緣吸附可能把框對齊到
	 * 附近的視窗邊或螢幕邊。 */
	const int expected_w = kDragX1 - kDragX0;
	const int expected_h = kDragY1 - kDragY0;
	const int tolerance = 12;

	const bool ok = result.kind == pc::PickKind::Region && std::abs(result.region.x - kDragX0) <= tolerance &&
			std::abs(result.region.y - kDragY0) <= tolerance &&
			std::abs(result.region.cx - expected_w) <= tolerance &&
			std::abs(result.region.cy - expected_h) <= tolerance;

	printf("\n預期      : %d,%d %dx%d（容許誤差 %dpx，吸附可能微調）\n", kDragX0, kDragY0, expected_w,
	       expected_h, tolerance);
	printf("判定      : %s\n", ok ? "通過" : "不符");

	return ok ? 0 : 1;
}
