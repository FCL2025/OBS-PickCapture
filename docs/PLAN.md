# OBS-PickCapture — 精準區域／視窗跟隨擷取外掛

## Context

目前要錄「某個視窗 + 它彈出的選單」，只能在 OBS 用**顯示器擷取**再按住 Alt 拖四邊裁切：
對不準、每次重來、視窗一移動就全毀。用「視窗擷取」則會漏掉選單、下拉、tooltip
（那些是獨立的 top-level 視窗，不屬於被擷取的 HWND）。

這個外掛把那套手動流程自動化成一個**自訂來源**：內部持有一個私有的 `monitor_capture`
子來源（不重寫擷取邏輯），每幀依「螢幕實體像素座標的矩形」裁切輸出。矩形可以是
使用者拖曳出來的固定區域，也可以由目標視窗即時推導、跟著視窗移動與縮放，並依
Windows 11 的圓角形狀把四角去背。

環境已確認：OBS **32.2.2**、VS 2026 Community（MSVC 14.51）、Windows SDK 10.0.26100、
CMake 4.3.1（VS 內建，不在 PATH）、`libobs-winrt.dll` 存在、無 OBS SDK（需自行取得）。

### 已定案的決策
| 項目 | 決定 |
|---|---|
| 圓角 | 圓角外**去背成透明**（shader SDF 遮罩 + 抗鋸齒），另附「關閉／自動／自訂半徑」 |
| 選取 UI | **純 Win32 + GDI/GDI+**，不用 Qt |
| 來源工具列的視窗下拉選單 | 用 Qt（2026-12 新增）。OBS 依寫死的來源 id 決定工具列內容，只能自己把元件放進去，見 `src/ui/window-toolbar.cpp` |
| 視窗縮放 | 輸出寬高**跟著視窗變**（永遠 1:1，不重取樣） |
| 子區域 | **要做**：視窗內的相對子矩形，跟著視窗一起移動縮放 |

---

## 架構總覽

```
obs_source "pick_capture"
   ├─ 設定：mode / monitor_id / rect / window / follow / insets / corners / cursor …
   ├─ video_tick(): 解析目標矩形（螢幕實體像素）
   │     window 模式 → DwmGetWindowAttribute(EXTENDED_FRAME_BOUNDS)
   │                 → 套用 insets / 相對子矩形 → clamp 到所在螢幕
   │                 → 視窗換螢幕時切換子來源的 monitor_id（250ms 去抖）
   ├─ 私有子來源 monitor_capture（由 monitor pool 依 monitor_id+method+cursor 共用）
   └─ video_render(): gs_texrender(w,h) + gs_ortho(x, x+w, y, y+h) 渲染子來源
                      → 用 rounded-corners.effect 畫出來（四角各自半徑）

Win32 選取覆蓋層（獨立執行緒 + 自己的訊息迴圈）
   凍結桌面截圖 → 每螢幕一個 topmost 全螢幕視窗 → 拖曳/吸附/放大鏡/微調
   → 回傳 {模式, 矩形, HWND, 相對矩形} → 寫回 source settings
```

**為什麼包一個 `monitor_capture` 子來源而不是自己寫擷取**：DXGI/WGC 切換、HDR、
游標、螢幕熱插拔、Win11 黃框抑制 OBS 都做好了；自己重寫是幾千行且會長期追版本。
`obs_source_create_private()` + `obs_source_add_active_child()` 是公開 API。

---

## 檔案結構（全新建立於 `F:\OBS-PickCapture\`）

