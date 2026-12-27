#pragma once

namespace pc {

/* 讓 OBS 主視窗的來源工具列（預覽畫面下方，有「屬性」「濾鏡」的那一列）在選到
 * 精準擷取來源時，也出現跟內建「視窗擷取」一樣的視窗下拉選單。
 *
 * 由 obs_module_load() 呼叫一次。實際掛載會等到 OBS 介面載入完成。 */
void register_window_toolbar();

} // namespace pc
