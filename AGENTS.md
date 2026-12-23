# Working on Nako Blood UI

This repository is public. Never commit an app's names, figures, screenshots, secrets or local paths. Sample data is made up.

- `ui` works on every target. It must not use `ui.web`, `ui.app` or any other host package. `scripts/check.sh` fails if it does. Put what a target supplies in that target's package.
- A component takes its data, look and messages as inputs. It knows nothing about the app.
- It owns its layout, hover, focus and screen reader words, and draws itself when `is_loading` is set.
- Add a component only when an app uses it. Show it in `gallery`, and test what it works out, such as positions, order or parsing.
- Draw with `Paper`. A new kind of mark needs a version drawn with the kit, not only one in `kit/web/js/render.js`.
- Keep changes to `kit` small and list each in `kit/CHANGES.md`.
- Say a target works only after running it there.
- Run `scripts/check.sh` before committing.
