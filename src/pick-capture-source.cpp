#include "pick-capture-source.hpp"

#include <obs-module.h>
#include <util/platform.h>
#include <util/windows/window-helpers.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "monitor-pool.hpp"
#include "picker/picker.hpp"
#include "plugin-support.hpp"
#include "win/corners.hpp"
#include "win/geometry.hpp"
#include "win/window-list.hpp"

namespace {

/* ------------------------------------------------------------------------- */
/* 設定鍵                                                                      */
/* ------------------------------------------------------------------------- */

constexpr const char *kSourceId = "pick_capture";

constexpr const char *S_MODE = "mode";
constexpr const char *S_MONITOR_ID = "monitor_id";
constexpr const char *S_X = "x";
constexpr const char *S_Y = "y";
constexpr const char *S_W = "w";
constexpr const char *S_H = "h";
constexpr const char *S_WINDOW = "window";
constexpr const char *S_PRIORITY = "priority";
constexpr const char *S_FOLLOW = "follow";
constexpr const char *S_USE_SUBRECT = "use_subrect";
constexpr const char *S_SUB_X = "sub_x";
constexpr const char *S_SUB_Y = "sub_y";
constexpr const char *S_SUB_W = "sub_w";
constexpr const char *S_SUB_H = "sub_h";
constexpr const char *S_SUB_BASE_W = "sub_base_w";
constexpr const char *S_SUB_BASE_H = "sub_base_h";
constexpr const char *S_SUB_ANCHOR = "sub_anchor";
constexpr const char *S_INSET_L = "inset_l";
constexpr const char *S_INSET_T = "inset_t";
constexpr const char *S_INSET_R = "inset_r";
constexpr const char *S_INSET_B = "inset_b";
constexpr const char *S_CORNER_MODE = "corner_mode";
constexpr const char *S_CORNER_RADIUS = "corner_radius";
constexpr const char *S_CORNER_AA = "corner_aa";
constexpr const char *S_SCALE_MODE = "scale_mode";
constexpr const char *S_CAPTURE_CURSOR = "capture_cursor";
constexpr const char *S_METHOD = "method";
constexpr const char *S_FORCE_SDR = "force_sdr";
constexpr const char *S_ON_MISSING = "on_missing";

constexpr const char *P_PICK_BUTTON = "pick";

enum Mode { MODE_REGION = 0, MODE_WINDOW = 1 };
enum CornerMode { CORNER_OFF = 0, CORNER_AUTO = 1, CORNER_CUSTOM = 2 };
enum SubAnchor { ANCHOR_TOP_LEFT = 0, ANCHOR_PROPORTIONAL = 1 };
enum OnMissing { MISSING_LAST_FRAME = 0, MISSING_TRANSPARENT = 1, MISSING_BLACK = 2 };

/* 放大取樣方式。數值要固定，存檔相容。 */
enum ScaleMode { SCALE_SHARP = 0, SCALE_BICUBIC = 1, SCALE_BILINEAR = 2, SCALE_POINT = 3 };

/* 找不到視窗時每隔多久重找一次（秒），對照 win-capture 的 WC_CHECK_TIMER */
constexpr float kWindowSearchInterval = 1.0f;

/* 屬性視窗開著的時候，每隔多久檢查一次桌面上的視窗有沒有變（秒）。
 * 只在對話方塊開著時才做，關著時完全不花成本。 */
constexpr float kWindowListPollInterval = 1.0f;

/* 視窗跨到另一台螢幕時，要連續維持多久才真的切換擷取來源（秒）。
 * 沒有這個去抖，把視窗慢慢拖過螢幕交界會反覆重建 WGC 工作階段。 */
constexpr float kMonitorSwitchDelay = 0.25f;

/* ------------------------------------------------------------------------- */
/* 狀態                                                                        */
/* ------------------------------------------------------------------------- */

struct Settings {
	int mode = MODE_REGION;
	std::string monitor_id; /* 空字串＝自動依區域所在螢幕 */
	pc::Rect region;

	std::string window;
	int priority = WINDOW_PRIORITY_TITLE;
	bool follow = true;

	bool use_subrect = false;
	pc::Rect sub_rect;
	int sub_base_w = 0;
	int sub_base_h = 0;
	int sub_anchor = ANCHOR_TOP_LEFT;

	int inset_l = 0;
	int inset_t = 0;
	int inset_r = 0;
	int inset_b = 0;

	int corner_mode = CORNER_AUTO;
	double corner_radius = 8.0;
	double corner_aa = 1.0;

	int scale_mode = SCALE_SHARP;

	bool capture_cursor = true;
	int method = 0;
	bool force_sdr = false;

	int on_missing = MISSING_LAST_FRAME;
};

struct PickCapture {
	obs_source_t *source = nullptr;

	/* 設定由 OBS 的任意執行緒寫入，繪圖執行緒讀取 */
	std::mutex settings_mutex;
	Settings settings;

	/* --- 以下只在繪圖執行緒（video_tick / video_render）使用，不需要鎖 --- */
	obs_source_t *child = nullptr;
	pc::MonitorCaptureKey child_key;
	pc::Rect child_monitor_bounds;

	HWND window = nullptr;
	float window_search_timer = 0.0f;

	std::string pending_monitor_id;
	float monitor_switch_timer = 0.0f;

	pc::Rect target;
	bool target_valid = false;
	pc::CornerRadii radii;

	/* follow == false 時，第一次算出來的矩形就凍結住 */
	bool frozen = false;
	pc::Rect frozen_target;
	pc::CornerRadii frozen_radii;

	gs_texrender_t *texrender = nullptr;
	gs_color_format texrender_format = GS_RGBA;
	bool have_frame = false;
	bool logged_first_frame = false;
	uint32_t last_width = 0;
	uint32_t last_height = 0;

	gs_effect_t *effect = nullptr;
	gs_eparam_t *param_image = nullptr;
	gs_eparam_t *param_size = nullptr;
	gs_eparam_t *param_radii = nullptr;
	gs_eparam_t *param_aa = nullptr;

	obs_hotkey_id repick_hotkey = OBS_INVALID_HOTKEY_ID;

