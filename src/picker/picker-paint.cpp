#include "picker/picker-paint.hpp"
/* TODO: 由選取覆蓋層 agent 實作 */
namespace pc {
PickerCanvas::~PickerCanvas() {}
bool PickerCanvas::init(HDC, const Rect &) { return false; }
void PickerCanvas::paint(HDC, const PickerViewState &) {}
bool picker_paint_startup() { return false; }
void picker_paint_shutdown() {}
} // namespace pc
