# OBS-PickCapture

**Precise region capture with window following** — a Windows-only OBS Studio plugin.

Drag out a screen region to record, or pick a window and let the capture area follow it
automatically — including its pop-up menus and Windows 11 rounded corners.

📖 **[繁體中文版](README.md)**

---

## Quick start

### 1. Add the source

In the OBS **Sources** panel, click **＋** and choose:

> **Pick Capture (Region / Window)**
> *(shown as `精準擷取（區域／視窗）` if your OBS is in Traditional Chinese)*

It sits in the same family as Display Capture and uses the same icon.

> A freshly created source shows nothing — it doesn't know what to capture yet. That's step 2.

### 2. Pick your area

In the properties dialog that pops up, click **"Pick with mouse…"**.

OBS hides itself, the whole desktop **freezes into a screenshot** and dims, and then:

| What you want | How |
|---|---|
| **A fixed screen region** | Just drag a box |
| **A whole window (that follows it)** | Hover the window — it highlights, rounded corners and all — then **single-click**, and you're done |
| **Part of a window (also follows)** | Hover the window, hold **`Ctrl`**, and drag |

Areas you drag get eight handles for fine-tuning; press **`Enter`** to confirm. **`Esc`** cancels at any time.
To select a window and adjust it before confirming, use **`Ctrl`+click**.

> **Even quicker**: to just switch windows you don't need the properties dialog. Select the source, and the
> toolbar below the preview (next to "Properties" and "Filters") has a **window dropdown**, just like the
> built-in Window Capture. If you don't see that toolbar, enable **View → Source Toolbar**.

### 3. Done

The picture appears. In window mode, move or resize that window and the capture area
tracks it live.

---

## Why this plugin exists

To record "an application **plus the menus it pops up**", neither built-in capture works:

| Approach | Problem |
|---|---|
| **Window Capture** | Menus, dropdowns and tooltips are **separate top-level windows** — they don't belong to the captured HWND, so none of them show up |
| **Display Capture + Alt-drag cropping** | Menus do show up, but aligning it is painful, and any window move or resize ruins it |

`pick_capture` takes the second route and does the alignment maths for you:

- It captures the whole display underneath, so **menus, flyouts and IME candidate windows are all recorded**
- The crop comes from `DWMWA_EXTENDED_FRAME_BOUNDS`, **not** `GetWindowRect`
  (which on Win10/11 includes an invisible 5–8px resize border on each side — the real
  reason manual cropping never lines up)
- Window moves, resizes and display changes are followed automatically
- Corner radii are derived from the window style and DPI, then masked out in a shader with
  antialiased edges

---

## Full overlay controls

| Action | Result |
|---|---|
| Drag | Draw a fixed region |
| Click a window | Select the whole window and finish, no `Enter` needed (it will be followed) |
| `Ctrl` + click a window | Select the whole window but stay open so you can adjust the handles |
| `Ctrl` + drag inside a window | A sub-area of that window (also followed) |
| Drag the eight handles | Fine-tune. **A window selection you edit automatically becomes a "sub-area" and keeps following that window** |
| Drag inside the selection | Move the whole box |
| Arrow keys | Nudge by 1px |
| `Shift` + arrows | Nudge by 10px |
| `Ctrl` + arrows | Resize |
| Hold `Alt` | Suspend edge snapping |
| `M` | Toggle the magnifier |
| `Space` | Show/hide OBS and re-take the screenshot (to check what you framed) |
| Right-click | Clear the selection and go back to picking windows |
| `Enter` or double-click | Confirm |
| `Esc` | Cancel |

The overlay shows the selection's **x / y / width × height** and the cursor position live
(in physical pixels), plus an 8× **magnifier** whose crosshair marks the exact centre pixel —
this is the part that fixes "I can never line it up precisely".

> The overlay deliberately uses a **frozen screenshot** rather than a transparent window:
> any overlay that takes focus would close a menu you already have open, whereas a screenshot
> keeps that menu on screen so you can frame it.

---

## Common scenarios

**Record an app together with its dropdown menus**
→ Use "Follow a window" and click that window. Menus appear naturally, because what's
actually being captured underneath is the whole display.

**Game picture only, no title bar**
→ `Ctrl`+click the window to select it, then drag the top handle down; or type a pixel count into
"Inset top" in the properties.

**Include the window's drop shadow**
→ Put a **negative** number in the insets (e.g. -12) to expand outwards.

**Change the area later**
→ Click "Pick with mouse…" again in the properties, or bind a hotkey:
**Settings → Hotkeys**, find **"Re-pick capture area"** under your source's name.

**Several regions on screen at once**
→ Just add several sources. Sources pointing at the same display **share one underlying
display capture**, so you don't pay for it multiple times.