```
CMakeLists.txt              最小化 OBS 外掛建置
cmake/obs-sdk.cmake         定位 libobs 標頭 + obs.lib
tools/Make-ObsLib.ps1       從已安裝的 obs.dll 產生 obs.lib（快速本機路徑）
tools/Deploy.ps1            複製 DLL + data 到 %APPDATA%\obs-studio\plugins
data/locale/en-US.ini
data/locale/zh-TW.ini
data/effects/rounded-corners.effect
src/plugin-main.cpp         OBS_DECLARE_MODULE / 註冊來源
src/pick-capture-source.cpp obs_source_info：create/tick/render/props/defaults
src/monitor-pool.cpp/.hpp   monitor_capture 子來源共用池（refcount）
src/win/geometry.cpp/.hpp   DPI-aware 矩形、HMONITOR→monitor_id、視窗 frame bounds
src/win/window-list.cpp/.hpp 視窗列舉 + "title:class:exe" 比對（與 OBS 同格式）
src/win/corners.cpp/.hpp    Win11 圓角半徑推導
src/picker/picker.cpp/.hpp  覆蓋層執行緒、狀態機、鍵鼠處理
src/picker/picker-paint.cpp GDI/GDI+ 繪製：遮罩、選框、把手、放大鏡、HUD
README.md
```

語言：**C++17**（GDI+ 需要 C++），OBS C API 以 `extern "C"` 匯出模組進入點。

---

## 實作細節

### 1. `src/win/geometry.cpp` — 一切座標都是「實體像素」

所有 Win32 幾何查詢一律包在
`SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)` 內再還原
（做法比照 `docs/win-capture/window-capture.c:318-332`、`:682-687`）。

- `RECT window_frame_rect(HWND)`：`DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, …)`，
  失敗才退回 `GetWindowRect`。**這是精準對齊的關鍵** — `GetWindowRect` 會多含
  Win10/11 每邊約 7px 的不可見調整邊框。
- `HMONITOR monitor_of(HWND | RECT)`：`MonitorFromWindow/Rect(MONITOR_DEFAULTTONEAREST)`。
- `std::string monitor_id_of(HMONITOR)`：
  `GetMonitorInfoExW().szDevice`（`\\.\DISPLAY1`）→
  `EnumDisplayDevicesW(szDevice, 0, &dd, EDD_GET_DEVICE_INTERFACE_NAME)` → `dd.DeviceID`
  即 `\\?\DISPLAY#AUS27FD#…#{e6f07b5f-…}`，與現有場景檔中 `monitor_capture` 的
  `monitor_id` 格式一致（已比對 `%APPDATA%\obs-studio\basic\scenes\無標題.json`）。
  **保險機制**：建立子來源後呼叫 `obs_source_properties(child)`，取出 `monitor_id`
  清單屬性逐項比對值；若算出的字串不在清單中，改用位置比對挑最接近的一項。
- 矩形一律以「螢幕桌面座標」儲存，渲染時再減去 `rcMonitor` 左上角換成該螢幕的
  紋理座標（旋轉螢幕不需特別處理：`rcMonitor` 已是旋轉後的桌面矩形）。

### 2. `src/win/window-list.cpp` — 視窗清單與比對

沿用 OBS 的 `"title:class:exe"` 字串格式（場景檔已證實，例：
`"v149:MapleStoryClass:MapleStory.exe"`），讓使用者的既有直覺一致。

- `EnumWindows` + 過濾：`IsWindowVisible`、非 `WS_EX_TOOLWINDOW`、
  `DwmGetWindowAttribute(DWMWA_CLOAKED)` 排除 UWP 隱形殼、排除本行程視窗。
- `find_window(title, cls, exe, priority)`：優先序 title/class/exe 三選一，
  行為對齊 `window-capture.c:632-640`。
- **優先嘗試 libobs 匯出的 `ms_fill_window_list` / `ms_find_window` /
  `ms_build_window_strings`**（`window-capture.c:4` 引入的是 `<util/windows/window-helpers.h>`，
  代表已在 libobs 內）。建置時若連結失敗，才啟用自寫版本 —— 兩者介面刻意做成一致。

### 3. `src/monitor-pool.cpp` — 共用顯示器擷取

避免「畫面上 4 個區域來源 = 4 份全螢幕擷取」。

- key = `{monitor_id, method, capture_cursor, force_sdr}`（設定不同就各自一份，
  否則游標開關會互相干擾）。
