// Blood's window, given the browser's own text sizes when it opens.
import { openWindow as open } from './blood-window.js'
import { connect } from './input.js'
export * from './blood-window.js'

/** How wide each printable ASCII character is at 1 px, for each weight. Measured large, where rounding doesn't show. */
function textWidths() {
  const ink = document.createElement('canvas').getContext('2d')
  return Float32Array.from([400, 500, 600, 700].flatMap(weight => {
    ink.font = `${weight} 100px "Inter Variable",system-ui,sans-serif`
    return Array.from({ length: 95 }, (_, index) => ink.measureText(String.fromCharCode(32 + index)).width / 100)
  }))
}

export async function openWindow(...args) {
  const own = await open(...args)
  const { exports: e, handle } = own
  const widths = textWidths()
  const at = e.blood_alloc(widths.byteLength, 16) >>> 0
  new Float32Array(e.memory.buffer, at, widths.length).set(widths)
  e.nako_text(handle, at, widths.length)
  e.blood_free(at, widths.byteLength)
  const { begin, serve } = connect(e, handle)
  // A press or an edit can leave something for the browser to do.
  for (const name of ['step', 'edit']) {
    const run = own[name]
    own[name] = (...args) => { const result = run(...args); queueMicrotask(serve); return result }
  }
  // The host listens for events right after this returns, so the figures are read on the next turn.
  setTimeout(() => begin().catch(problem => Object.assign(document.getElementById('error'), { hidden: false, textContent: problem.message })))
  return own
}
