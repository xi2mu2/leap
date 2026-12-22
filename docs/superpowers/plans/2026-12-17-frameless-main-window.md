# Frameless Main Window UI Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace leap's native main-window title bar and 58px vertical toolbar with a single 48px frameless command bar, move the document name/state into a 28px status bar, and keep formatting actions only in the floating editor.

**Architecture:** `QWindowKit::WidgetWindowAgent` makes the top-level `MainWindow` frameless and supplies native drag/resize/Snap-Layout hit testing. The 48px command bar is registered as the title bar; only its buttons are marked hit-test visible. `IconTextButton` becomes a horizontal `QToolButton` using theme tokens and DPI-aware SVG icons. The bottom status bar owns the file name, saved/unsaved state, zoom and view controls.

**Tech Stack:** Qt 6.5.3 Widgets, C++17, MinGW 11.2, QWindowKit 1.5.0 (Apache-2.0), CMake.

**Spec:** `docs/ui-preview/index.html` (approved main-window preview) and the dashboard/QWindowKit decisions recorded in this session.

## Global Constraints

- Qt 6.5.3 and MinGW 11.2 must keep building.
- Document formats, canvas node styling, undo commands and export behavior must not change.
- Only the main window gets a custom title bar in this pass; dialogs keep native frames.
- Top bar: 48px, 36px text buttons, 18px icons, 13px labels, no formatting buttons, no brand or file name.
- Bottom status bar: 28px; file name and saved state on the left, zoom/fit/minimap controls on the right.
- Window controls: minimize, maximize/restore, close at far right, 46×48px, separated from the app controls.
- Do not reintroduce native-title-bar DWM tricks on the main window.
- No existing user-facing text may be removed except the redundant top brand/file name.

## Review Focus

- Dragging must work only on blank parts of the 48px bar; every toolbar button must remain clickable after `WidgetWindowAgent::setTitleBar`.
- Removing the app icon must not remove the taskbar/Alt+Tab title; `setWindowTitle` stays intact.
- `AA_DontCreateNativeWidgetSiblings` must be set before `QApplication` exists.
- Every existing toolbar command must remain reachable after the format buttons leave the top bar.
- Theme switches must restyle the toolbar, menus, status bar, floating editor and plugin buttons without restarting.

---

### Task 1: Vendor QWindowKit 1.5.0 and wire the build

**Files:**
- Create: `libs/qwindowkit/` (source, license, CMake, qmsetup dependency; exclude `.git`, docs and examples)
- Modify: `CMakeLists.txt`
- Modify: `main.cpp`
- Modify: `THIRD-PARTY-LICENSES.md`

**Interfaces:**
- Consumes: Qt 6.5.3 Core/Gui/Widgets.
- Produces: CMake target `QWindowKit::Widgets`; application attribute `Qt::AA_DontCreateNativeWidgetSiblings` set before `QApplication`.

- [ ] Copy the pinned QWindowKit 1.5.0 source and qmsetup subtree into `libs/qwindowkit`; strip git metadata, examples and docs.
- [ ] Raise `cmake_minimum_required` to 3.19, force `QWINDOWKIT_BUILD_WIDGETS=ON`, `QWINDOWKIT_BUILD_QUICK=OFF`, `QWINDOWKIT_BUILD_EXAMPLES=OFF`, `QWINDOWKIT_BUILD_STATIC=ON`, `QWINDOWKIT_INSTALL=OFF`, then `add_subdirectory(libs/qwindowkit ... EXCLUDE_FROM_ALL)`.
- [ ] Link `leap` and `LEAP_MAIN_TEST_LINK_LIBS` with `QWindowKit::Widgets`.
- [ ] In `main.cpp`, call `QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings)` before constructing `QApplication`.
- [ ] Record QWindowKit/qmsetup licensing in `THIRD-PARTY-LICENSES.md`.
- [ ] Build `leap` and the test targets that reuse the main sources.

### Task 2: Shared icon helper and horizontal icon buttons

**Files:**
- Create: `UiIcon.h`, `UiIcon.cpp`
- Modify: `IconTextButton.h`, `IconTextButton.cpp`
- Modify: `LeapHostBridge.cpp`
- Modify: `FloatingEditToolbar.cpp`
- Modify: `leap.qrc`
- Add: `icons/fit.svg`, `icons/map.svg`

**Interfaces:**
- Produces: `UiIcon::icon(name, color, size)` / `UiIcon::iconFromFile(path, color, size)` returning DPI-aware `QIcon`s.
- Produces: `IconTextButton(const QString& iconName, const QString& text, QWidget* parent = nullptr)` with `setIconOnly(bool)`.
- Consumes: theme palette from `UiTheme::light()/dark()`.