	/* 屬性對話方塊開著的數量。OBS 重新載入屬性時會先建新的 obs_properties_t
	 * 再銷毀舊的，所以用計數而不是布林值。由 UI 執行緒加減、繪圖執行緒讀取。 */
	std::atomic<int> props_open{0};

	/* --- 視窗清單輪詢狀態，只在繪圖執行緒使用 --- */
	bool polling_window_list = false;
	float window_list_timer = 0.0f;
	uint64_t window_list_sig = 0;
};

/* 掛在 obs_properties_t 上的守衛：對話方塊關閉（或重新載入）時 OBS 會銷毀
 * properties，藉此把 props_open 減回去。用弱參考確認來源還活著才碰它。 */
struct PropsGuard {
	obs_weak_source_t *weak = nullptr;
	PickCapture *ctx = nullptr;
};

void props_guard_destroy(void *param)
{
	auto *guard = static_cast<PropsGuard *>(param);
	if (!guard)
		return;

	obs_source_t *source = obs_weak_source_get_source(guard->weak);
	if (source) {
		guard->ctx->props_open.fetch_sub(1);
		obs_source_release(source);
	}

	obs_weak_source_release(guard->weak);
	delete guard;
}

/* ------------------------------------------------------------------------- */
/* 設定讀取                                                                    */
/* ------------------------------------------------------------------------- */

Settings read_settings(obs_data_t *data)
{
	Settings s;
	s.mode = static_cast<int>(obs_data_get_int(data, S_MODE));
	s.monitor_id = obs_data_get_string(data, S_MONITOR_ID);
	s.region = pc::Rect{static_cast<int32_t>(obs_data_get_int(data, S_X)),
			    static_cast<int32_t>(obs_data_get_int(data, S_Y)),
			    static_cast<int32_t>(obs_data_get_int(data, S_W)),
			    static_cast<int32_t>(obs_data_get_int(data, S_H))};

	s.window = obs_data_get_string(data, S_WINDOW);
	s.priority = static_cast<int>(obs_data_get_int(data, S_PRIORITY));
	s.follow = obs_data_get_bool(data, S_FOLLOW);

	s.use_subrect = obs_data_get_bool(data, S_USE_SUBRECT);
	s.sub_rect = pc::Rect{static_cast<int32_t>(obs_data_get_int(data, S_SUB_X)),
			      static_cast<int32_t>(obs_data_get_int(data, S_SUB_Y)),
			      static_cast<int32_t>(obs_data_get_int(data, S_SUB_W)),
			      static_cast<int32_t>(obs_data_get_int(data, S_SUB_H))};
	s.sub_base_w = static_cast<int>(obs_data_get_int(data, S_SUB_BASE_W));
	s.sub_base_h = static_cast<int>(obs_data_get_int(data, S_SUB_BASE_H));
	s.sub_anchor = static_cast<int>(obs_data_get_int(data, S_SUB_ANCHOR));

	s.inset_l = static_cast<int>(obs_data_get_int(data, S_INSET_L));
	s.inset_t = static_cast<int>(obs_data_get_int(data, S_INSET_T));
	s.inset_r = static_cast<int>(obs_data_get_int(data, S_INSET_R));
	s.inset_b = static_cast<int>(obs_data_get_int(data, S_INSET_B));

	s.corner_mode = static_cast<int>(obs_data_get_int(data, S_CORNER_MODE));
	s.corner_radius = obs_data_get_double(data, S_CORNER_RADIUS);
	s.corner_aa = obs_data_get_double(data, S_CORNER_AA);
	s.scale_mode = static_cast<int>(obs_data_get_int(data, S_SCALE_MODE));

	s.capture_cursor = obs_data_get_bool(data, S_CAPTURE_CURSOR);
	s.method = static_cast<int>(obs_data_get_int(data, S_METHOD));
	s.force_sdr = obs_data_get_bool(data, S_FORCE_SDR);

	s.on_missing = static_cast<int>(obs_data_get_int(data, S_ON_MISSING));
	return s;
}

/* ------------------------------------------------------------------------- */
/* 子來源生命週期                                                              */
/* ------------------------------------------------------------------------- */

/* 重要：子來源必須透過 obs_source_add_active_child() 掛上去，OBS 才會把
 * showing / active 的參考往下傳；沒有這一步，WGC 的擷取工作階段根本不會啟動，
 * 畫面會是全黑。搭配 enum_active_sources 回呼，之後場景切換造成的顯示狀態
 * 變化才會繼續傳遞下去。 */
void detach_child(PickCapture *ctx)
{
	if (!ctx->child)
		return;

	obs_source_remove_active_child(ctx->source, ctx->child);
	pc::monitor_pool_release(ctx->child);
	ctx->child = nullptr;
	ctx->child_key = pc::MonitorCaptureKey{};
	ctx->child_monitor_bounds = pc::Rect{};
}

bool attach_child(PickCapture *ctx, const pc::MonitorCaptureKey &key, const pc::Rect &monitor_bounds)
{
	detach_child(ctx);

	obs_source_t *child = pc::monitor_pool_acquire(key);
	if (!child)
		return false;

	if (!obs_source_add_active_child(ctx->source, child)) {
		PC_ERROR("%s", LT_("PickCapture.Log.AddChildFailed"));
		pc::monitor_pool_release(child);
		return false;
	}

	ctx->child = child;
	ctx->child_key = key;
	ctx->child_monitor_bounds = monitor_bounds;
	return true;
}

/* ------------------------------------------------------------------------- */
/* 目標矩形計算                                                                */
/* ------------------------------------------------------------------------- */

/* 依錨定方式把「選取當下的相對子矩形」換算到「現在的視窗外框」上。 */
pc::Rect apply_subrect(const pc::Rect &frame, const Settings &s)
{
	if (!s.sub_rect.valid())
		return frame;

	if (s.sub_anchor == ANCHOR_PROPORTIONAL && s.sub_base_w > 0 && s.sub_base_h > 0) {
		const double sx = static_cast<double>(frame.cx) / s.sub_base_w;
		const double sy = static_cast<double>(frame.cy) / s.sub_base_h;
		return pc::Rect{frame.x + static_cast<int32_t>(s.sub_rect.x * sx),
				frame.y + static_cast<int32_t>(s.sub_rect.y * sy),
				static_cast<int32_t>(s.sub_rect.cx * sx),
				static_cast<int32_t>(s.sub_rect.cy * sy)};
	}

	/* 左上固定、大小不變 */
	return pc::Rect{frame.x + s.sub_rect.x, frame.y + s.sub_rect.y, s.sub_rect.cx, s.sub_rect.cy};
}

float corner_radius_for(const Settings &s, HWND hwnd)
{
	switch (s.corner_mode) {
	case CORNER_OFF:
		return 0.0f;
	case CORNER_CUSTOM:
		return static_cast<float>(s.corner_radius);
	case CORNER_AUTO:
	default:
		return hwnd ? pc::window_corner_radius(hwnd) : 0.0f;
	}
}

/* ------------------------------------------------------------------------- */
/* obs_source_info 回呼                                                        */
/* ------------------------------------------------------------------------- */

const char *pc_get_name(void *)
{
	return T_("PickCapture.SourceName");
}

void pc_repick_hotkey(void *data, obs_hotkey_id, obs_hotkey_t *, bool pressed);

void *pc_create(obs_data_t *settings, obs_source_t *source)
{
	auto *ctx = new PickCapture();
	ctx->source = source;
	ctx->settings = read_settings(settings);

	obs_enter_graphics();
	ctx->texrender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	ctx->texrender_format = GS_RGBA;

	char *effect_path = obs_module_file("effects/rounded-corners.effect");
	if (effect_path) {
		char *errors = nullptr;
		ctx->effect = gs_effect_create_from_file(effect_path, &errors);
		if (!ctx->effect)
			PC_ERROR(LT_("PickCapture.Log.EffectLoadFailed"),
				 errors ? errors : LT_("PickCapture.Log.NoErrorMessage"));
		bfree(errors);
		bfree(effect_path);
	} else {
		PC_ERROR("%s", LT_("PickCapture.Log.EffectMissing"));
	}

	if (ctx->effect) {
		ctx->param_image = gs_effect_get_param_by_name(ctx->effect, "image");
		ctx->param_size = gs_effect_get_param_by_name(ctx->effect, "size");
		ctx->param_radii = gs_effect_get_param_by_name(ctx->effect, "radii");
		ctx->param_aa = gs_effect_get_param_by_name(ctx->effect, "aa");
	}
	obs_leave_graphics();

	ctx->repick_hotkey = obs_hotkey_register_source(source, "pickcapture.repick",
							T_("PickCapture.Hotkey.Repick"), pc_repick_hotkey, ctx);

	return ctx;
}

void pc_destroy(void *data)
{
	auto *ctx = static_cast<PickCapture *>(data);
	if (!ctx)
		return;

	detach_child(ctx);

	obs_enter_graphics();
	if (ctx->texrender)
		gs_texrender_destroy(ctx->texrender);
	if (ctx->effect)
		gs_effect_destroy(ctx->effect);
	obs_leave_graphics();

	delete ctx;
}

void pc_update(void *data, obs_data_t *settings)
{
	auto *ctx = static_cast<PickCapture *>(data);

	{
		std::lock_guard<std::mutex> lock(ctx->settings_mutex);
		ctx->settings = read_settings(settings);
	}

	/* 設定變了就重新解析，別讓凍結的舊矩形殘留 */
	ctx->frozen = false;
	ctx->window = nullptr;
	ctx->window_search_timer = kWindowSearchInterval;
	ctx->pending_monitor_id.clear();
	ctx->monitor_switch_timer = 0.0f;
}

void pc_defaults(obs_data_t *defaults)
{
	obs_data_set_default_int(defaults, S_MODE, MODE_REGION);
	obs_data_set_default_string(defaults, S_MONITOR_ID, "");
	obs_data_set_default_int(defaults, S_PRIORITY, WINDOW_PRIORITY_TITLE);
	obs_data_set_default_bool(defaults, S_FOLLOW, true);
	obs_data_set_default_bool(defaults, S_USE_SUBRECT, false);
	obs_data_set_default_int(defaults, S_SUB_ANCHOR, ANCHOR_TOP_LEFT);
	obs_data_set_default_int(defaults, S_CORNER_MODE, CORNER_AUTO);
	obs_data_set_default_double(defaults, S_CORNER_RADIUS, 8.0);
	obs_data_set_default_double(defaults, S_CORNER_AA, 1.0);
	obs_data_set_default_int(defaults, S_SCALE_MODE, SCALE_SHARP);
	obs_data_set_default_bool(defaults, S_CAPTURE_CURSOR, true);
	obs_data_set_default_int(defaults, S_METHOD, 0);
	obs_data_set_default_bool(defaults, S_FORCE_SDR, false);
	obs_data_set_default_int(defaults, S_ON_MISSING, MISSING_LAST_FRAME);
}

uint32_t pc_get_width(void *data)
{
	auto *ctx = static_cast<PickCapture *>(data);
	if (ctx->target_valid)
		return static_cast<uint32_t>(ctx->target.cx);
	return ctx->last_width;
}

uint32_t pc_get_height(void *data)
{
	auto *ctx = static_cast<PickCapture *>(data);
	if (ctx->target_valid)
		return static_cast<uint32_t>(ctx->target.cy);
	return ctx->last_height;
}

void pc_enum_active_sources(void *data, obs_source_enum_proc_t cb, void *param)
{
	auto *ctx = static_cast<PickCapture *>(data);
	if (ctx->child)
		cb(ctx->source, ctx->child, param);
}

/* 屬性對話方塊開著的期間，偵測到桌面上有應用開啟／關閉／最小化就重建一次
 * 屬性，讓視窗下拉清單不會停在打開對話方塊當下的快照。 */
void poll_window_list(PickCapture *ctx, float seconds)
{
	const bool open = ctx->props_open.load(std::memory_order_relaxed) > 0;

	if (open != ctx->polling_window_list) {
		ctx->polling_window_list = open;
		ctx->window_list_timer = 0.0f;
		/* 剛打開時清單本來就是新的，只記下基準，不必馬上重建 */
		if (open)
			ctx->window_list_sig = pc::window_list_signature();
		return;
	}

	if (!open)
		return;

	ctx->window_list_timer += seconds;
	if (ctx->window_list_timer < kWindowListPollInterval)
		return;

	ctx->window_list_timer = 0.0f;

	const uint64_t sig = pc::window_list_signature();
	if (sig == ctx->window_list_sig)
		return;

	ctx->window_list_sig = sig;
	obs_source_update_properties(ctx->source);
}

void pc_tick(void *data, float seconds)
{
	auto *ctx = static_cast<PickCapture *>(data);

	Settings s;
	{
		std::lock_guard<std::mutex> lock(ctx->settings_mutex);
		s = ctx->settings;
	}

	pc::DpiScope dpi;

	poll_window_list(ctx, seconds);

	pc::Rect target;
	pc::CornerRadii radii;
	bool ok = false;

	if (s.mode == MODE_REGION) {
		target = s.region;
		ok = target.valid();
		if (ok && s.corner_mode == CORNER_CUSTOM && s.corner_radius > 0.0) {
			const float limit = static_cast<float>((std::min)(target.cx, target.cy)) * 0.5f;
			radii = pc::CornerRadii::uniform((std::min)(static_cast<float>(s.corner_radius), limit));
		}
	} else if (s.follow || !ctx->frozen) {
		/* 視窗模式：先確保手上的 HWND 還有效，否則每隔一秒重找一次 */
		if (!ctx->window || !IsWindow(ctx->window)) {
			ctx->window = nullptr;
			ctx->window_search_timer += seconds;
			if (ctx->window_search_timer >= kWindowSearchInterval) {
				ctx->window_search_timer = 0.0f;
				ctx->window = pc::find_window_by_setting(s.window, s.priority, false);
			}
		}

		if (ctx->window && !pc::window_is_minimized(ctx->window) && IsWindowVisible(ctx->window)) {
			pc::Rect frame;
			if (pc::window_frame_rect(ctx->window, &frame)) {
				pc::Rect region = s.use_subrect ? apply_subrect(frame, s) : frame;
				region = region.inset(s.inset_l, s.inset_t, s.inset_r, s.inset_b);

				if (region.valid()) {
					target = region;
					ok = true;

					const float radius = corner_radius_for(s, ctx->window);
					radii = pc::radii_for_region(target, frame, radius);
				}
			}
		}
	} else {
		/* 不跟隨：沿用第一次算出來的結果 */
		target = ctx->frozen_target;
		radii = ctx->frozen_radii;
		ok = target.valid();
	}

	if (!ok) {
		ctx->target_valid = false;
		return;
	}

	/* --- 決定要用哪一台螢幕的擷取 --- */
	pc::MonitorInfo monitor;
	bool have_monitor = false;

	if (!s.monitor_id.empty() && pc::monitor_by_id(s.monitor_id, &monitor))
		have_monitor = monitor.bounds.intersected(target).valid();

	if (!have_monitor)
		have_monitor = pc::monitor_from_rect(target, &monitor);

	if (!have_monitor) {
		ctx->target_valid = false;
		return;
	}

	/* 視窗橫跨兩台螢幕時只擷取得到主要那一台，另一半會是空的 */
	target = target.intersected(monitor.bounds);
	if (!target.valid()) {
		ctx->target_valid = false;
		return;
	}

	pc::MonitorCaptureKey key;
	key.monitor_id = monitor.id;
	key.method = s.method;
	key.capture_cursor = s.capture_cursor;
	key.force_sdr = s.force_sdr;

	if (!ctx->child) {
		attach_child(ctx, key, monitor.bounds);
		ctx->pending_monitor_id.clear();
		ctx->monitor_switch_timer = 0.0f;
	} else if (!(ctx->child_key == key)) {
		/* 只有螢幕本身變了才需要去抖；其他設定（游標、方式）是使用者手動改的，
		 * 立刻套用就好。 */
		if (ctx->child_key.monitor_id != key.monitor_id) {
			if (ctx->pending_monitor_id != key.monitor_id) {
				ctx->pending_monitor_id = key.monitor_id;
				ctx->monitor_switch_timer = 0.0f;
			}
			ctx->monitor_switch_timer += seconds;
			if (ctx->monitor_switch_timer >= kMonitorSwitchDelay) {
				attach_child(ctx, key, monitor.bounds);
				ctx->pending_monitor_id.clear();
				ctx->monitor_switch_timer = 0.0f;
			}
		} else {
			attach_child(ctx, key, monitor.bounds);
		}
	}

	if (!ctx->child) {
		ctx->target_valid = false;
		return;
	}

	/* 擷取還沒切過去之前，維持用舊螢幕的座標系裁切 */
	target = target.intersected(ctx->child_monitor_bounds);
	if (!target.valid()) {
		ctx->target_valid = false;
		return;
	}

	ctx->target = target;
	ctx->radii = radii;
	ctx->target_valid = true;

	if (s.mode == MODE_WINDOW && !s.follow && !ctx->frozen) {
		ctx->frozen = true;
		ctx->frozen_target = target;
		ctx->frozen_radii = radii;
	}
}

enum gs_color_space pc_get_color_space(void *data, size_t count, const enum gs_color_space *preferred_spaces)
{
	auto *ctx = static_cast<PickCapture *>(data);

