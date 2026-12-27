#include "picker/picker-paint.hpp"

/* GDI+ 的標頭內部用了 min/max，而我們在整個專案定義了 NOMINMAX，
 * 所以要先把 std 版本引進來給它用。 */
#include <algorithm>
using std::max;
using std::min;

#include <objidl.h>
// clang-format off
#include <gdiplus.h>
// clang-format on

#include <cstdio>

#include "plugin-support.hpp"

namespace pc {

namespace {

ULONG_PTR g_gdiplus_token = 0;

/* 未選取區域的變暗程度（0~255） */
constexpr BYTE kDimAlpha = 115;

/* 放大鏡 */
constexpr int32_t kMagnifierSize = 148;
constexpr int32_t kMagnifierZoom = 8;
constexpr int32_t kMagnifierMargin = 24;

constexpr Gdiplus::ARGB kAccent = 0xFF3AA0FF;  /* 選取框 */
constexpr Gdiplus::ARGB kHover = 0xFF62D26F;   /* 視窗高亮 */
constexpr Gdiplus::ARGB kSubRect = 0xFFFFC24B; /* 子區域模式 */

std::wstring utf8_to_wide(const char *text)
{
	if (!text || !*text)
		return {};

	const int needed = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
	if (needed <= 1)
		return {};

	std::wstring out(static_cast<size_t>(needed - 1), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, text, -1, out.data(), needed);
	return out;
}

void add_rounded_rect(Gdiplus::GraphicsPath &path, const Gdiplus::RectF &rect, const CornerRadii &radii)
{
	const Gdiplus::REAL l = rect.X;
	const Gdiplus::REAL t = rect.Y;
	const Gdiplus::REAL r = rect.X + rect.Width;
	const Gdiplus::REAL b = rect.Y + rect.Height;

	const Gdiplus::REAL tl = radii.tl;
	const Gdiplus::REAL tr = radii.tr;
	const Gdiplus::REAL br = radii.br;
	const Gdiplus::REAL bl = radii.bl;

	path.StartFigure();

	if (tl > 0.0f)
		path.AddArc(l, t, tl * 2, tl * 2, 180.0f, 90.0f);
	path.AddLine(l + tl, t, r - tr, t);

	if (tr > 0.0f)
		path.AddArc(r - tr * 2, t, tr * 2, tr * 2, 270.0f, 90.0f);
	path.AddLine(r, t + tr, r, b - br);

	if (br > 0.0f)
		path.AddArc(r - br * 2, b - br * 2, br * 2, br * 2, 0.0f, 90.0f);
	path.AddLine(r - br, b, l + bl, b);

	if (bl > 0.0f)
		path.AddArc(l, b - bl * 2, bl * 2, bl * 2, 90.0f, 90.0f);
	path.AddLine(l, b - bl, l, t + tl);

	path.CloseFigure();
}

/* 半透明圓角底板 + 文字，回傳實際佔用的矩形 */
Gdiplus::RectF draw_panel(Gdiplus::Graphics &g, const Gdiplus::Font &font, const std::wstring &text, Gdiplus::REAL x,
			  Gdiplus::REAL y, bool center_on_x)
{
	Gdiplus::RectF measured;
	g.MeasureString(text.c_str(), -1, &font, Gdiplus::PointF(0.0f, 0.0f), &measured);

	const Gdiplus::REAL pad_x = 10.0f;
	const Gdiplus::REAL pad_y = 6.0f;
	const Gdiplus::REAL w = measured.Width + pad_x * 2;
	const Gdiplus::REAL h = measured.Height + pad_y * 2;

	Gdiplus::RectF box(center_on_x ? x - w / 2 : x, y, w, h);

	Gdiplus::GraphicsPath path;
	add_rounded_rect(path, box, CornerRadii::uniform(6.0f));

	Gdiplus::SolidBrush back{Gdiplus::Color(0xE0141414)};
	g.FillPath(&back, &path);

	Gdiplus::SolidBrush fore{Gdiplus::Color(0xFFF0F0F0)};
	g.DrawString(text.c_str(), -1, &font, Gdiplus::PointF(box.X + pad_x, box.Y + pad_y), &fore);

	return box;
}

} // namespace

Rect handle_rect(const Rect &selection, int index)
{
	const int32_t h = kHandleSize;
	const int32_t half = h / 2;

	const int32_t cx = selection.x + selection.cx / 2 - half;
	const int32_t cy = selection.y + selection.cy / 2 - half;
	const int32_t l = selection.x - half;
	const int32_t t = selection.y - half;
	const int32_t r = selection.right() - half;
	const int32_t b = selection.bottom() - half;

	switch (index) {
	case 0:
		return Rect{l, t, h, h};
	case 1:
		return Rect{cx, t, h, h};
	case 2:
		return Rect{r, t, h, h};
	case 3:
		return Rect{r, cy, h, h};
	case 4:
		return Rect{r, b, h, h};
	case 5:
		return Rect{cx, b, h, h};
	case 6:
		return Rect{l, b, h, h};
	case 7:
		return Rect{l, cy, h, h};
	default:
		return Rect{};
	}
}

bool picker_paint_startup()
{
	if (g_gdiplus_token != 0)
		return true;

	Gdiplus::GdiplusStartupInput input;
	const Gdiplus::Status status = Gdiplus::GdiplusStartup(&g_gdiplus_token, &input, nullptr);
	if (status != Gdiplus::Ok) {
		PC_ERROR(LT_("PickCapture.Log.GdiplusFailed"), static_cast<int>(status));
		g_gdiplus_token = 0;
		return false;
	}
	return true;
}

void picker_paint_shutdown()
{
	if (g_gdiplus_token != 0) {
		Gdiplus::GdiplusShutdown(g_gdiplus_token);
		g_gdiplus_token = 0;
	}
}

PickerCanvas::~PickerCanvas()
{
	release();
}

void PickerCanvas::release()
{
	auto drop = [](HDC &dc, HBITMAP &bmp, HBITMAP &old) {
		if (dc) {
			if (old)
				SelectObject(dc, old);
			DeleteDC(dc);
		}
		if (bmp)
			DeleteObject(bmp);
		dc = nullptr;
		bmp = nullptr;
		old = nullptr;
	};

	drop(screen_dc_, screen_bmp_, screen_old_);
	drop(dim_dc_, dim_bmp_, dim_old_);
	drop(back_dc_, back_bmp_, back_old_);
}

bool PickerCanvas::capture_screen()
{
	HDC desktop = GetDC(nullptr);
	if (!desktop)
		return false;

	bool ok = false;

	if (!screen_dc_) {
		screen_dc_ = CreateCompatibleDC(desktop);
		screen_bmp_ = CreateCompatibleBitmap(desktop, bounds_.cx, bounds_.cy);
		if (screen_dc_ && screen_bmp_)
			screen_old_ = static_cast<HBITMAP>(SelectObject(screen_dc_, screen_bmp_));
	}

	if (screen_dc_ && screen_bmp_) {
		/* CAPTUREBLT 才抓得到分層視窗（例如某些工具列與輸入法候選窗） */
		ok = BitBlt(screen_dc_, 0, 0, bounds_.cx, bounds_.cy, desktop, bounds_.x, bounds_.y,
			    SRCCOPY | CAPTUREBLT) != FALSE;
	}

	ReleaseDC(nullptr, desktop);
	return ok;
}

bool PickerCanvas::build_dimmed()
{
	if (!screen_dc_)
		return false;

	if (!dim_dc_) {
		dim_dc_ = CreateCompatibleDC(screen_dc_);
		dim_bmp_ = CreateCompatibleBitmap(screen_dc_, bounds_.cx, bounds_.cy);
		if (!dim_dc_ || !dim_bmp_)
			return false;
		dim_old_ = static_cast<HBITMAP>(SelectObject(dim_dc_, dim_bmp_));
	}

	BitBlt(dim_dc_, 0, 0, bounds_.cx, bounds_.cy, screen_dc_, 0, 0, SRCCOPY);

	/* 用一張 1x1 的黑點拉伸做半透明疊加，比逐像素運算快得多 */
	HDC black_dc = CreateCompatibleDC(dim_dc_);
	if (!black_dc)
		return false;

	HBITMAP black_bmp = CreateCompatibleBitmap(dim_dc_, 1, 1);
	if (!black_bmp) {
		DeleteDC(black_dc);
		return false;
	}

	HBITMAP black_old = static_cast<HBITMAP>(SelectObject(black_dc, black_bmp));
	const RECT one = {0, 0, 1, 1};
	FillRect(black_dc, &one, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));

