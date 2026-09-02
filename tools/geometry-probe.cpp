/* 獨立的驗證用小程式（不是外掛的一部分，也不連結 libobs）。
 *
 * 用來直接檢查最高風險的假設：
 *   1. 我們從 EnumDisplayDevices 推導的 monitor_id 是否真的等於 OBS
 *      monitor_capture 設定裡的那一串裝置介面路徑
 *   2. DWMWA_EXTENDED_FRAME_BOUNDS 與 GetWindowRect 的差距（那圈不可見邊框）
 *   3. Windows 11 圓角半徑的推導結果
 *
 * 建置：cmake --build build --config RelWithDebInfo --target pickcapture-probe
 * 執行：build\RelWithDebInfo\pickcapture-probe.exe [視窗標題的一部分]
 */

#include <windows.h>

#include <clocale>
#include <cstdio>
#include <string>

#include "win/corners.hpp"
#include "win/geometry.hpp"

namespace {

struct FindContext {
	std::wstring needle;
	HWND found = nullptr;
};

BOOL CALLBACK find_by_title(HWND hwnd, LPARAM param)
{
	auto *ctx = reinterpret_cast<FindContext *>(param);

	if (!pc::window_is_capturable(hwnd))
		return TRUE;

	wchar_t title[512] = {};
	if (!GetWindowTextW(hwnd, title, 512))
		return TRUE;

	std::wstring text(title);
	if (text.find(ctx->needle) == std::wstring::npos)
		return TRUE;

	ctx->found = hwnd;
	return FALSE;
}

std::string to_utf8(const wchar_t *text)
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

/* 對照 libobs window-helpers.c 的 encode_dstr：先 '#'，再 ':' */
std::string encode(const std::string &text)
{
	std::string out;
	for (char c : text) {
		if (c == '#')
			out += "#22";
		else if (c == ':')
			out += "#3A";
		else
			out += c;
	}
	return out;
}

/* OBS 的視窗設定字串：title:class:exe */
std::string obs_window_setting(HWND hwnd)
{
	wchar_t title[512] = {};
	GetWindowTextW(hwnd, title, 512);

	wchar_t cls[256] = {};
	GetClassNameW(hwnd, cls, 256);

	std::wstring exe;
	DWORD pid = 0;
	GetWindowThreadProcessId(hwnd, &pid);
	if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
		wchar_t path[MAX_PATH] = {};
		DWORD size = MAX_PATH;
		if (QueryFullProcessImageNameW(process, 0, path, &size)) {
			const wchar_t *slash = wcsrchr(path, L'\\');
			exe = slash ? slash + 1 : path;
		}
		CloseHandle(process);
	}

	return encode(to_utf8(title)) + ":" + encode(to_utf8(cls)) + ":" + encode(to_utf8(exe.c_str()));
}

void print_window(HWND hwnd)
{
	wchar_t title[512] = {};
	GetWindowTextW(hwnd, title, 512);

	pc::Rect frame;
	if (!pc::window_frame_rect(hwnd, &frame)) {
		printf("  (取不到外框)\n");
		return;
	}

	RECT raw = {};
	GetWindowRect(hwnd, &raw);
	const pc::Rect raw_rect = pc::Rect::from_win(raw);

	printf("  標題      : %ls\n", title);
	printf("  OBS 設定字串: %s\n", obs_window_setting(hwnd).c_str());
	printf("  DWM 外框  : %d,%d %dx%d\n", frame.x, frame.y, frame.cx, frame.cy);
	printf("  GetWindowRect: %d,%d %dx%d\n", raw_rect.x, raw_rect.y, raw_rect.cx, raw_rect.cy);
	printf("  兩者差距  : 左%d 上%d 右%d 下%d  <- 這就是不可見的調整邊框\n", frame.x - raw_rect.x,
	       frame.y - raw_rect.y, raw_rect.right() - frame.right(), raw_rect.bottom() - frame.bottom());
	printf("  DPI       : %u\n", pc::window_dpi(hwnd));
	printf("  最大化    : %s\n", pc::window_is_maximized(hwnd) ? "是" : "否");

	const float radius = pc::window_corner_radius(hwnd);
	printf("  圓角半徑  : %.1f px\n", radius);

	const pc::CornerRadii full = pc::radii_for_region(frame, frame, radius);
	printf("  整個視窗的四角: %.1f / %.1f / %.1f / %.1f\n", full.tl, full.tr, full.br, full.bl);

	/* 上緣往下切 100px 的子區域：上面兩個角應該保留、下面兩個角應該歸零 */
	pc::Rect sub = frame;
	sub.cy = (frame.cy > 200) ? 100 : frame.cy;
	const pc::CornerRadii partial = pc::radii_for_region(sub, frame, radius);
	printf("  只取上緣 100px 的四角: %.1f / %.1f / %.1f / %.1f  <- 下面兩角應為 0\n", partial.tl, partial.tr,
	       partial.br, partial.bl);

	pc::MonitorInfo mon;
	if (pc::monitor_from_window(hwnd, &mon))
		printf("  所在顯示器: %s\n", mon.label.c_str());
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
	SetConsoleOutputCP(CP_UTF8);
	/* 沒有這行，printf 的 %ls 遇到非 ASCII 字元就會中途放棄，
	 * 連同一個格式字串後面的換行都不會輸出。 */
	setlocale(LC_ALL, ".UTF8");

	printf("=== Windows 版本 ===\n");
	printf("Windows 11 或更新: %s\n\n", pc::is_windows_11_or_later() ? "是" : "否");

	printf("=== 顯示器 ===\n");
	const pc::Rect vs = pc::virtual_screen_rect();
	printf("虛擬桌面: %d,%d %dx%d\n\n", vs.x, vs.y, vs.cx, vs.cy);

	for (const pc::MonitorInfo &info : pc::enumerate_monitors()) {
		printf("%s%s\n", info.label.c_str(), info.primary ? "  [主要]" : "");
		printf("  裝置      : %ls\n", info.device.c_str());
		printf("  DPI       : %u (%.0f%%)\n", info.dpi, info.dpi * 100.0 / 96.0);
		printf("  monitor_id: %s\n", info.id.empty() ? "(推導失敗！)" : info.id.c_str());
		printf("\n");
	}

	printf("=== 視窗 ===\n");
	if (argc > 1) {
		FindContext ctx;
		ctx.needle = argv[1];
		EnumWindows(find_by_title, reinterpret_cast<LPARAM>(&ctx));

		if (ctx.found) {
			print_window(ctx.found);
		} else {
			printf("找不到標題含有「%ls」的視窗\n", argv[1]);
		}
	} else {
		printf("(前景視窗)\n");
		HWND fg = GetForegroundWindow();
		if (fg)
			print_window(fg);
	}

	return 0;
}
