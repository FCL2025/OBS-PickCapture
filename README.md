# OBS-PickCapture

**精準區域／視窗跟隨擷取** — 一個 Windows 專用的 OBS Studio 外掛。

用滑鼠拖曳出一塊螢幕區域來錄製，或選一個視窗讓擷取範圍自動跟著它跑，並依
Windows 11 的圓角形狀把輸出的四角去背。

> *A Windows-only OBS Studio plugin: capture a precise screen region, or follow a
> window — including its pop-up menus and Windows 11 rounded corners.*

---

## 為什麼要有這個外掛

想錄「某個應用程式 + 它彈出的選單」時，OBS 內建的兩種擷取都不夠用：

| 做法 | 問題 |
|---|---|
| **視窗擷取** | 選單、下拉、tooltip 是**獨立的 top-level 視窗**，不屬於被擷取的 HWND，所以全部拍不到 |
| **顯示器擷取 + 按住 Alt 拖四邊裁切** | 拍得到選單，但很難對準；視窗一移動或縮放就整個跑掉，得重來 |

`pick_capture` 走的是第二條路，只是把「對齊」這件事交給程式算：

- 擷取來源是整個顯示器，所以**選單、浮動視窗、輸入法候選字都錄得到**
- 裁切範圍由 `DWMWA_EXTENDED_FRAME_BOUNDS` 精算，**不是** `GetWindowRect`
  （後者在 Win10/11 會多含每邊 5~8px 的不可見調整邊框 —— 這正是手動對不準的元凶）
- 視窗移動、縮放、換螢幕都自動跟隨
- 圓角依視窗樣式與 DPI 推導，用 shader 遮罩去背，邊緣有抗鋸齒

---

## 功能

- **固定區域**：拖曳選取，或直接填 X / Y / 寬 / 高
- **跟隨視窗**：選一個視窗，範圍即時跟著它移動與縮放（輸出尺寸也跟著變，永遠 1:1 不重取樣）
- **視窗子區域**：在視窗內框一小塊（例如只要遊戲畫面不要標題列），一樣會跟著視窗跑；
  視窗縮放時可選擇「維持大小」或「等比例縮放」
- **圓角去背**：關閉／自動（依視窗形狀）／自訂半徑。只有真正貼齊視窗外框的角才會被削圓，
  子區域與內縮之後的邊角不受影響
- **四邊內縮／外擴**：想去掉標題列或想含進陰影都可以
- **選取覆蓋層**：放大鏡、像素座標即時顯示、邊緣吸附、方向鍵微調
- **共用擷取**：多個來源指向同一台螢幕時只跑一份顯示器擷取
- **每個來源一組熱鍵**：可設定「重新選取擷取範圍」

---

## 安裝

目前只提供從原始碼建置（見下方）。建置腳本會自動部署到：

```
%PROGRAMDATA%\obs-studio\plugins\obs-pickcapture\
    bin\64bit\obs-pickcapture.dll
    data\effects\rounded-corners.effect
    data\locale\*.ini
```

> **注意**：OBS 32 在 Windows 改用 `%PROGRAMDATA%` 掃描使用者外掛，不再是舊版的
> `%APPDATA%`。放錯位置 OBS 會完全不理你，log 裡連一行訊息都不會有。

需求：Windows 10 1607 以上（圓角功能需要 Windows 11）、OBS Studio 32.x。

---

## 使用方式

1. 在來源清單按 **+ → 精準擷取（區域／視窗）**
2. 按 **「用滑鼠選取…」**，畫面會凍結成一張截圖並變暗
3. 選你要的東西：

| 操作 | 結果 |
|---|---|
| 直接拖曳 | 固定區域 |
| 滑到某個視窗上單擊 | 整個視窗（之後會跟隨它） |
| 在視窗內按住 `Ctrl` 拖曳 | 該視窗內的子區域（一樣跟隨） |
| 拖曳八個把手 | 微調範圍。從視窗選來的範圍改過之後會自動變成「子區域」，仍然跟隨 |
| 方向鍵 / `Shift`+方向鍵 | 微調 1px / 10px |
| `Ctrl`+方向鍵 | 改變大小 |
| 按住 `Alt` | 暫停邊緣吸附 |
| `M` | 切換放大鏡 |
| `空白鍵` | 顯示/隱藏 OBS 後重新截圖 |
| `Enter` 或雙擊 | 確認 |
| `Esc` | 取消 |

覆蓋層刻意用**凍結截圖**而不是透明視窗：任何會搶焦點的覆蓋層都會讓你已經打開的選單關掉，
截圖則能把選單留在畫面上讓你框它。

### 設定說明

| 設定 | 說明 |
|---|---|
| 模式 | 固定區域 / 跟隨視窗 |
| 顯示器 | 預設「自動」，依區域落在哪台螢幕決定 |
| 視窗比對優先順序 | 標題會變的程式（瀏覽器、編輯器）建議選「類別」或「執行檔」 |
| 跟隨 | 關掉的話，範圍會凍結在第一次找到視窗時的位置 |
| 圓角 | 自動＝依視窗樣式與 DPI 推導（一般視窗 8 DIP、彈出視窗 4 DIP、最大化為 0） |
| 圓角平滑度 | SDF 遮罩的抗鋸齒過渡寬度，預設 1px |
| 視窗不存在或最小化時 | 保留最後一幀 / 透明 / 黑畫面 |
| 擷取方式 | 透傳給內部的顯示器擷取（自動 / DXGI / WGC） |