- `obs_source_t *acquire(key)` / `release(key, src)`，refcount + `std::mutex`。
- 子來源以 `obs_source_create_private("monitor_capture", name, settings)` 建立。
- 每個 parent 呼叫 `obs_source_add_active_child(parent, child)`；來源銷毀時
  `obs_source_remove_active_child` 再 release。並實作 `enum_active_sources`
  讓 showing/active 正確傳遞（否則 WGC 工作階段不會啟動）。
- `obs_module_unload()` 時清空池。

### 4. `src/pick-capture-source.cpp` — 核心來源

`obs_source_info`：
```
.id = "pick_capture"
.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB
.icon_type = OBS_ICON_TYPE_DESKTOP_CAPTURE
```

**設定鍵**
| key | 說明 |
|---|---|
| `mode` | `0` 固定區域 / `1` 跟隨視窗 |
| `monitor_id` | 區域模式所在螢幕（picker 自動填） |
| `x`,`y`,`w`,`h` | 區域模式：桌面座標實體像素 |
| `window`, `priority` | 視窗模式，格式同 OBS |
| `follow` | 視窗移動/縮放時即時更新（預設 on） |
| `use_subrect`, `sub_x/y/w/h` | 視窗內相對子矩形（相對 frame bounds 左上角） |
| `sub_anchor` | 子矩形錨定：左上固定 / 四邊等比 / 依邊界貼齊 |
| `inset_l/t/r/b` | 上下左右內縮（負值＝外擴，可含陰影） |
| `corner_mode` | `0` 關 / `1` 自動 / `2` 自訂；`corner_radius`, `corner_aa` |
| `capture_cursor`, `method`, `force_sdr` | 透傳給子來源 |
| `on_missing` | 視窗不見/最小化時：保留最後一幀 / 透明 / 黑 |

**`video_tick(data, seconds)`**
1. 視窗模式：`find_window()` → 每秒重找一次（比照 `WC_CHECK_TIMER`，
   `window-capture.c:617-640`）；找到後 `IsIconic` / `!IsWindowVisible` → 走 `on_missing`。
2. `window_frame_rect()` → 套 insets → 若 `use_subrect` 再套相對矩形（依 `sub_anchor`
   在視窗縮放時換算）→ 得到目標矩形。
3. `MonitorFromRect` 求所在螢幕；與目前子來源不同且**持續 250ms** 才切換
   （避免拖過螢幕邊界時瘋狂重建擷取）。跨兩螢幕時夾到主要那一個並記一次 log 警告。
4. 矩形 clamp 到 `rcMonitor`，寬高至少 1；存進 `state`（graphics thread 直接用，
   不需額外鎖，tick 與 render 同執行緒）。
5. 圓角半徑：呼叫 `corners.cpp` 計算四角半徑，**只有與視窗實際邊框重合的角才給半徑**
   （子區域或內縮後不在角落的邊角自動變 0）。

**`video_render(data, effect)`**
```cpp
gs_texrender_reset(tr);
enum gs_color_space cs = obs_source_get_color_space(child, …);
if (gs_texrender_begin_with_color_space(tr, w, h, cs)) {
    vec4 clear; vec4_zero(&clear);
    gs_clear(GS_CLEAR_COLOR, &clear, 0.f, 0);
    gs_ortho((float)rx, (float)(rx + w), (float)ry, (float)(ry + h), -100.f, 100.f);
    gs_blend_state_push();
    gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);   // 直接寫入，含 alpha
    obs_source_video_render(child);
    gs_blend_state_pop();
    gs_texrender_end(tr);
}
// 第二段：用 rounded-corners.effect 畫出 texrender 結果
```
`rx, ry` = 目標矩形減去該螢幕 `rcMonitor` 左上角。render target 只有 `w×h`，
子來源畫超出的部分自然被裁掉 —— 不需要額外的全螢幕中繼紋理。

