[简体中文](README.md) | English

# TaskbarPopup

A Windows 10/11 taskbar enhancement. Hide the system taskbar when a window is maximized and hold **Win** to open a liquid-glass mini taskbar. Unzip and run the single EXE.

![TaskbarPopup demo showing the bottom mini taskbar, all three bars, and F2 edit mode](docs/demo/en/current.png)

[Download for x64 or ARM64](../../releases)

## Quick start

Download the ZIP for your architecture from Releases, extract it, and run `TaskbarPopup.exe`. Click the blue up-arrow in the system tray to open the mini taskbar, or right-click it for Settings.

Hold **Win** to open or close the mini taskbar. The default hold time is 1 second and can be changed in Settings. Tap **Win** to open Start. When the system taskbar is hidden, a one-row mini taskbar can open and close alongside Start.

## Features

### Maximized windows and taskbar hiding

When a window is maximized, the taskbar slides away so the window can fill the screen. Restore, minimize, or close the window to bring the taskbar back. Desktop icons keep their positions. **Always hide taskbar** is off by default. Turn it on to hide the taskbar on the desktop too.

Right-click an app icon and select **Don't hide taskbar when maximized** to make an exception. If you turn off **Hide taskbar when maximized or fullscreen**, that menu item becomes **Hide taskbar when maximized** and only the selected apps trigger hiding.

You can also open the mini taskbar by resting the pointer on an enabled screen edge while the system taskbar is hidden. Move away before clicking or typing to close that bar. When an app flashes its taskbar icon, an orange alert appears at the bottom edge and on its mini taskbar icon.

### Apps and windows

Pinned apps join the window list when opened and return to their pinned positions when the last window closes. Multiple windows from the same app share a stacked icon by default. Hover or click to see thumbnails, hover a thumbnail for a larger preview, and click it to switch windows or its **×** to close the window. Under **Mini taskbar → Windows & search**, you can turn off grouping and set the preview delay from 0 to 1,500 ms.

| Action | Result |
| --- | --- |
| Click an app icon | Launch the app or switch windows. Click an active window's icon to minimize it |
| **Shift** + click | Open another window |
| Drag a running window icon | Drop on another window to reorder open windows or whole stacks for this session. Drop on another display to move the window represented by the icon |
| Scroll over an app icon | Switch between windows of the same app. Scroll over the thumbnails to change preview pages |
| Right-click a window → Snap to area | Choose halves, corners, thirds, fourths, or a custom split. For a stack, select a window under **Window actions** first |
| Hold **Shift** and drag a window icon | Choose a layout at the top of the target display. Release to snap or press **Esc** to cancel |
| Right-click a window → Always on top / Window opacity | Toggle the topmost state or choose 100%, 85%, 70%, or 50% opacity. Apps that manage their own layered windows may reject opacity changes |
| Middle-click or **Delete** | Close a window. For stacked icons, first choose which window to close |
| Arrow keys or **Tab**, then **Enter** | Select and open. On a stack, choose a window by title |
| Start typing | Search windows, pinned apps, and Start menu programs. Press **Enter** to open |
| Right-click an app icon | Open recent files, a new window, the file location, or other actions. Right-click Start for Win+X |
| **Esc** | Clear the search, then close the mini taskbar on the next press |

**Search** supports initials, full pinyin, and partial matches. Try `wx` or `weixin` for 微信, `jisuanqi` for 计算器, `vsc` for Visual Studio Code, or `chrm` for Chrome. Use `weixinwork` for a mixed title like 微信 Work. Full pinyin uses the Windows ICU transliterator. Systems without it retain initials and full pinyin for selected common names. Some characters have multiple readings.

Type a settings name such as **Sound settings** or **Bluetooth settings** to open Windows Settings. Type `=2*(3+4)` to calculate and press **Enter** to copy the answer. Among similar matches, the mini taskbar favors recent and frequent choices. Turn off this preference or clear its history under **Mini taskbar → Windows & search**.

### Enhancements

Open **Enhancements** from the TaskbarPopup tray menu or **Mini taskbar → Windows & search**.

- **Window placement** offers optional edge previews. Drag to a side for a half, a corner for a quarter, or the top or bottom edge for a third. The left side of a custom split can take 20% to 80%. Position memory is off by default. When enabled, it restores the first eligible resizable window of a returning app to its previous display and relative position. Windows already open at startup or resume stay in place.
- **Search aliases** take one line each, such as `np=Notepad`. A complete alias expands into a search term. Optionally include the latest 80 Windows Recent shortcuts and the Desktop, Documents, Downloads, Pictures, Music, and Videos folders. This option is off by default.
- **Icons and animation** use a line for the foreground window, a dot for background windows, and a hollow ring when all windows are minimized. A red badge can indicate a flashing app. Enable nearby icon magnification, accent color from the active app, or reduced effects on battery power. Adjust speed, bounce, and fade independently. A manual accent color takes precedence.

Double-click a small floating window or use a custom hotkey to keep it visible when switching to a fullscreen window. Settings can also keep pinned windows above all other windows.

### Tray icons and system controls