---

## Settings reference

| Setting | Notes |
|---|---|
| **Mode** | Fixed region / Follow a window |
| **Display** | "Automatic" by default — derived from where the region is. You rarely need to touch it |
| **X / Y / Width / Height** | Fixed-region coordinates; type exact values here if you like |
| **Window** | The target in follow mode; the list matches OBS's own Window Capture exactly. While the properties dialog is open the list refreshes itself as apps open and close, so you don't have to close and reopen it |
| **Window match priority** | For apps whose title changes (browsers, editors) pick **Class** or **Executable**, otherwise switching tabs loses the window |
| **Follow** | Turn it off to freeze the area at wherever the window first was |
| **Capture only a sub-area of the window** | Used with the relative coordinates below (filled in for you if you picked with `Ctrl`+drag) |
| **When the window is resized** | Keep the offset and size, or scale proportionally with the window |
| **Insets** | Positive shrinks inwards, negative expands outwards |
| **When the window is missing or minimized** | Keep the last frame / transparent / black |
| **Rounded corners** | Off / Automatic (match the window) / Custom radius. Automatic = 8 DIP for normal windows, 4 DIP for pop-ups, 0 when maximized, scaled by DPI |
| **Corner smoothing** | Antialiasing width of the mask edge, 1px by default |
| **Upscaling** | How the region is sampled when the scene item is scaled up. **Sharp** (default) squeezes the bilinear transition down to exactly one output pixel, so text and UI stay crisp at any ratio; Bicubic / Bilinear / Point are also available. Ignored if you set OBS's own Scale Filtering on the scene item, since OBS then does the scaling |
| **Capture cursor** | Passed through to the internal display capture |
| **Capture method** | Automatic / DXGI / WGC, passed through to the internal display capture |

---

## Language

Both the interface text **and the log messages** follow OBS's
**Settings → General → Language** setting. Currently shipped:

| Locale file | Language |
|---|---|
| `en-US.ini` | English (also the fallback) |
| `zh-TW.ini` | Traditional Chinese |
| `zh-CN.ini` | Simplified Chinese |

Any other language falls back to English. All three files have identical key sets;
`tools\Check-Locale.ps1` verifies that before every build, and also checks that the
`%s` / `%d` placeholders in log format strings weren't altered by a translation
(which would read the wrong arguments at runtime).

---

## Installation