	BLENDFUNCTION blend = {};
	blend.BlendOp = AC_SRC_OVER;
	blend.SourceConstantAlpha = kDimAlpha;
	blend.AlphaFormat = 0;

	AlphaBlend(dim_dc_, 0, 0, bounds_.cx, bounds_.cy, black_dc, 0, 0, 1, 1, blend);

	SelectObject(black_dc, black_old);
	DeleteObject(black_bmp);
	DeleteDC(black_dc);
	return true;
}

bool PickerCanvas::init(const Rect &virtual_rect)
{
	release();
	bounds_ = virtual_rect;

	if (!bounds_.valid())
		return false;

	if (!capture_screen()) {
		PC_ERROR("%s", LT_("PickCapture.Log.ScreenshotFailed"));
		return false;
	}

	if (!build_dimmed())
		return false;

	back_dc_ = CreateCompatibleDC(screen_dc_);
	back_bmp_ = CreateCompatibleBitmap(screen_dc_, bounds_.cx, bounds_.cy);
	if (!back_dc_ || !back_bmp_)
		return false;

	back_old_ = static_cast<HBITMAP>(SelectObject(back_dc_, back_bmp_));
	return true;
}

bool PickerCanvas::recapture()
{
	return capture_screen() && build_dimmed();
}

void PickerCanvas::paint(HDC target, const PickerViewState &state)
{
	if (!back_dc_ || !dim_dc_ || !screen_dc_)
		return;

	const int32_t w = bounds_.cx;
	const int32_t h = bounds_.cy;

	/* 1) 變暗的底圖 */
	BitBlt(back_dc_, 0, 0, w, h, dim_dc_, 0, 0, SRCCOPY);

	/* 客戶端座標 = 桌面座標 - 虛擬桌面原點 */
	const auto to_client = [this](const Rect &r) {
		return Rect{r.x - bounds_.x, r.y - bounds_.y, r.cx, r.cy};
	};

	/* 2) 選取區域還原成原本的亮度 */
	const bool show_selection = state.has_selection && state.selection.valid();
	if (show_selection) {
		const Rect sel = to_client(state.selection);
		BitBlt(back_dc_, sel.x, sel.y, sel.cx, sel.cy, screen_dc_, sel.x, sel.y, SRCCOPY);
	}

	{
		Gdiplus::Graphics g(back_dc_);
		g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
		g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

		const Gdiplus::FontFamily family(L"Segoe UI");
		const Gdiplus::Font font(&family, 13.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
		const Gdiplus::Font small_font(&family, 11.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

		/* 3) 尚未選取時，高亮游標底下的視窗（用它真正的圓角形狀） */
		if ((!show_selection || state.selection_is_initial) && state.hover_window &&
		    state.hover_frame.valid()) {
			const Rect hover = to_client(state.hover_frame);

			BitBlt(back_dc_, hover.x, hover.y, hover.cx, hover.cy, screen_dc_, hover.x, hover.y,
			       SRCCOPY);

			Gdiplus::GraphicsPath path;
			add_rounded_rect(path,
					 Gdiplus::RectF(static_cast<Gdiplus::REAL>(hover.x),
							static_cast<Gdiplus::REAL>(hover.y),
							static_cast<Gdiplus::REAL>(hover.cx),
							static_cast<Gdiplus::REAL>(hover.cy)),
					 state.hover_radii);

			Gdiplus::Pen pen(Gdiplus::Color(kHover), 2.0f);
			g.DrawPath(&pen, &path);

			if (!state.hover_label.empty()) {
				const Gdiplus::REAL label_y = (hover.y > 34)
								      ? static_cast<Gdiplus::REAL>(hover.y) - 30.0f
								      : static_cast<Gdiplus::REAL>(hover.y) + 8.0f;
				draw_panel(g, small_font, state.hover_label,
					   static_cast<Gdiplus::REAL>(hover.x) + 4.0f, label_y, false);
			}
		}

		/* 4) 選取框與把手 */
		if (show_selection) {
			const Rect sel = to_client(state.selection);
			const Gdiplus::ARGB color = state.subrect_mode ? kSubRect : kAccent;

			Gdiplus::Pen pen(Gdiplus::Color(color), 1.0f);
			g.DrawRectangle(&pen, static_cast<Gdiplus::REAL>(sel.x) - 0.5f,
					static_cast<Gdiplus::REAL>(sel.y) - 0.5f,
					static_cast<Gdiplus::REAL>(sel.cx),
					static_cast<Gdiplus::REAL>(sel.cy));

			if (!state.dragging) {
				Gdiplus::SolidBrush fill{Gdiplus::Color(color)};
				Gdiplus::Pen edge(Gdiplus::Color(0xFF101010), 1.0f);
				for (int i = 0; i < kHandleCount; ++i) {
					const Rect hr = to_client(handle_rect(state.selection, i));
					const Gdiplus::RectF r(static_cast<Gdiplus::REAL>(hr.x),
							       static_cast<Gdiplus::REAL>(hr.y),
							       static_cast<Gdiplus::REAL>(hr.cx),
							       static_cast<Gdiplus::REAL>(hr.cy));
					g.FillRectangle(&fill, r);
					g.DrawRectangle(&edge, r);
				}
			}
		}

		/* 5) 放大鏡 */
		if (state.magnifier) {
			const int32_t src_size = kMagnifierSize / kMagnifierZoom;
			const int32_t half = src_size / 2;

			const int32_t cursor_cx = state.cursor_x - bounds_.x;
			const int32_t cursor_cy = state.cursor_y - bounds_.y;

			/* 靠近螢幕邊緣時翻到另一側，免得放大鏡跑出畫面 */
			int32_t mx = cursor_cx + kMagnifierMargin;
			int32_t my = cursor_cy + kMagnifierMargin;
			if (mx + kMagnifierSize > w)
				mx = cursor_cx - kMagnifierMargin - kMagnifierSize;
			if (my + kMagnifierSize > h)
				my = cursor_cy - kMagnifierMargin - kMagnifierSize;
			mx = (max)(0, (min)(mx, w - kMagnifierSize));
			my = (max)(0, (min)(my, h - kMagnifierSize));

			const int previous_mode = SetStretchBltMode(back_dc_, COLORONCOLOR);
			StretchBlt(back_dc_, mx, my, kMagnifierSize, kMagnifierSize, screen_dc_, cursor_cx - half,
				   cursor_cy - half, src_size, src_size, SRCCOPY);
			SetStretchBltMode(back_dc_, previous_mode);

			Gdiplus::Pen border(Gdiplus::Color(0xFF101010), 1.0f);
			g.DrawRectangle(&border, static_cast<Gdiplus::REAL>(mx) - 0.5f,
					static_cast<Gdiplus::REAL>(my) - 0.5f,
					static_cast<Gdiplus::REAL>(kMagnifierSize),
					static_cast<Gdiplus::REAL>(kMagnifierSize));

			/* 十字線框出正中央那一個實體像素 */
			const Gdiplus::REAL center = static_cast<Gdiplus::REAL>(kMagnifierSize / 2);
			const Gdiplus::REAL px = static_cast<Gdiplus::REAL>(kMagnifierZoom);
			Gdiplus::Pen cross(Gdiplus::Color(0xC0FF3B30), 1.0f);
			g.DrawLine(&cross, static_cast<Gdiplus::REAL>(mx), static_cast<Gdiplus::REAL>(my) + center,
				   static_cast<Gdiplus::REAL>(mx + kMagnifierSize),
				   static_cast<Gdiplus::REAL>(my) + center);
			g.DrawLine(&cross, static_cast<Gdiplus::REAL>(mx) + center, static_cast<Gdiplus::REAL>(my),
				   static_cast<Gdiplus::REAL>(mx) + center,
				   static_cast<Gdiplus::REAL>(my + kMagnifierSize));
			Gdiplus::Pen pixel(Gdiplus::Color(0xFFFFFFFF), 1.0f);
			g.DrawRectangle(&pixel, static_cast<Gdiplus::REAL>(mx) + center,
					static_cast<Gdiplus::REAL>(my) + center, px, px);
		}

		/* 6) HUD：座標與尺寸 */
		{
			wchar_t readout[192];
			if (show_selection) {
				swprintf(readout, 192, L"%d, %d    %d × %d    (游標 %d, %d)", state.selection.x,
					 state.selection.y, state.selection.cx, state.selection.cy, state.cursor_x,
					 state.cursor_y);
			} else {
				swprintf(readout, 192, L"游標 %d, %d", state.cursor_x, state.cursor_y);
			}

			/* 放在游標所在螢幕的上緣中央 */
			MonitorInfo monitor;
			Rect area = bounds_;
			if (monitor_from_point(state.cursor_x, state.cursor_y, &monitor))
				area = monitor.bounds;

			const Gdiplus::REAL cx = static_cast<Gdiplus::REAL>(area.x + area.cx / 2 - bounds_.x);
			const Gdiplus::REAL top = static_cast<Gdiplus::REAL>(area.y - bounds_.y) + 24.0f;

			const Gdiplus::RectF box = draw_panel(g, font, readout, cx, top, true);

			if (!state.hint.empty())
				draw_panel(g, small_font, state.hint, cx, box.Y + box.Height + 8.0f, true);
		}
	}

	/* 7) 一次貼上，避免閃爍 */
	BitBlt(target, 0, 0, w, h, back_dc_, 0, 0, SRCCOPY);
}

std::wstring picker_label_for(const char *utf8)
{
	return utf8_to_wide(utf8);
}

} // namespace pc