- **Tray icons** are stacked four at a time by default. Use the wheel or arrow keys to change pages, or choose **In a row** under **Status & controls → Tray icons**. Right-click an icon to open its app's tray menu.
- **Tray manager** lists icons from the Windows tray overflow. Pin favorites to the front, show only pinned icons, or restore individual icons under **Hidden**. **Icons per row** accepts auto or a limit from 1 to 16, subject to the space available.
- Choose **…** beside an icon to rename it, assign a group, enable change alerts, or exempt it from folding. Drop an icon on another group to join it. Pinned and unpinned icons remain separate. Alerts compare the icon and tooltip snapshots available from Windows. They can be delayed and do not give unread counts.
- Set **Fold unused icons** in **Enhancements** to the number of days since last use in the mini taskbar. Zero disables folding. Pinned and exempt icons stay visible. Restore folded icons in **Tray manager → Folded**.
- **Reorder or hide** an icon by holding it for about 0.2 seconds and dragging. Drop it on another icon in the same group to reorder pinned or unpinned icons separately. Scroll while dragging to change pages. Press **Esc** to cancel. Drop outside all bars to hide an icon and use **Ctrl+Z** to undo in reverse order. Multiple instances are managed separately. Only icons with stable identifiers keep their preferences across app restarts.
- **Volume and brightness** adjust by dragging or scrolling. Right-click volume to choose an output device. Both sliders support a capsule style.
- **Wi-Fi and Bluetooth** toggle on click and open their network or device lists on right-click. Click media artwork for playback controls or click the input indicator to switch input mode. The mini taskbar can also show the clock and battery status.

## Layout and editing

Under **Size & position**, choose the bottom, either side, or multiple bars. When switching from the original layout to **All three**, the bottom shows Start and app windows, the left shows hidden tray icons, and the right shows media, input, the clock, and system controls. Each bar saves its own position, layout, and corner radius.

Press **F2** while the mini taskbar is open, or choose **Edit** under **Size & position**. Changes preview immediately.

- Drag modules within or between bars. A dashed outline shows the drop position. The module returns to its original spot if the destination is outside a bar, too small, or already contains the same module.
- Drag a module's corner handles to resize it or double-click to reset it. Drag a bar edge to scale or resize its layout, or drag empty space to move the bar along the screen edge.
- Hold **Ctrl** while scrolling to resize a module, change icon spacing, or scale the layout, depending on where the pointer is.
- Right-click a bar to show or hide modules, remember or restore its layout, or reset its layout or position.
- **Enter** or **F2** saves. **Ctrl+Z** undoes the last change. **Esc** cancels a drag or discards the edits when no drag is active.

## Settings and multiple displays

- **Appearance** offers liquid glass or Windows 11 acrylic, with system, light, or dark themes. Adjust corners, transparency, accent color, icon size, and spacing. The interface language is also under **Appearance**.
- **Presets & backup** saves up to eight appearance presets and can import or export all settings.
- **Hotkeys** can open Settings, toggle all bars or one edge, pin a small window, move a window, or open on the next display. Use combinations, single keys, or mouse buttons. Hotkeys are unset by default.
- **Displays** controls which displays hide their taskbars and which windows the mini taskbar shows. The mini taskbar follows the mouse by default, or can follow the active window. Right-click a window icon to move it to another display.
- **Per-display placement** can be enabled under **Size & position**. Position and alignment apply to the display that hosts the Settings window.

Settings are saved automatically in `%APPDATA%\TaskbarPopup\settings.ini`. Search terms are never written to settings. Usage history, window positions, and tray activity times stay on this PC. Settings exports include custom aliases, tray labels, and groups. Press **Ctrl+Tab** to change categories or **PgUp / PgDn** to switch tabs within a category. Automatic update checks are off by default. When enabled, they check daily and notify you of new releases.

## Compatibility and troubleshooting

- **Edge and Chrome** use Windows auto-hide when maximized. This can affect taskbars on other displays and leave a thin line at the bottom.
- **Elevated apps and games.** If holding Win has no effect, choose **Run as administrator** from the tray menu. For games in exclusive fullscreen, use borderless windowed mode.
- **Hardware and OS support.** External display brightness requires DDC/CI. Wi-Fi and Bluetooth controls depend on the available hardware. Live glass backgrounds require Windows 10 version 2004 or later.
- **Media and input mode.** Playback controls rely on media information from Windows. Some third-party IMEs require their own shortcut to switch input modes.
- **Missing taskbar.** If the taskbar is missing after a forced exit, start TaskbarPopup again.

Open **Performance** from the tray menu to see the latest first frame for each bar, search processing time, CPU use while hidden and open, memory, handles, and background refresh counts. CPU percentages are relative to one logical processor. To report an issue, reproduce it and choose **Copy diagnostic summary**. For more detail, turn on **Record diagnostic log**, reproduce the issue, and choose **Open diagnostic log folder** to find `debug.log`.

## Build from source

Requires C++17. Build with Visual Studio 2022 from the repository root.

```sh
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

- For **ARM64**, use `-A ARM64`.
- With **MSYS2 / MinGW-w64**, run `cmake -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release`, then `cmake --build build`.
- To cross-compile on **Linux**, run `sh build-mingw.sh` (requires `g++-mingw-w64-x86-64-posix`). For ARM64, use `TARGET_ARCH=arm64 sh build-mingw.sh` (requires `llvm-mingw`).

See [main.cpp](src/main.cpp) for startup and settings storage, [fullscreen.cpp](src/fullscreen.cpp) for taskbar hiding, and [popup.cpp](src/popup.cpp) and [settings_dialog.cpp](src/settings_dialog.cpp) for the mini taskbar and Settings.

[Windows regression checks (Chinese)](docs/release-checks.md) · [GNU AGPL-3.0](LICENSE)