HDR：色彩空間非 `GS_CS_SRGB` 時 texrender 用 `GS_RGBA16F`，並在
`video_get_color_space` 直接轉發子來源的結果（對照 `window-capture.c:800-819`）。
sRGB 用 `gs_effect_set_texture_srgb()` + `gs_get_linear_srgb()`。

`get_width/get_height` 回傳目標矩形寬高（跟著視窗變 → OBS 場景物件會即時改變大小）。

**熱鍵**：用 `obs_hotkey_register_source(source, "pickcapture.repick", …)` —— 隨來源
自動存檔，**完全不需要 obs-frontend-api**。

### 5. `data/effects/rounded-corners.effect`

四角各自半徑的 SDF 遮罩 + 1px 抗鋸齒：
```hlsl
uniform float4x4 ViewProj;
uniform texture2d image;
uniform float2 size;     // 區域寬高(px)
uniform float4 radii;    // tl, tr, br, bl
uniform float  aa;       // 預設 1.0

float sd_round_box(float2 p, float2 b, float r) {
    float2 q = abs(p) - b + r;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
}
float4 PSDraw(VertInOut v) : TARGET {
    float4 c = image.Sample(def_sampler, v.uv);
    float2 p = v.uv * size - size * 0.5;
    float  r = (p.x < 0.0) ? (p.y < 0.0 ? radii.x : radii.w)
                           : (p.y < 0.0 ? radii.y : radii.z);
    c.a *= saturate(0.5 - sd_round_box(p, size * 0.5, r) / aa);
    return c;
}
```
OBS 來源輸出是**直通 alpha**（blend `SRCALPHA/INVSRCALPHA`），所以只乘 `.a`。
驗證時把來源疊在鮮豔色塊上看邊緣；若出現暗邊再改成預乘。
`corner_mode == 0` 時走一條 `radii == 0` 的快速路徑（或直接 `obs_source_draw`）。

### 6. `src/win/corners.cpp` — Win11 圓角推導

DWM 沒有「讀取圓角半徑」的 API（`DWMWA_WINDOW_CORNER_PREFERENCE` 只能 Set），因此：
- 系統版本 < 22000（非 Win11）→ 半徑 0。
- 視窗最大化（`GetWindowPlacement == SW_SHOWMAXIMIZED`）或 frame bounds 已覆蓋整個
  `rcMonitor` → 半徑 0（Win11 全螢幕/貼齊視窗不圓角）。
- 有 `WS_CAPTION`/`WS_THICKFRAME` 的一般視窗 → **8 DIP**；`WS_POPUP` 類彈出/選單 → **4 DIP**。
- 實體半徑 = `round(dip * GetDpiForWindow(hwnd) / 96.0)`。
- `corner_mode == 2` 時完全用使用者填的 `corner_radius`（給那些自己關掉圓角的 app 用）。

### 7. `src/picker/` — Win32 選取覆蓋層

**啟動**：屬性頁的「用滑鼠選取…」按鈕（`obs_properties_add_button`）或來源熱鍵。
按鈕回呼跑在 UI 執行緒 → 開一條專用執行緒跑覆蓋層與訊息迴圈，呼叫端用
`MsgWaitForMultipleObjects` 等待（UI 執行緒仍持續抽訊息，不會假死）。

**流程**
1. 列舉本行程可見的 top-level 視窗並 `ShowWindow(SW_HIDE)`（記下順序以便還原）。
2. `BitBlt` 整個虛擬桌面到 memory DC —— OBS 是 per-monitor-v2 aware，抓到的就是實體像素。
3. 每個 `HMONITOR` 建一個 `WS_EX_TOPMOST | WS_EX_TOOLWINDOW` 的無邊框視窗蓋滿該螢幕。
4. 繪製：截圖 → `AlphaBlend` 黑色 40% 全區遮罩 → 選取區用原圖 `BitBlt` 還原亮度 →
   GDI+ 畫 1px 選框、八個把手、放大鏡（8× `StretchBlt` + 十字線）與 HUD 文字
   （`x, y, w, h` 與游標實體座標）。