	enum gs_color_space capture_space = GS_CS_SRGB;
	if (ctx->child) {
		static const enum gs_color_space child_preferred[] = {GS_CS_SRGB, GS_CS_SRGB_16F, GS_CS_709_EXTENDED};
		capture_space = obs_source_get_color_space(ctx->child, OBS_COUNTOF(child_preferred), child_preferred);
	}

	enum gs_color_space space = capture_space;
	for (size_t i = 0; i < count; ++i) {
		space = preferred_spaces[i];
		if (space == capture_space)
			break;
	}

	return space;
}

/* 縮放取樣方式對應到 effect 裡的技術名稱 */
const char *scale_technique(int scale_mode)
{
	switch (scale_mode) {
	case SCALE_BICUBIC:
		return "DrawBicubic";
	case SCALE_BILINEAR:
		return "Draw";
	case SCALE_POINT:
		return "DrawPoint";
	default:
		return "DrawSharp";
	}
}

/* 把已裁切好的紋理畫出來：依設定的方式取樣縮放，必要時套圓角遮罩。
 *
 * 這裡是 1:1 畫出 cx*cy 的 sprite，實際的縮放來自場景項目的變形矩陣，
 * 所以取樣（＝畫質）就發生在我們自己的 shader 裡。使用者若另外設了場景項目
 * 的「縮放濾鏡」，OBS 會改成先把我們 1:1 畫進中繼紋理再自己縮放，那時這裡的
 * 設定不生效 —— 各技術在 1:1 下都會退化成原值，不會疊加副作用。 */
void draw_result(PickCapture *ctx, gs_texture_t *texture, uint32_t cx, uint32_t cy)
{
	const bool linear_srgb = gs_get_linear_srgb();
	const bool previous = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(linear_srgb);

	float aa = 1.0f;
	int scale_mode = SCALE_SHARP;
	{
		std::lock_guard<std::mutex> lock(ctx->settings_mutex);
		aa = static_cast<float>(ctx->settings.corner_aa);
		scale_mode = ctx->settings.scale_mode;
	}

	if (ctx->effect && ctx->param_image) {
		/* 綁 sRGB view 時硬體取樣就已經解碼成 linear，shader 不可以再解一次，
		 * 否則等於套了兩次 gamma，畫面會整個變暗。 */
		if (linear_srgb)
			gs_effect_set_texture_srgb(ctx->param_image, texture);
		else
			gs_effect_set_texture(ctx->param_image, texture);

		struct vec2 size;
		vec2_set(&size, static_cast<float>(cx), static_cast<float>(cy));
		gs_effect_set_vec2(ctx->param_size, &size);

		struct vec4 radii;
		vec4_set(&radii, ctx->radii.tl, ctx->radii.tr, ctx->radii.br, ctx->radii.bl);
		gs_effect_set_vec4(ctx->param_radii, &radii);

		gs_effect_set_float(ctx->param_aa, aa > 0.0f ? aa : 1.0f);

		const char *tech = scale_technique(scale_mode);
		while (gs_effect_loop(ctx->effect, tech))
			gs_draw_sprite(texture, 0, cx, cy);
	} else {
		/* effect 載入失敗時的退路：沒有圓角也沒有取樣選擇，但至少畫得出來 */
		gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
		gs_eparam_t *image = gs_effect_get_param_by_name(effect, "image");

		if (linear_srgb)
			gs_effect_set_texture_srgb(image, texture);
		else
			gs_effect_set_texture(image, texture);

		while (gs_effect_loop(effect, "Draw"))
			gs_draw_sprite(texture, 0, cx, cy);
	}

	gs_enable_framebuffer_srgb(previous);
}

void draw_black(uint32_t cx, uint32_t cy)
{
	gs_effect_t *solid = obs_get_base_effect(OBS_EFFECT_SOLID);
	gs_eparam_t *color = gs_effect_get_param_by_name(solid, "color");

	struct vec4 black;
	vec4_set(&black, 0.0f, 0.0f, 0.0f, 1.0f);
	gs_effect_set_vec4(color, &black);

	while (gs_effect_loop(solid, "Solid"))
		gs_draw_sprite(nullptr, 0, cx, cy);
}

void pc_render(void *data, gs_effect_t *)
{
	auto *ctx = static_cast<PickCapture *>(data);

	if (!ctx->target_valid || !ctx->child) {
		/* 視窗不見了 / 最小化：依設定決定怎麼呈現 */
		int on_missing;
		{
			std::lock_guard<std::mutex> lock(ctx->settings_mutex);
			on_missing = ctx->settings.on_missing;
		}

		if (ctx->last_width == 0 || ctx->last_height == 0)
			return;

		if (on_missing == MISSING_BLACK) {
			draw_black(ctx->last_width, ctx->last_height);
		} else if (on_missing == MISSING_LAST_FRAME && ctx->have_frame && ctx->texrender) {
			gs_texture_t *texture = gs_texrender_get_texture(ctx->texrender);
			if (texture)
				draw_result(ctx, texture, ctx->last_width, ctx->last_height);
		}
		/* MISSING_TRANSPARENT：什麼都不畫 */
		return;
	}

	const uint32_t cx = static_cast<uint32_t>(ctx->target.cx);
	const uint32_t cy = static_cast<uint32_t>(ctx->target.cy);

	static const enum gs_color_space preferred[] = {GS_CS_SRGB, GS_CS_SRGB_16F, GS_CS_709_EXTENDED};
	const enum gs_color_space space =
		obs_source_get_color_space(ctx->child, OBS_COUNTOF(preferred), preferred);
	const gs_color_format format = (space == GS_CS_SRGB) ? GS_RGBA : GS_RGBA16F;

	if (!ctx->texrender || ctx->texrender_format != format) {
		if (ctx->texrender)
			gs_texrender_destroy(ctx->texrender);
		ctx->texrender = gs_texrender_create(format, GS_ZS_NONE);
		ctx->texrender_format = format;
		ctx->have_frame = false;
	}

	if (!ctx->texrender)
		return;

	/* 區域在該螢幕紋理中的座標 */
	const float rx = static_cast<float>(ctx->target.x - ctx->child_monitor_bounds.x);
	const float ry = static_cast<float>(ctx->target.y - ctx->child_monitor_bounds.y);

	gs_texrender_reset(ctx->texrender);

	if (gs_texrender_begin_with_color_space(ctx->texrender, cx, cy, space)) {
		struct vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);

		/* 用平移過的正交投影直接把「螢幕上那一塊」畫進 cx*cy 的 render target，
		 * 超出的部分自然被裁掉，不需要額外的全螢幕中繼紋理。 */
		gs_ortho(rx, rx + static_cast<float>(cx), ry, ry + static_cast<float>(cy), -100.0f, 100.0f);

		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);