---

## 建置

需要 Visual Studio 2022 以上（含 C++ 工具與 CMake）、git，以及**已安裝的 OBS Studio**。
外掛只依賴 libobs，**不需要 Qt，也不需要自己建置整個 obs-studio**。

```powershell
git clone https://github.com/FCL2025/OBS-PickCapture
cd OBS-PickCapture
.\tools\Build.ps1
```

`Build.ps1` 會自動處理前置作業：

1. **`tools\Make-ObsLib.ps1`** — 用 `dumpbin` 讀出已安裝 `obs.dll` 的匯出表（約 1800 個符號），
   產生 `.def` 再用 `lib.exe` 做出匯入函式庫。OBS 的安裝檔沒附 SDK，這是最快的取得方式。
2. 用 sparse checkout 只取 obs-studio 對應版本的 `libobs/` 當標頭（不建置它）
3. cmake 設定 + 建置 + 部署

其他常用指令：

```powershell
.\tools\Build.ps1 -Config Debug -NoDeploy   # 只建置不部署
.\tools\Build.ps1 -Clean                     # 清掉 build 目錄重來
.\tools\Check-Syntax.ps1 src\win\geometry.cpp   # 單檔編譯檢查（不動 build 目錄）
```

### 版本對應

`Make-ObsLib.ps1` 會把來源 OBS 的版本記在 `third_party/obs-lib/obs-version.txt`，
cmake 設定時會印出來。**換 OBS 大版本之後請重跑一次 `Build.ps1`**，
它會重新產生匯入函式庫並抓對應版本的標頭。

---

## 診斷工具

`pickcapture-probe` 是一個不連結 libobs 的獨立小程式，用來直接檢查幾何相關的假設 ——
排查「對不準」「圓角不對」「抓錯螢幕」時很好用：

```powershell
cmake --build build --config RelWithDebInfo --target pickcapture-probe
.\build\RelWithDebInfo\pickcapture-probe.exe "記事本"
```

它會印出每台螢幕的 `monitor_id`（可以直接跟 OBS 場景檔裡顯示器擷取的值對照）、
指定視窗的 DWM 外框 vs `GetWindowRect` 的差距、DPI、推導出的圓角半徑，
以及 OBS 格式的視窗設定字串。

另一支 `picker-probe` 可以把選取覆蓋層**單獨跑起來**（不需要 OBS），
用合成輸入自動驗證回傳值 —— 覆蓋層是唯一無法靠 OBS log 驗證的部分：

```powershell
cmake --build build --config RelWithDebInfo --target picker-probe
$env:PATH = "C:\Program Files\obs-studio\bin\64bit;$env:PATH"   # 需要載入 obs.dll

.\build\RelWithDebInfo\picker-probe.exe                    # 手動操作
.\build\RelWithDebInfo\picker-probe.exe --auto             # 自動拉框，比對回傳的矩形
.\build\RelWithDebInfo\picker-probe.exe --auto-window 記事本 # 自動單擊視窗，比對外框與視窗字串
```

內建 12 秒看門狗，不論發生什麼事都不會把全螢幕覆蓋層卡在畫面上。

外掛本身也會在 OBS log 記下第一幀的實際裁切結果：

```
[obs-pickcapture] 首幀完成：區域 213,208 1417x923（螢幕內偏移 213,208）圓角 8.0/8.0/8.0/8.0
```

---

## 已知限制

- **視窗橫跨兩台螢幕**時只擷取得到主要那一台，另一半會是空的。
  要真正支援得同時合成兩份擷取，目前沒做。
- **快速拖曳視窗時可能有一幀的邊緣錯位**：裁切矩形在 `video_tick` 取樣，
  畫面幀由 DXGI/WGC 非同步送達，兩者無法完美同步。
- **圓角是推導出來的，不是查出來的**。DWM 沒有讀取圓角半徑的 API
  （`DWMWA_WINDOW_CORNER_PREFERENCE` 只能 Set），所以自己關掉圓角的應用程式會判斷錯 ——
  這種情況請改用「自訂半徑」填 0。
- 只支援 Windows。整個設計依賴 DWM、Win32 視窗列舉與 OBS 的 `monitor_capture`。

---

## 實作上與原始計畫的差異

規劃階段（見 [`docs/PLAN.md`](docs/PLAN.md)）之後在實作中修正的幾點：

1. **部署路徑**：OBS 32 改用 `%PROGRAMDATA%`，計畫寫的 `%APPDATA%` 是舊慣例。
2. **視窗工具函式**：libobs 其實已經匯出了 win-capture 用的 `ms_find_window` /
   `ms_fill_window_list` / `ms_build_window_strings`，所以 `window-list` 只是薄封裝，
   視窗清單行為與 OBS 內建的視窗擷取完全一致，不必自己重寫。
3. **覆蓋層視窗**：改成**單一視窗涵蓋整個虛擬桌面**，而不是每台螢幕一個。
   既然全程在 per-monitor-v2 DPI 感知下用實體像素工作，一個視窗就能正確涵蓋混合 DPI
   的多螢幕，而且滑鼠事件處理統一、不必跨視窗同步狀態。

---

## 授權

本外掛連結 libobs（GPL-2.0-or-later），因此散布時應以相容的授權釋出。
儲存庫目前尚未附上授權檔 —— 公開發布前請自行加上 `LICENSE`（OBS 外掛慣例是 GPL-2.0）。