**互動**
| 操作 | 行為 |
|---|---|
| 移動滑鼠 | 高亮游標下的 top-level 視窗（用 z 序列舉自行命中測試，排除覆蓋層本身），顯示標題與尺寸，並用該視窗推導的圓角預覽外框 |
| 單擊視窗 | 回傳 `PICK_WINDOW`（整個視窗），直接結束；`Ctrl`+單擊則停下來等微調 |
| 拖曳 | 回傳 `PICK_REGION`（自由矩形） |
| 在高亮視窗內按住 `Ctrl` 拖曳 | 回傳 `PICK_WINDOW_SUBRECT`（相對座標） |
| 拖完後的把手 | 調整四邊／四角 |
| 方向鍵 / `Shift`+方向鍵 | 微調 1px / 10px（解決「很難精準對齊」） |
| 邊緣吸附 | 6px 內吸附到視窗邊框與螢幕邊界，按住 `Alt` 暫時關閉 |
| `Enter` / 雙擊 | 確認 |
| `Esc` | 取消 |
| `Space` | 顯示/隱藏 OBS 後重新截圖（沿用 scrab 的操作習慣） |

**回寫**：picker 回傳結果 → 按鈕回呼用 `obs_source_get_settings(source)` 寫入欄位 →
`obs_source_update()` → `return true` 讓屬性視窗重新整理欄位。

### 8. 屬性 UI 與語系

`obs_properties`（依 `mode` 動態顯示/隱藏，做法比照 `window-capture.c:440-463`）：
模式 → 【用滑鼠選取…】按鈕 → 螢幕 → X/Y/寬/高 → 視窗清單 + 比對優先序 →
跟隨開關 → 子區域開關 + 相對數值 + 錨定 → 四邊內縮 → 圓角(關/自動/自訂 + 半徑 + 平滑) →
擷取游標 → 擷取方式 → 視窗遺失時的行為。

語系：`en-US.ini` + `zh-TW.ini`（`OBS_MODULE_USE_DEFAULT_LOCALE`，格式參考
`docs/scrab/data/locale/en-US.ini`）。

---

## 建置設定

外掛依賴 **libobs**、**obs-frontend-api** 與 **Qt 6 Widgets**（後兩者只有來源工具列用到），額外連結
`dwmapi.lib user32.lib gdi32.lib msimg32.lib gdiplus.lib shcore.lib`。

**主要路徑（本機快速，約 2 分鐘）**
1. `tools/Make-ObsLib.ps1`：`dumpbin /exports "C:\Program Files\obs-studio\bin\64bit\obs.dll"`
   → 產生 `.def` → `lib /def /machine:x64 /out:third_party/obs/obs.lib`。
2. `git clone --depth 1 --branch 32.2.2 https://github.com/obsproject/obs-studio third_party/obs-src`
   只取 `libobs/` 當標頭；手寫一份最小 `obsconfig.h`（cmake 產物，只需版本巨集與
   `OBS_INSTALL_PREFIX` 等少數定義）。
3. VS 內建 cmake：
   `& "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" -S . -B build -G "Visual Studio 18 2026" -A x64`
4. `cmake --build build --config RelWithDebInfo` → `tools/Deploy.ps1` 複製到
   `%APPDATA%\obs-studio\plugins\obs-pickcapture\{bin\64bit,data}`。

**備援路徑（可重現／CI）**：從官方 `obs-plugintemplate` 取 `buildspec.json` 與
`.github/scripts/Build-Windows.ps1`，把 obs-studio 版本改成 32.2.2（deps 雜湊直接抄
obs-studio 32.2.2 tag 的 `buildspec.json`）。首次建置較久但完全可重現。
`docs/scrab/.github/scripts/` 是同一套腳本的 OBS 28 版本，可作為結構參考。

---

## 驗證方式

程式碼無自動化測試可跑（OBS 外掛需在 OBS 內驗證），逐項手動確認：