		obs_source_video_render(ctx->child);

		gs_blend_state_pop();
		gs_texrender_end(ctx->texrender);

		ctx->have_frame = true;
		ctx->last_width = cx;
		ctx->last_height = cy;

		/* 第一幀成功時記一次，方便排查「畫面全黑」到底卡在哪一段 */
		if (!ctx->logged_first_frame) {
			ctx->logged_first_frame = true;
			PC_INFO(LT_("PickCapture.Log.FirstFrame"),
				ctx->target.x, ctx->target.y, cx, cy, rx, ry, ctx->radii.tl, ctx->radii.tr,
				ctx->radii.br, ctx->radii.bl);
		}
	}

	gs_texture_t *texture = gs_texrender_get_texture(ctx->texrender);
	if (texture)
		draw_result(ctx, texture, cx, cy);
}

/* ------------------------------------------------------------------------- */
/* 選取覆蓋層                                                                  */
/* ------------------------------------------------------------------------- */

/* 把 picker 的結果寫回來源設定。回傳 true 表示有變更。 */
bool apply_pick_result(obs_source_t *source, const pc::PickResult &result)
{
	if (result.kind == pc::PickKind::Cancelled || !result.region.valid())
		return false;

	obs_data_t *settings = obs_source_get_settings(source);
	if (!settings)
		return false;

	obs_data_set_string(settings, S_MONITOR_ID, result.monitor_id.c_str());

	switch (result.kind) {
	case pc::PickKind::Region:
		obs_data_set_int(settings, S_MODE, MODE_REGION);
		obs_data_set_int(settings, S_X, result.region.x);
		obs_data_set_int(settings, S_Y, result.region.y);
		obs_data_set_int(settings, S_W, result.region.cx);
		obs_data_set_int(settings, S_H, result.region.cy);
		obs_data_set_bool(settings, S_USE_SUBRECT, false);
		break;

	case pc::PickKind::Window:
		obs_data_set_int(settings, S_MODE, MODE_WINDOW);
		obs_data_set_string(settings, S_WINDOW, result.window_setting.c_str());
		obs_data_set_bool(settings, S_USE_SUBRECT, false);
		/* 也把當下的矩形記下來，切回區域模式時才有合理的預設值 */
		obs_data_set_int(settings, S_X, result.region.x);
		obs_data_set_int(settings, S_Y, result.region.y);
		obs_data_set_int(settings, S_W, result.region.cx);
		obs_data_set_int(settings, S_H, result.region.cy);
		break;

	case pc::PickKind::WindowSubRect:
		obs_data_set_int(settings, S_MODE, MODE_WINDOW);
		obs_data_set_string(settings, S_WINDOW, result.window_setting.c_str());
		obs_data_set_bool(settings, S_USE_SUBRECT, true);
		obs_data_set_int(settings, S_SUB_X, result.sub_rect.x);
		obs_data_set_int(settings, S_SUB_Y, result.sub_rect.y);
		obs_data_set_int(settings, S_SUB_W, result.sub_rect.cx);
		obs_data_set_int(settings, S_SUB_H, result.sub_rect.cy);
		obs_data_set_int(settings, S_SUB_BASE_W, result.window_frame.cx);
		obs_data_set_int(settings, S_SUB_BASE_H, result.window_frame.cy);
		break;

	default:
		break;
	}

	obs_source_update(source, settings);
	obs_data_release(settings);
	return true;
}

