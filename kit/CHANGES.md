# Changes to Blood's UI kit

The shared kit uses Blood's `ui` and `ui.app` from 0.0.20, and `ui.web` from 0.0.19 (MIT, see `LICENSE`). Built with 0.0.23. The kit provides the Linux shell and Android host. Desktop apps link `nako-renderer` through the platform packages in the parent workspace.

- `ui/text/sizes.blood` is new: text sizes and line breaks from a table of character widths that the host measures.
- `web/surface.blood` lays text out with those sizes.
- `web/js/render.js` uses Inter, sits text on the baseline CSS would use, and draws four marks that aren't text: pictures with fallbacks, lines, icons and shimmering bars.
- `web/js/host.js` takes the module from the app, draws again when asked, and can call a press off.
- `web/js/window.js` hands out the module's exports. It and `render.js` are served as `blood-window.js` and `blood-render.js`.
- Each `package.blood` drops the hosts and tests that aren't here.
- `web/surface.blood`, `web/js/window.js` and `web/js/host.js` give a field's input the room its style leaves beside the text.
- `web/js/render.js` decodes pictures before they are drawn, and lets a host load one ahead of time.
- `web/js/render.js` takes the color of loading bars from the app, and can fill a picture's shape with one color.
- `ui/linux/`: the right and middle mouse buttons reach the app on Wayland and X11, not only the left one.
- Files dragged from another app: `Window.file_drag` says where they are and `Window.take_drop` hands over the list they leave, on Wayland and X11 (`ui/window/core.blood`, `ui/host/abi.blood`, `ui/ui_host_abi_gen.h`, `ui/linux/`).
- Windows without the system frame: `WindowKind.Standard` and `SurfaceMode.Standard` take `frame`, `Window.act` minimizes, maximizes, moves and resizes, and `Window.state` says how the window stands (`app/spec.blood`, `ui/window/core.blood`, `ui/host/abi.blood`, `ui/ui_host_abi.h`, `ui/ui_host_abi_gen.h`, `ui/linux/`).
- `ui/linux/`: the pointer entering or leaving the window counts as movement, so hover follows it.
- `Window.raise` brings the window forward, with xdg-activation on Wayland and `_NET_ACTIVE_WINDOW` on X11 (`ui/window/core.blood`, `ui/host/abi.blood`, `ui/ui_host_abi_gen.h`, `ui/linux/`).
- Wasm builds: `ui.live_relayout_fn` gives no resize callback there, since Wasm can't link that function's address as data (`ui/window/shell.blood`, `app/runner.blood`).
- `Window.take_pinch` reads a trackpad pinch, on Wayland only, through `pointer-gestures-unstable-v1` (`ui/window/core.blood`, `ui/host/abi.blood`, `ui/ui_host_abi_gen.h`, `ui/linux/`).
- `Scene.hold_end` keeps a scroll at its end through the next layout, and `Scene.hold_place` keeps what it shows in place when something above changes. That layout also brings back any scroll left past its end. All of it happens before the frame is drawn (`ui/routing/routes.blood`, `ui/routing/ephemera.blood`, `ui/step.blood`).
- `ui/ios/surface.blood` leaves scroll bounds to layout so a rebuild no longer cuts a glide short or encodes the frame twice.
- Keyboard focus: `Style.focus_look` picks a blue ring, the ring with a fill, a gray button ring or a fill alone, in the Rust app's sizes and colors. The focused control draws it without `focus_for`, a row with an `on_click` can have one, and a text field has none (`ui/slab/slab.blood`, `ui/gpu/encode.blood`, `ui/routing/projection.blood`, `ui/inspect/layout_lint.blood`).
- Tab order: `Style.tab_stop` puts a control last or leaves it out, and a node with only `on_input` is no stop unless it asks to be (`ui/slab/slab.blood`, `ui/routing/routes.blood`, `ui/step.blood`, `ui/window/reserve.blood`). `FocusLook.Edge` gives such a node the blue ring (`ui/routing/projection.blood`).
- `ui/android/` is a window for Android that draws with the renderer in `ui/linux/`. For it, `ui_gpu_set_window` moves the renderer to another window or takes it off the screen, and the renderer can be given its size in pixels (`ui/linux/ui_linux.h`, `ui/linux/wgpu_linux.c`).
- The editor reads document text and revisions through the public accessors from Blood 0.0.23 (`doc/contract.blood`, `ui/editor.blood`, `ui/routing/ephemera.blood`).
- Color emoji on Linux: runs draw emoji with the system's color font into a sheet of their own, and measure them by the same rules. Without such a font they stay ordinary text (`ui/linux/emoji_linux.h`, `ui/linux/text_linux.c`, `ui/linux/wgpu_linux.c`, `ui/linux/ui_linux.h`, `ui/linux/shaders.wgsl.inc`).
- The wgpu backend keeps its picture and draws only what changed. What a scroll only moved is copied to its new place (`ui/ui_damage.h`, `ui/linux/wgpu_linux.c`). For that, scrolled content is shown on whole pixels, and text that moved by whole pixels isn't loosened (`ui/routing/projection.blood`, `ui/routing/ephemera.blood`, `ui/window/core.blood`, `app/runner.blood`).
- `ui/linux/`: shaped and measured lines are remembered, and the shell limits frame rate on CPU fallback (`ui/linux/text_linux.c`, `ui/linux/wgpu_linux.c`, `ui/linux/shell_linux.c`).
- `Runner.focused` says whether a window has the keyboard without asking the desktop about its display (`app/runner.blood`).
- `ui/gpu/abi.blood` exposes `text_run_is_wrapped` for hosts using the 0.0.22 text interface. `ui/a11y.blood` exposes the label bytes to consumers on 0.0.23.
- Functions that call the window or text host no longer impose a zero-allocation budget on the host. The Windows implementation allocates while measuring text. Pure layout and rendering functions keep their budgets.
- `Runner.next` tells `update` which window a message came from, so windows can keep state of their own (`app/runner.blood`).
- `ui/package.blood` and `ui/linux/`: desktop builds use `native_linux.c` instead of wgpu. It shapes text, sends a frame to `linux_host`, and copies CPU fallback pixels to XCB or Wayland shared memory. The shell passes its X11 depth and Wayland shared memory handle and advertises triangles without wgpu. The PNG and text measurement helpers in `wgpu_linux.c` are shared with Android. Layout and text measurement can link without `linux_host`; opening a window requires all of its callbacks.