1. **載入**：`%APPDATA%\obs-studio\logs\` 最新 log 出現 `[obs-pickcapture] loaded`，
   來源清單看得到「精準區域擷取」。
2. **區域模式**：拖一個框 → 對照 HUD 顯示的 x/y/w/h 與 OBS 中來源的實際寬高一致；
   用畫面上已知尺寸的視窗（例如把記事本設成特定大小）驗證邊界不多不少 1px。
3. **選單測試（核心需求 1）**：框住某個 app，開它的下拉選單 → 選單必須出現在錄製畫面中。
4. **視窗跟隨（核心需求 2）**：拖動視窗 → 畫面持續對齊；縮放視窗 → 來源寬高跟著變；
   把視窗拖到第二台螢幕 → 約 0.25 秒後自動切換擷取來源並繼續跟隨。
5. **圓角（核心需求 3）**：在來源下方放一個純綠色色塊，四角應該看到綠色透出且邊緣平滑；
   把視窗最大化 → 圓角自動變成 0（直角）。
6. **子區域**：`Ctrl`+拖曳選視窗內一塊（例如只要遊戲畫面不要標題列），移動與縮放視窗後
   相對位置維持正確。
7. **多 DPI**：主螢幕 100%、另一台設 150%，兩邊各測一次區域選取與視窗跟隨，
   確認沒有偏移或縮放錯誤。
8. **效能**：同場景放 3 個同螢幕的來源，`Ctrl+Shift+D` 統計視窗中 GPU 使用率應與
   單一顯示器擷取相近（驗證 monitor pool 有生效）；OBS log 中 `monitor_capture` 只被建立一次。
9. **邊界情況**：視窗最小化 / 關閉 / 重開（自動重新掛上）、OBS 重啟後設定完整還原、
   來源刪除後子來源正確釋放（log 無洩漏警告）。

---

## 風險與已知限制

- **`obs_source_create_private("monitor_capture", …)` 是本外掛最關鍵的假設**。第一步就先寫
  一個最小版本（固定矩形、無圓角、無跟隨）跑通「私有子來源能被 tick/render」，再往上疊功能。
  萬一 `add_active_child` 的傳遞不如預期，備案是在 `show/hide/activate/deactivate`
  回呼中手動 `obs_source_inc_showing/dec_showing`。
- **拖動視窗時的 1 幀錯位**：矩形在 tick 取樣，畫面幀由 WGC 非同步送達，快速拖曳時邊緣
  可能有一幀的撕動。可加一個「跟隨延遲補償」幀數選項緩解，但無法完全消除。
- **視窗橫跨兩台螢幕**時只擷取主要那一台，另一半是透明。要真正支援得同時合成兩份擷取，
  列為後續增強。
- **libobs 匯出的 `ms_*` 視窗工具函式**若在 32.2.2 未匯出，改用自寫列舉（介面已對齊，
  影響範圍限於 `window-list.cpp`）。
- **`monitor_id` 字串格式**若與 OBS 內部產生方式有出入，靠子來源屬性清單比對的保險機制兜住。
- 用 `obs.dll` 反推 `obs.lib` 的快速路徑綁定目前這台的 OBS 32.2.2；發佈或換版本時走備援路徑。

---

## 實作階段

1. **骨架**：CMake + `Make-ObsLib.ps1` + `Deploy.ps1` + 空來源能被 OBS 載入。
2. **最小可用**：固定矩形 + 私有 `monitor_capture` 子來源 + texrender 裁切渲染。
   （這一步驗證整個架構是否成立）
3. **Win32 選取覆蓋層**：截圖、遮罩、拖曳、把手、放大鏡、吸附、鍵盤微調 → 寫回設定。
4. **視窗模式**：列舉/比對、frame bounds、跟隨、換螢幕切換、insets、遺失處理。
5. **圓角**：`corners.cpp` 推導 + effect 遮罩 + 覆蓋層中的圓角預覽。
6. **子區域**：相對矩形 + 錨定 + 覆蓋層 `Ctrl` 拖曳。
7. **收尾**：monitor pool、熱鍵、zh-TW/en-US 語系、HDR 路徑、README。