pc::PickOptions pick_options_for(PickCapture *ctx)
{
	pc::PickOptions options;
	{
		std::lock_guard<std::mutex> lock(ctx->settings_mutex);
		if (ctx->settings.mode == MODE_REGION)
			options.initial = ctx->settings.region;
	}
	return options;
}

bool pc_pick_clicked(obs_properties_t *, obs_property_t *, void *data)
{
	auto *ctx = static_cast<PickCapture *>(data);
	if (!ctx || !ctx->source)
		return false;

	/* 這個回呼在 OBS 的 UI 執行緒上，run_picker 是刻意阻塞的（modal 行為）。
	 * run_picker 內部會另開執行緒跑訊息迴圈，呼叫端持續抽訊息，所以不會假死。 */
	const pc::PickResult result = pc::run_picker(pick_options_for(ctx));

	/* 回傳 true 讓屬性頁依新的設定重新整理欄位 */
	return apply_pick_result(ctx->source, result);
}

void pc_repick_hotkey(void *data, obs_hotkey_id, obs_hotkey_t *, bool pressed)
{
	if (!pressed)
		return;

	auto *ctx = static_cast<PickCapture *>(data);
	if (!ctx || !ctx->source)
		return;

	/* 熱鍵回呼跑在 OBS 的熱鍵執行緒上，阻塞它會卡住其他所有熱鍵，
	 * 所以另開一條執行緒，並抓一份強參考避免中途來源被刪掉。 */
	obs_source_t *ref = obs_source_get_ref(ctx->source);
	if (!ref)
		return;

	std::thread([ctx, ref]() {
		const pc::PickResult result = pc::run_picker(pick_options_for(ctx));
		apply_pick_result(ref, result);
		obs_source_release(ref);
	}).detach();
}

