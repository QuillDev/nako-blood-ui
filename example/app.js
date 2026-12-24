// What the browser files need to know about an app: its module, where it keeps work, and how it starts.
export const app = {
  wasm: fetch(new URL('./app.wasm', import.meta.url)).then(async answer => {
    if (!answer.ok) throw Error("Couldn't load. Refresh to try again.")
    return new Uint8Array(await answer.arrayBuffer())
  }),
  keep: 'nako-blood-ui',
  start() {},
}
