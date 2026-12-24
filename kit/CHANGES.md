# Changes to Blood's UI kit

A copy of `ui`, `ui.web` and the packages they need, from Blood 0.0.19 (MIT, see `LICENSE`). The macOS, Windows, iOS and Android hosts and Blood's own tests are left out. Changed since:

- `ui/text/sizes.blood` is new: text sizes and line breaks from a table of character widths that the host measures.
- `web/surface.blood` lays text out with those sizes.
- `web/js/render.js` uses Inter, sits text on the baseline CSS would use, and draws four marks that aren't text: pictures with fallbacks, lines, icons and shimmering bars.
- `web/js/host.js` takes the module from the app, draws again when asked, and can call a press off.
- `web/js/window.js` hands out the module's exports. It and `render.js` are served as `blood-window.js` and `blood-render.js`.
- `ui/package.blood` names the Linux libraries, and `ui/linux/ui_linux.h` no longer does it with inline assembly, which Blood 0.0.19 refuses to build.
- Each `package.blood` drops the hosts and tests that aren't here.
- `web/surface.blood`, `web/js/window.js` and `web/js/host.js` give a field's input the room its style leaves beside the text.
- `web/js/render.js` decodes pictures before they are drawn, and lets a host load one ahead of time.
- `web/js/render.js` takes the color of loading bars from the app, and can fill a picture's shape with one color.