/* ------------------------------------------------------------------------- */
/* 屬性                                                                        */
/* ------------------------------------------------------------------------- */

void update_visibility(obs_properties_t *props, obs_data_t *settings)
{
	const int mode = static_cast<int>(obs_data_get_int(settings, S_MODE));
	const bool region_mode = mode == MODE_REGION;
	const bool window_mode = mode == MODE_WINDOW;
	const bool use_subrect = window_mode && obs_data_get_bool(settings, S_USE_SUBRECT);
	const bool custom_corner = obs_data_get_int(settings, S_CORNER_MODE) == CORNER_CUSTOM;
	const bool any_corner = obs_data_get_int(settings, S_CORNER_MODE) != CORNER_OFF;

	auto show = [props](const char *name, bool visible) {
		obs_property_t *prop = obs_properties_get(props, name);
		if (prop)
			obs_property_set_visible(prop, visible);
	};

	show(S_MONITOR_ID, region_mode);
	show(S_X, region_mode);
	show(S_Y, region_mode);
	show(S_W, region_mode);
	show(S_H, region_mode);

	show(S_WINDOW, window_mode);
	show(S_PRIORITY, window_mode);
	show(S_FOLLOW, window_mode);
	show(S_USE_SUBRECT, window_mode);
	show(S_SUB_X, use_subrect);
	show(S_SUB_Y, use_subrect);
	show(S_SUB_W, use_subrect);
	show(S_SUB_H, use_subrect);
	show(S_SUB_ANCHOR, use_subrect);
	show(S_INSET_L, window_mode);
	show(S_INSET_T, window_mode);
	show(S_INSET_R, window_mode);
	show(S_INSET_B, window_mode);
	show(S_ON_MISSING, window_mode);

	show(S_CORNER_RADIUS, custom_corner);
	show(S_CORNER_AA, any_corner);
}

