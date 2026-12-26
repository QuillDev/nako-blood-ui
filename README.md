# Nako UI

Components for Blood apps, black and white, drawn by the app itself. The same component code runs in a browser and in a native window.

[![The gallery in light and dark mode, with the accent color changing](docs/gifs/gallery.gif)](https://quilldev.github.io/nako-ui/gallery/)

[Open the gallery](https://quilldev.github.io/nako-ui/gallery/) · [Open the example app](https://quilldev.github.io/nako-ui/example/)

<details>
<summary>See each component</summary>

**Buttons**

![Buttons](docs/gifs/buttons.gif)

**Segments and navs**

![Segments and navs](docs/gifs/segments-and-navs.gif)

**Fields**

![Fields](docs/gifs/fields.gif)

**Dropdown and searchable list**

![Dropdown and searchable list](docs/gifs/dropdown-and-list.gif)

**Data grid**

![Data grid](docs/gifs/data-grid.gif)

**Line chart**

![Line chart](docs/gifs/line-chart.gif)

**Detail card**

![Detail card](docs/gifs/detail-card.gif)

**Dialog**

![Dialog](docs/gifs/dialog.gif)

**Drawer**

![Drawer](docs/gifs/drawer.gif)

**Sidebar**

![Sidebar](docs/gifs/sidebar.gif)

**Tooltip**

![Tooltip](docs/gifs/tooltip.gif)

**Loading**

![Loading](docs/gifs/loading.gif)

</details>

- `ui`: the components: buttons, segments, navs, fields, dropdown, searchable list, data grid, line charts, detail card, dialog, drawer, sidebar, tooltip, scrolling, rows and columns. Each can draw itself while it loads.
- `web`: the browser host: keys, clipboard, touch, links and downloads
- `desktop`: what a native window supplies
- `gallery`: every component with made-up data, shared by `gallery-web`, `gallery-native` and the older Linux `gallery-desktop`
- `renderer`: [nako-renderer](https://github.com/QuillDev/nako-renderer), the window, input and drawing backend for `gallery-native`
- `example`: a small browser app that splits a bill
- `kit`: a copy of Blood's UI kit, changed as listed in `kit/CHANGES.md`

## Targets

| Target | State |
|---|---|
| Browser (Wasm) | Used by a real app, tested in Chrome only |
| macOS | Native gallery tested on Apple silicon with Metal |
| Linux | Native gallery tested on X11 with software Vulkan (Mesa lavapipe) |
| Windows | Win32 gallery tested under Wine with lavapipe, not on a Windows machine |
| Android | The native window is in `kit/ui/android`. The app provides its platform bridge. |
| iOS | Not tested. |

## Use it

For native apps, pin this repository as a submodule and include `nako-ui/kit/*` and `nako-ui/ui` in `workspace.blood`. On Windows also include `nako-renderer/host` and its dependencies from [the Windows host](https://github.com/QuillDev/nako-renderer), not its example kit. Native host calls need workspace access to `std.Unsafe`.

`nako.ui` includes retained controls for `ui.View` alongside `Paper`: actions, icon buttons, menu items, popups, sliders, scroll bars, title bars and resize grips. `file_paths` reads a dropped file list. See `gallery/controls.blood` for the same controls in a browser and a native window.

Built with Blood 0.0.23. For a browser app, put this in `package.blood` with a full commit hash, then run `blood pkg lock`:

```blood
deps: [
    Dep { name: "nako.ui", source: .Git { url: "https://github.com/QuillDev/nako-ui.git", rev: "COMMIT", path: "ui" }, allow_ffi: true }
    Dep { name: "nako.web", source: .Git { url: "https://github.com/QuillDev/nako-ui.git", rev: "COMMIT", path: "web" } }
    Dep { name: "ui", source: .Git { url: "https://github.com/QuillDev/nako-ui.git", rev: "COMMIT", path: "kit/ui" }, allow_ffi: true, allow_callbacks: ["blood_ui_live_relayout_cb"] }
    Dep { name: "ui.web", source: .Git { url: "https://github.com/QuillDev/nako-ui.git", rev: "COMMIT", path: "kit/web" }, allow_ffi: true }
]
```

An app that only lists `nako.ui` needs grants for the kit instead:

```blood
grants: [
    Grant { via: ["nako.ui", "ui"], allow_ffi: true, allow_callbacks: ["blood_ui_live_relayout_cb"] }
]
```

Draw into a `Paper` and hand it to the kit:

```blood
let row = nako.ui.Row { at: nako.ui.spot(24.0, 24.0, 400.0, 36.0) }
paper.button(row.next(110.0), nako.ui.Button { label: "Save", kind: .Main }, Msg.Save)
```

`example/app.blood` is a whole app in one file, and `gallery/gallery.blood` shows every component in use.

## Work on it

From the repository root with Blood 0.0.23, set up the workspace before checking or building any target:

```sh
git submodule update --init renderer
blood pkg fetch
scripts/check.sh
```

To run the same gallery on macOS, Linux or Windows (use `gallery-run.exe` on Windows):

```sh
blood build gallery.native.main -o gallery-run
./gallery-run
./gallery-run --check
```

Run from the root so the gallery can read `gallery-native/inter.png`. This glyph mask comes from [Inter](web/page/inter-LICENSE.txt) and covers printable ASCII, × and … . Other characters display as `?`. The gallery has no full input method editor. Pictures show initials, loading bars don't shimmer, and clipboard, links and downloads aren't connected.

`--check` presents one frame at 1× and requires shapes, strokes, glyphs and the expected backend (Metal or Vulkan). It fails on renderer CPU fallback. A software Vulkan driver passes, so this doesn't prove hardware acceleration.

To try the browser apps:

```sh
scripts/build-web.sh gallery-web build/web/gallery
scripts/build-web.sh example build/web/example
python3 -m http.server --bind 127.0.0.1 --directory build/web 8000
```

The font in `web/page` is Inter with fixed-width figures, under the SIL Open Font License beside it. The older Linux desktop gallery needs clang, wgpu-native, HarfBuzz, FreeType, Fontconfig, Wayland, XCB, xkbcommon and D-Bus:

```sh
blood build gallery.desktop.main -o build/gallery-desktop
scripts/desktop-shots.sh   # runs it on a spare X display and saves pictures in build/
```