- [ ] Implement SVG/file icon rendering at `size × devicePixelRatio` and replace the duplicated renderers in `IconTextButton` and `FloatingEditToolbar`.
- [ ] Convert `IconTextButton` from fixed 52×50 child-label buttons to horizontal `QToolButton`s (36px high, 18px icon, 13px text, padding/radius/hover/checked/disabled/focus states).
- [ ] Keep plugin icon-file support and set accessible names/tooltips; restore keyboard focus.
- [ ] Support an icon-only 32×32 mode while keeping the button's text for accessibility.
- [ ] Update plugin-sidebar and test call sites to the new constructor.
- [ ] Build and inspect a small UI screenshot before moving on.

### Task 3: Window controls and frameless main window

**Files:**
- Create: `WindowCaptionButton.h`, `WindowCaptionButton.cpp`
- Modify: `MainWindow.h`, `MainWindow.cpp`

**Interfaces:**
- Produces: `WindowCaptionButton` with minimize/maximize/close kinds, hover states and `setMaximized(bool)`.
- Produces: `QWK::WidgetWindowAgent* m_windowAgent`; members for the three caption buttons.

- [ ] Instantiate `WidgetWindowAgent` early in the `MainWindow` constructor and call `setup(this)`.
- [ ] Implement the three caption buttons (46×48, full bar height, red close hover, restore glyph when maximized).
- [ ] Connect minimize/maximize/close to `showMinimized()`, maximize/restore toggling and `close()`.
- [ ] After building the top bar, call `setTitleBar(m_toolbar)`, `setHitTestVisible` for every interactive toolbar button, and `setSystemButton` for the caption buttons.
- [ ] Update the maximize icon on `WindowStateChange`.
- [ ] Remove the main-window native DWM dark-titlebar call; leave dialog handling alone.

### Task 4: Single-row command bar

**Files:**
- Modify: `MainWindow.cpp`, `MainWindow.h`

**Interfaces:**
- Consumes: `IconTextButton`, `WindowCaptionButton`, `m_windowAgent`.

- [ ] Set the toolbar to 48px with the layout `file ▾, save | undo, redo | image, formula, sibling, child | summary, link | plug/help/settings | separator | captions`.
- [ ] Remove the brand button, modified dot, document title, top edit buttons and their plumbing.
- [ ] Make plug/help/settings icon-only; keep plugin toggle state/hidden-when-no-plugins behavior.
- [ ] Keep a stretch spacer of at least 64px as the drag area at 1400px.
- [ ] Make file menus and separators theme-aware in dark mode.

### Task 5: Status bar with file state and view controls

**Files:**
- Modify: `MainWindow.h`, `MainWindow.cpp`, `MindMapView.h`, `MindMapView.cpp`

**Interfaces:**
- Produces: `setupStatusBar()`, `updateDocumentStatus()`, `updateMiniMapToggleState()`.
- Consumes: `MindMapView::zoomPercent()`, `setZoomPercent()`, `fitToWindow()`, `reloadMiniMapSettings()`, `zoomChanged`.

- [ ] Add a 28px status bar below the canvas.
- [ ] Show the current file name (elided, full path in tooltip), saved/unsaved state, and update it from `updateTitle()` and `QUndoStack::cleanChanged`.
- [ ] Move the zoom percentage into the status bar; add −/+ buttons (10% step), `fitToWindow()`, and a checked minimap toggle.
- [ ] Persist minimap mode using `minimapMode`, remembering the last non-off mode; sync the toggle after settings changes.
- [ ] Remove the floating zoom label and its right-bottom positioning code (the old overlap with the minimap).

### Task 6: Formatting only in the floating editor

**Files:**
- Modify: `FloatingEditToolbar.h`, `FloatingEditToolbar.cpp`, `MainWindow.cpp`, `MainWindow.h`

- [ ] Add a `doneRequested()` signal and a primary done button to `FloatingEditToolbar`.
- [ ] In `MainWindow`, stop creating/updating the top bold/italic/underline/color/highlight/alignment/done controls; connect the floating done signal to finish editing.
- [ ] Keep all existing format actions and shortcuts working through the floating bar.
- [ ] Sync highlight-color changes to the floating bar only.
- [ ] Simplify `updateEditButtonsVisibility()` to update the floating bar visibility/position.

### Task 7: Plugin sidebar and theme adaptation

**Files:**
- Modify: `MainWindow.cpp`, `MainWindow.h`, `LeapHostBridge.cpp`

- [ ] Widen the plugin sidebar to 148px and use horizontal icon+text plugin items.
- [ ] Apply the same theme tokens to sidebar background/border/group labels.
- [ ] Keep plugin loading, button visibility and shortcut behavior intact.

### Task 8: Verification

- [ ] Configure a clean build with the bundled QWindowKit and build `leap`.
- [ ] Build the test suite targets that reuse `MainWindow` sources.
- [ ] Launch `leap` with a sample document, verify the window opens frameless, title-bar drag works, the 8 resize edges/corners work, caption buttons work, and dark/light switches repaint.
- [ ] Confirm no top format buttons remain and all format functions are reachable from the floating toolbar.
- [ ] Capture a 1400×900/150% DPI screenshot for comparison with `docs/ui-preview/leap-main-light.png`.
- [ ] Report any failure that requires manual follow-up; do not call the task finished until verified.