Download `obs-pickcapture-<version>-windows-x64.zip` from
[Releases](https://github.com/FCL2025/OBS-PickCapture/releases), unzip it, and drop the
`obs-pickcapture\` folder into:

```
%PROGRAMDATA%\obs-studio\plugins\
```

The result should look like this; restart OBS and it loads:

```
%PROGRAMDATA%\obs-studio\plugins\obs-pickcapture\
    bin\64bit\obs-pickcapture.dll
    data\effects\rounded-corners.effect
    data\locale\*.ini
```

You can also build from source (see below) — the build script deploys to the same place.

> **Note**: OBS 32 on Windows scans `%PROGRAMDATA%` for user plugins, not the older
> `%APPDATA%`. Put it in the wrong place and OBS ignores it completely — not even a line
> in the log.

Requirements: Windows 10 1607+ (rounded corners need Windows 11), OBS Studio 32.2 or later (including 33.x).

---

## Building

You need Visual Studio 2022 or newer (with the C++ tools and CMake), git, and an
**installed copy of OBS Studio**. **You don't need to install Qt or build obs-studio
yourself** — the script downloads the development files it needs (Qt is about 1 GB).

```powershell
git clone https://github.com/FCL2025/OBS-PickCapture
cd OBS-PickCapture
.\tools\Build.ps1
```

`Build.ps1` handles the prerequisites automatically:

1. **`tools\Make-ObsLib.ps1`** — reads the export tables of the installed `obs.dll` and
   `obs-frontend-api.dll` with `dumpbin`, writes a `.def`, and produces an import library with `lib.exe`.
   The OBS installer ships no SDK, so this is the fastest way to get one.
2. Sparse-checks out just `libobs/` and `frontend/api/` from the matching obs-studio tag for headers (without
   building it)
3. **`tools\Get-Qt.ps1`** — downloads the same Qt development package that OBS release was built
   with and verifies its SHA256. Only the source toolbar dropdown uses it; at run time the
   plugin uses the Qt that ships with OBS, so nothing extra is distributed
4. cmake configure + build + deploy

Other useful commands:

```powershell
.\tools\Build.ps1 -Config Debug -NoDeploy      # build without deploying
.\tools\Build.ps1 -Clean                        # wipe the build directory and start over
.\tools\Check-Syntax.ps1 src\win\geometry.cpp   # single-file compile check (leaves build/ alone)
.\tools\Check-Locale.ps1                        # verify locale keys and placeholders
```

### Version matching

`Make-ObsLib.ps1` records the source OBS version in `third_party/obs-lib/obs-version.txt`,
and cmake prints it during configure. **Re-run `Build.ps1` after an OBS major upgrade** —
it regenerates the import library and fetches the matching headers.

---

## Troubleshooting

**"Pick Capture" isn't in the source list**

Check the DLL really is at `%PROGRAMDATA%\obs-studio\plugins\obs-pickcapture\bin\64bit\`.
Then check the OBS log (**Help → Log Files → View Current Log**) for this line:

```
[obs-pickcapture] loading v0.2.0 (built against libobs 32.2.2, running on OBS 32.2.2)
```

If it isn't there, the path is wrong — OBS 32 no longer scans the `%APPDATA%` location
older versions used.

**Blank or black picture**

Look for this line in the log; it tells you the crop that was actually computed:

```
[obs-pickcapture] first frame: region 213,208 1417x923 (offset 213,208 within the display) corners 8.0/8.0/8.0/8.0
```

- Line missing entirely → the area is invalid (zero width/height); pick again
- Line present but the picture is blank → the problem is in the display-capture layer;
  try switching "Capture method" to DXGI or WGC

**Picked a window but nothing shows**

Usually window matching failed. Switch "Window match priority" to **Class** or
**Executable** — browsers and editors change their titles constantly, so title matching
loses them as soon as you switch tabs.

**Corners aren't cut, or the wrong corners are**

The radius is **derived, not queried** (DWM has no API to read a window's corner radius).
Apps that turn rounding off themselves will be guessed wrong — set "Rounded corners" to
**Custom radius** and enter 0 for those.

---

## Diagnostic tools

`pickcapture-probe` is a standalone program (it doesn't link libobs) that checks the
geometry assumptions directly — useful when something is misaligned, the corners look
wrong, or the wrong display is being captured:

```powershell
cmake --build build --config RelWithDebInfo --target pickcapture-probe
.\build\RelWithDebInfo\pickcapture-probe.exe "Notepad"
```

It prints each display's `monitor_id` (compare it directly against the value a Display
Capture source has in your scene collection), the DWM frame vs `GetWindowRect` difference
for a given window, its DPI, the derived corner radius, and the OBS-format window string.

`picker-probe` runs the selection overlay **on its own, without OBS**, and verifies the
result with synthetic input — the overlay is the one part that can't be checked from the
OBS log:

```powershell
cmake --build build --config RelWithDebInfo --target picker-probe
$env:PATH = "C:\Program Files\obs-studio\bin\64bit;$env:PATH"   # needs obs.dll

.\build\RelWithDebInfo\picker-probe.exe                      # drive it by hand
.\build\RelWithDebInfo\picker-probe.exe --auto               # auto-drag a box, check the rect
.\build\RelWithDebInfo\picker-probe.exe --auto-window Notepad # auto-click a window, check frame + string
```

It has a 12-second watchdog, so a full-screen overlay can never get stuck on your desktop.

---

## How it works

```
obs_source "pick_capture"
   ├─ video_tick(): work out the target rect (physical screen pixels)
   │     window mode → DwmGetWindowAttribute(EXTENDED_FRAME_BOUNDS)
   │                 → apply insets / relative sub-rect → clamp to its display
   │                 → switch child source when the window changes display (250ms debounce)
   ├─ private child monitor_capture (shared per monitor_id + capture settings)
   └─ video_render(): gs_texrender(w,h) + a translated gs_ortho draws just that slice
                      → rounded-corners.effect applies a per-corner SDF mask
```

The trick is that the render target is only as big as the target region: with a translated
orthographic projection, whatever the child source draws outside it is clipped away for
free — no full-screen intermediate texture needed.

---

## Known limitations

- **The source toolbar dropdown relies on the internal layout of the OBS main window** (OBS offers no
  extension point there). If a future OBS changes it, the dropdown simply won't appear and one line is
  logged; everything else keeps working.
- A **window spanning two displays** is only captured from the primary one; the other half
  is empty.
- **One frame of edge tearing when dragging a window quickly**: the crop rect is sampled in
  `video_tick` while frames arrive asynchronously from DXGI/WGC, so they can't be perfectly
  synchronised.
- **Corner radii are derived, not queried** (see Troubleshooting).
- Windows only. The whole design depends on DWM, Win32 window enumeration and OBS's
  `monitor_capture`.

---

## License

This plugin links against libobs (GPL-2.0-or-later), so it should be distributed under a
compatible license. The repository has no license file yet — add a `LICENSE` before
publishing (GPL-2.0 is the convention for OBS plugins).
