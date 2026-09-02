#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

/* libobs 匯出了 win-capture 用的視窗工具函式（ms_find_window / ms_fill_window_list /
 * ms_build_window_strings …），本模組只做薄封裝，讓外掛的視窗清單與比對行為
 * 跟 OBS 內建的「視窗擷取」完全一致。 */

struct obs_property; /* obs_property_t */

namespace pc {

/* OBS 的視窗設定字串格式為 "title:class:exe"，其中 '#' 編碼成 "#22"、
 * ':' 編碼成 "#3A"。 */
std::string window_setting_string(HWND hwnd);

/* 反向解析；任何一段解析失敗時對應的輸出為空字串。 */
void parse_window_setting(const std::string &setting, std::string *title, std::string *window_class,
			  std::string *exe);

/* priority 對應 libobs 的 enum window_priority（0=class, 1=title, 2=exe）。
 * include_minimized 對應 enum window_search_mode。 */
HWND find_window_by_setting(const std::string &setting, int priority, bool include_minimized);

/* 把目前的視窗清單填進 OBS 的下拉屬性（沿用 ms_fill_window_list）。 */
void fill_window_property_list(obs_property *prop, bool include_minimized);

/* 目前「會出現在上面那份清單裡」的視窗集合的簽章。
 * 用來便宜地偵測有沒有應用開啟／關閉／最小化 —— 真的重建清單要對每個視窗
 * 開 process handle 取 exe 名稱，不適合每秒做一次。 */
uint64_t window_list_signature();

std::string window_title(HWND hwnd);
std::string window_class_name(HWND hwnd);
std::string window_exe(HWND hwnd);

/* 依 Z 序由上而下命中測試，跳過 exclude 中的視窗（覆蓋層自己）與
 * 所有不可挑選的視窗。回傳最上層命中的 top-level 視窗，沒有則 nullptr。 */
HWND window_from_point_excluding(int32_t x, int32_t y, const std::vector<HWND> &exclude);

/* 由上而下的可挑選 top-level 視窗清單（Z 序）。 */
std::vector<HWND> capturable_windows_z_order(const std::vector<HWND> &exclude);

} // namespace pc
