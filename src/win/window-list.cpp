#include "win/window-list.hpp"

#include <dwmapi.h>

#include <obs-properties.h>
#include <util/dstr.h>
#include <util/windows/window-helpers.h>

#include "win/geometry.hpp"

namespace pc {

namespace {

/* 對照 libobs 的 window-helpers.c::encode_dstr —— 順序不能反：
 * 先把 '#' 換成 "#22"，再把 ':' 換成 "#3A"。反過來會把剛產生的 '#' 二次編碼。 */
std::string encode_component(const char *text)
{
	std::string out;
	if (!text)
		return out;

	for (const char *p = text; *p; ++p) {
		if (*p == '#')
			out += "#22";
		else if (*p == ':')
			out += "#3A";
		else
			out += *p;
	}
	return out;
}

std::string take_dstr(struct dstr *str)
{
	std::string out = str->array ? str->array : "";
	dstr_free(str);
	return out;
}

} // namespace

std::string window_setting_string(HWND hwnd)
{
	if (!hwnd || !IsWindow(hwnd))
		return {};

	struct dstr title = {};
	struct dstr window_class = {};
	struct dstr exe = {};

	ms_get_window_title(&title, hwnd);
	ms_get_window_class(&window_class, hwnd);
	ms_get_window_exe(&exe, hwnd);

	const std::string encoded_title = encode_component(title.array);
	const std::string encoded_class = encode_component(window_class.array);
	const std::string encoded_exe = encode_component(exe.array);

	dstr_free(&title);
	dstr_free(&window_class);
	dstr_free(&exe);

	/* OBS 的格式固定是 title:class:exe */
	return encoded_title + ":" + encoded_class + ":" + encoded_exe;
}

void parse_window_setting(const std::string &setting, std::string *title, std::string *window_class, std::string *exe)
{
	if (title)
		title->clear();
	if (window_class)
		window_class->clear();
	if (exe)
		exe->clear();

	if (setting.empty())
		return;

	char *parsed_class = nullptr;
	char *parsed_title = nullptr;
	char *parsed_exe = nullptr;

	ms_build_window_strings(setting.c_str(), &parsed_class, &parsed_title, &parsed_exe);

	if (title && parsed_title)
		*title = parsed_title;
	if (window_class && parsed_class)
		*window_class = parsed_class;
	if (exe && parsed_exe)
		*exe = parsed_exe;

	bfree(parsed_class);
	bfree(parsed_title);
	bfree(parsed_exe);
}

HWND find_window_by_setting(const std::string &setting, int priority, bool include_minimized)
{
	if (setting.empty())
		return nullptr;

	char *window_class = nullptr;
	char *title = nullptr;
	char *exe = nullptr;

	ms_build_window_strings(setting.c_str(), &window_class, &title, &exe);

	const auto mode = include_minimized ? INCLUDE_MINIMIZED : EXCLUDE_MINIMIZED;
	HWND hwnd = ms_find_window(mode, static_cast<enum window_priority>(priority), window_class, title, exe);

	bfree(window_class);
	bfree(title);
	bfree(exe);

	return hwnd;
}

void fill_window_property_list(obs_property *prop, bool include_minimized)
{
	if (!prop)
		return;

	const auto mode = include_minimized ? INCLUDE_MINIMIZED : EXCLUDE_MINIMIZED;
	ms_fill_window_list(reinterpret_cast<obs_property_t *>(prop), mode, nullptr);
}

/* 對照 libobs window-helpers.c 的 check_window_valid(EXCLUDE_MINIMIZED)。
 * 那支是 static 的沒有匯出，這裡照抄判斷條件，簽章才會跟真正的清單同步。
 * 另外多排除本行程的視窗 —— OBS 自己的對話方塊（包含屬性視窗本身）開開關關
 * 不該被當成「桌面上的應用變了」。 */
static bool window_is_listable(HWND hwnd)
{
	if (!IsWindowVisible(hwnd) || IsIconic(hwnd))
		return false;

	DWORD cloaked = 0;
	if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0)
		return false;

	if (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)
		return false;
	if (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CHILD)
		return false;

	RECT rect = {};
	if (!GetClientRect(hwnd, &rect) || rect.right == 0 || rect.bottom == 0)
		return false;

	DWORD pid = 0;
	GetWindowThreadProcessId(hwnd, &pid);
	return pid != GetCurrentProcessId();
}

uint64_t window_list_signature()
{
	/* FNV-1a 64 */
	uint64_t hash = 14695981039346656037ull;

	for (HWND hwnd = GetTopWindow(nullptr); hwnd; hwnd = GetWindow(hwnd, GW_HWNDNEXT)) {
		if (!window_is_listable(hwnd))
			continue;

		const auto value = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hwnd));
		for (int i = 0; i < 8; ++i) {
			hash ^= (value >> (i * 8)) & 0xff;
			hash *= 1099511628211ull;
		}
	}

	return hash;
}

std::string window_title(HWND hwnd)
{
	if (!hwnd || !IsWindow(hwnd))
		return {};

	struct dstr title = {};
	ms_get_window_title(&title, hwnd);
	return take_dstr(&title);
}

std::string window_class_name(HWND hwnd)
{
	if (!hwnd || !IsWindow(hwnd))
		return {};

	struct dstr window_class = {};
	ms_get_window_class(&window_class, hwnd);
	return take_dstr(&window_class);
}

std::string window_exe(HWND hwnd)
{
	if (!hwnd || !IsWindow(hwnd))
		return {};

	struct dstr exe = {};
	ms_get_window_exe(&exe, hwnd);
	return take_dstr(&exe);
}

HWND window_from_point_excluding(int32_t x, int32_t y, const std::vector<HWND> &exclude)
{
	DpiScope dpi;

	/* 依 Z 序由上而下走訪 top-level 視窗。不能用 WindowFromPoint —— 覆蓋層自己
	 * 蓋在最上層，會永遠命中它自己。 */
	for (HWND hwnd = GetTopWindow(nullptr); hwnd; hwnd = GetWindow(hwnd, GW_HWNDNEXT)) {
		bool skipped = false;
		for (HWND excluded : exclude) {
			if (hwnd == excluded) {
				skipped = true;
				break;
			}
		}
		if (skipped)
			continue;

		if (!window_is_capturable(hwnd))
			continue;

		Rect frame;
		if (!window_frame_rect(hwnd, &frame))
			continue;

		if (frame.contains(x, y))
			return hwnd;
	}

	return nullptr;
}

std::vector<HWND> capturable_windows_z_order(const std::vector<HWND> &exclude)
{
	DpiScope dpi;

	std::vector<HWND> windows;
	for (HWND hwnd = GetTopWindow(nullptr); hwnd; hwnd = GetWindow(hwnd, GW_HWNDNEXT)) {
		bool skipped = false;
		for (HWND excluded : exclude) {
			if (hwnd == excluded) {
				skipped = true;
				break;
			}
		}
		if (skipped)
			continue;

		if (window_is_capturable(hwnd))
			windows.push_back(hwnd);
	}

	return windows;
}

} // namespace pc