bool pc_mode_changed(obs_properties_t *props, obs_property_t *prop, obs_data_t *settings)
{
	update_visibility(props, settings);

	/* 讓已經存檔但目前不在清單中的視窗仍然顯示得出來（沿用 OBS 自己的做法） */
	obs_property_t *window_prop = obs_properties_get(props, S_WINDOW);
	if (window_prop && prop == window_prop)
		ms_check_window_property_setting(props, window_prop, settings, S_WINDOW, 0);

	return true;
}

obs_properties_t *pc_properties(void *data)
{
	auto *ctx = static_cast<PickCapture *>(data);

	obs_properties_t *props = obs_properties_create();
	obs_property_t *prop = nullptr;

	/* data 為 nullptr 代表這是「加入來源」對話方塊在問來源型別的屬性，
	 * 那時候還沒有實體可以輪詢。 */
	if (ctx) {
		auto *guard = new PropsGuard{obs_source_get_weak_source(ctx->source), ctx};
		ctx->props_open.fetch_add(1);
		obs_properties_set_param(props, guard, props_guard_destroy);
	}

	prop = obs_properties_add_list(props, S_MODE, T_("PickCapture.Mode"), OBS_COMBO_TYPE_LIST,
				       OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(prop, T_("PickCapture.Mode.Region"), MODE_REGION);
	obs_property_list_add_int(prop, T_("PickCapture.Mode.Window"), MODE_WINDOW);
	obs_property_set_modified_callback(prop, pc_mode_changed);

	/* add_button2 才能明確帶入 priv；舊的 add_button 在 OBS 32 已標記為 deprecated。 */
	obs_properties_add_button2(props, P_PICK_BUTTON, T_("PickCapture.Pick"), pc_pick_clicked, data);

	/* --- 區域模式 --- */
	prop = obs_properties_add_list(props, S_MONITOR_ID, T_("PickCapture.Monitor"), OBS_COMBO_TYPE_LIST,
				       OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(prop, T_("PickCapture.Monitor.Auto"), "");
	for (const auto &item : pc::obs_monitor_id_list())
		obs_property_list_add_string(prop, item.first.c_str(), item.second.c_str());

	obs_properties_add_int(props, S_X, T_("PickCapture.X"), -32768, 32767, 1);
	obs_properties_add_int(props, S_Y, T_("PickCapture.Y"), -32768, 32767, 1);
	obs_properties_add_int(props, S_W, T_("PickCapture.Width"), 1, 32767, 1);
	obs_properties_add_int(props, S_H, T_("PickCapture.Height"), 1, 32767, 1);

	/* --- 視窗模式 --- */
	prop = obs_properties_add_list(props, S_WINDOW, T_("PickCapture.Window"), OBS_COMBO_TYPE_LIST,
				       OBS_COMBO_FORMAT_STRING);
	pc::fill_window_property_list(reinterpret_cast<obs_property *>(prop), false);
	obs_property_set_modified_callback(prop, pc_mode_changed);
	obs_property_t *window_prop = prop;

	prop = obs_properties_add_list(props, S_PRIORITY, T_("PickCapture.Priority"), OBS_COMBO_TYPE_LIST,
				       OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(prop, T_("PickCapture.Priority.Title"), WINDOW_PRIORITY_TITLE);
	obs_property_list_add_int(prop, T_("PickCapture.Priority.Class"), WINDOW_PRIORITY_CLASS);
	obs_property_list_add_int(prop, T_("PickCapture.Priority.Exe"), WINDOW_PRIORITY_EXE);

	obs_properties_add_bool(props, S_FOLLOW, T_("PickCapture.Follow"));

	prop = obs_properties_add_bool(props, S_USE_SUBRECT, T_("PickCapture.UseSubRect"));
	obs_property_set_modified_callback(prop, pc_mode_changed);

	obs_properties_add_int(props, S_SUB_X, T_("PickCapture.SubX"), -32768, 32767, 1);
	obs_properties_add_int(props, S_SUB_Y, T_("PickCapture.SubY"), -32768, 32767, 1);
	obs_properties_add_int(props, S_SUB_W, T_("PickCapture.SubWidth"), 1, 32767, 1);
	obs_properties_add_int(props, S_SUB_H, T_("PickCapture.SubHeight"), 1, 32767, 1);

	prop = obs_properties_add_list(props, S_SUB_ANCHOR, T_("PickCapture.SubAnchor"), OBS_COMBO_TYPE_LIST,
				       OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(prop, T_("PickCapture.SubAnchor.TopLeft"), ANCHOR_TOP_LEFT);
	obs_property_list_add_int(prop, T_("PickCapture.SubAnchor.Proportional"), ANCHOR_PROPORTIONAL);

	obs_properties_add_int(props, S_INSET_L, T_("PickCapture.InsetLeft"), -512, 512, 1);
	obs_properties_add_int(props, S_INSET_T, T_("PickCapture.InsetTop"), -512, 512, 1);
	obs_properties_add_int(props, S_INSET_R, T_("PickCapture.InsetRight"), -512, 512, 1);
	obs_properties_add_int(props, S_INSET_B, T_("PickCapture.InsetBottom"), -512, 512, 1);

	prop = obs_properties_add_list(props, S_ON_MISSING, T_("PickCapture.OnMissing"), OBS_COMBO_TYPE_LIST,
				       OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(prop, T_("PickCapture.OnMissing.LastFrame"), MISSING_LAST_FRAME);
	obs_property_list_add_int(prop, T_("PickCapture.OnMissing.Transparent"), MISSING_TRANSPARENT);
	obs_property_list_add_int(prop, T_("PickCapture.OnMissing.Black"), MISSING_BLACK);

	/* --- 圓角 --- */
	prop = obs_properties_add_list(props, S_CORNER_MODE, T_("PickCapture.Corners"), OBS_COMBO_TYPE_LIST,
				       OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(prop, T_("PickCapture.Corners.Off"), CORNER_OFF);
	obs_property_list_add_int(prop, T_("PickCapture.Corners.Auto"), CORNER_AUTO);
	obs_property_list_add_int(prop, T_("PickCapture.Corners.Custom"), CORNER_CUSTOM);
	obs_property_set_modified_callback(prop, pc_mode_changed);
	obs_property_set_long_description(prop, T_("PickCapture.Corners.Tip"));

	obs_properties_add_float_slider(props, S_CORNER_RADIUS, T_("PickCapture.CornerRadius"), 0.0, 64.0, 0.5);
	obs_properties_add_float_slider(props, S_CORNER_AA, T_("PickCapture.CornerAA"), 0.5, 4.0, 0.1);

	/* --- 擷取設定 --- */
	prop = obs_properties_add_list(props, S_SCALE_MODE, T_("PickCapture.ScaleMode"), OBS_COMBO_TYPE_LIST,
				       OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(prop, T_("PickCapture.ScaleMode.Sharp"), SCALE_SHARP);
	obs_property_list_add_int(prop, T_("PickCapture.ScaleMode.Bicubic"), SCALE_BICUBIC);
	obs_property_list_add_int(prop, T_("PickCapture.ScaleMode.Bilinear"), SCALE_BILINEAR);
	obs_property_list_add_int(prop, T_("PickCapture.ScaleMode.Point"), SCALE_POINT);
	obs_property_set_long_description(prop, T_("PickCapture.ScaleMode.Tip"));

	obs_properties_add_bool(props, S_CAPTURE_CURSOR, T_("PickCapture.CaptureCursor"));

	prop = obs_properties_add_list(props, S_METHOD, T_("PickCapture.Method"), OBS_COMBO_TYPE_LIST,
				       OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(prop, T_("PickCapture.Method.Auto"), 0);
	obs_property_list_add_int(prop, T_("PickCapture.Method.DXGI"), 1);
	obs_property_list_add_int(prop, T_("PickCapture.Method.WGC"), 2);

	obs_properties_add_bool(props, S_FORCE_SDR, T_("PickCapture.ForceSdr"));

	obs_data_t *settings = ctx ? obs_source_get_settings(ctx->source) : nullptr;
	if (settings) {
		/* 清單會隨著應用開關而變動（屬性視窗開著時還會自動重建），所以已經
		 * 選好、但目前不在清單裡的視窗要補回去，否則選取結果會被洗掉。 */
		ms_check_window_property_setting(props, window_prop, settings, S_WINDOW, 0);
		update_visibility(props, settings);
		obs_data_release(settings);
	}

	return props;
}

obs_source_info make_info()
{
	obs_source_info info = {};
	info.id = kSourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB;
	info.icon_type = OBS_ICON_TYPE_DESKTOP_CAPTURE;
	info.get_name = pc_get_name;
	info.create = pc_create;
	info.destroy = pc_destroy;
	info.update = pc_update;
	info.get_defaults = pc_defaults;
	info.get_properties = pc_properties;
	info.get_width = pc_get_width;
	info.get_height = pc_get_height;
	info.video_tick = pc_tick;
	info.video_render = pc_render;
	info.video_get_color_space = pc_get_color_space;
	info.enum_active_sources = pc_enum_active_sources;
	return info;
}

} // namespace

namespace pc {

void register_pick_capture_source()
{
	static obs_source_info info = make_info();
	obs_register_source(&info);
}

bool is_pick_capture_source(obs_source_t *source)
{
	const char *id = obs_source_get_unversioned_id(source);
	return id && std::strcmp(id, kSourceId) == 0;
}

std::vector<WindowChoice> window_choices(obs_source_t *source)
{
	std::vector<WindowChoice> choices;

	obs_data_t *settings = obs_source_get_settings(source);
	if (!settings)
		return choices;

	/* 借一份暫時的屬性清單來裝，列舉與顯示格式才會跟屬性頁完全一致 */
	obs_properties_t *props = obs_properties_create();
	obs_property_t *list =
		obs_properties_add_list(props, S_WINDOW, "", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	fill_window_property_list(list, false);

	const bool window_mode = obs_data_get_int(settings, S_MODE) == MODE_WINDOW;
	const std::string current = window_mode ? obs_data_get_string(settings, S_WINDOW) : "";

	if (window_mode)
		ms_check_window_property_setting(props, list, settings, S_WINDOW, 0);

	const size_t count = obs_property_list_item_count(list);
	for (size_t i = 0; i < count; ++i) {
		const char *name = obs_property_list_item_name(list, i);
		const char *value = obs_property_list_item_string(list, i);

		WindowChoice choice;
		choice.name = name ? name : "";
		choice.value = value ? value : "";
		choice.current = !current.empty() && choice.value == current;
		choice.available = !obs_property_list_item_disabled(list, i);
		choices.push_back(std::move(choice));
	}

	obs_properties_destroy(props);
	obs_data_release(settings);
	return choices;
}

bool select_window(obs_source_t *source, const std::string &window)
{
	if (window.empty())
		return false;

	obs_data_t *settings = obs_source_get_settings(source);
	if (!settings)
		return false;

	const bool unchanged = obs_data_get_int(settings, S_MODE) == MODE_WINDOW &&
			       window == obs_data_get_string(settings, S_WINDOW);
	obs_data_release(settings);
	if (unchanged)
		return false;

	obs_data_t *changes = obs_data_create();
	obs_data_set_int(changes, S_MODE, MODE_WINDOW);
	obs_data_set_string(changes, S_WINDOW, window.c_str());
	/* 子區域是相對於舊視窗框的，換了視窗就沒有意義 */
	obs_data_set_bool(changes, S_USE_SUBRECT, false);
	/* 新視窗不一定在原本那台螢幕上，改回自動判斷 */
	obs_data_set_string(changes, S_MONITOR_ID, "");
	obs_source_update(source, changes);
	obs_data_release(changes);
	return true;
}

} // namespace pc
