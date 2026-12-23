# Changes to Blood's UI kit

A copy of `ui`, `ui.web` and the packages they need, from Blood 0.0.19 (MIT, see `LICENSE`). Native hosts and Blood's own tests are left out. Changed since:

- `ui/text/sizes.blood` is new: text sizes and line breaks from a table of character widths that the host measures.
- `web/surface.blood` lays text out with those sizes.
- `web/js/render.js` uses Inter, sits text on the baseline CSS would use, and draws four marks that aren't text: pictures with fallbacks, lines, icons and shimmering bars.
- Each `package.blood` drops the native libraries and the tests that aren't here.
