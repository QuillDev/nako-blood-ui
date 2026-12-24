// Passes the browser's events to Blood, and does what Blood asks of the browser. No page logic lives here.
import { app } from './app.js'
import { picture } from './blood-render.js'

const KIND = { key: 1, wheel: 2, down: 3, move: 4, up: 5, copy: 6, paste: 7, reply: 8, address: 9, focus: 10, run: 11, id: 12, size: 13, cut: 14, leave: 15, hint: 16, soon: 17, prepare: 18, prepared: 19, theme: 20, remembered: 21 }
const encoder = new TextEncoder(), decoder = new TextDecoder()

export function connect(e, handle) {
  const put = (bytes, use) => {
    const at = e.blood_alloc(Math.max(bytes.length, 1), 16) >>> 0
    new Uint8Array(e.memory.buffer, at, bytes.length).set(bytes)
    try { return use(at) } finally { e.blood_free(at, Math.max(bytes.length, 1)) }
  }
  const address = () => location.pathname + location.hash
  const wake = () => dispatchEvent(new Event('nako-wake'))
  const tell = (kind, mods = 0, a = 0, b = 0, c = 0, d = 0, text = '') => {
    const bytes = encoder.encode(text)
    return e.nako_event ? put(bytes, at => e.nako_event(handle, kind, mods, a, b, c, d, at, bytes.length)) : 0
  }
  const isMac = /Mac|iPhone|iPad/.test(navigator.userAgent)
  const mods = v => (v.ctrlKey || v.metaKey ? 1 : 0) | (v.shiftKey ? 2 : 0) | (v.altKey ? 4 : 0) | ((isMac ? v.metaKey : v.ctrlKey) ? 8 : 0)

  /** Runs what Blood asked for. Returns text for the clipboard, when a copy was among it. */
  function serve() {
    const length = e.nako_asks(handle, 0, 0) >>> 0
    if (!length) return undefined
    const at = e.blood_alloc(length, 16) >>> 0
    e.nako_asks(handle, at, length)
    const asks = JSON.parse(decoder.decode(new Uint8Array(e.memory.buffer, at, length)))
    e.blood_free(at, length)
    let copied
    for (const { kind, tag, method, at: where, body } of asks) {
      if (kind === 'fetch') void send(tag, method, where, body)
      else if (kind === 'go' && address() !== where) history.pushState(null, '', where)
      else if (kind === 'replace' && address() !== where) history.replaceState(null, '', where)
      else if (kind === 'back') history.back()
      else if (kind === 'copy') copied = body
      else if (kind === 'keep') { sessionStorage.setItem(app.keep, body); localStorage.setItem(app.keep, body) }
      else if (kind === 'leave') { sessionStorage.removeItem(app.keep); localStorage.removeItem(app.keep); location.assign(where) }
      else if (kind === 'download') save(where, body)
      else if (kind === 'run') rerun(body)
      else if (kind === 'hint') { clearTimeout(hinting); if (where) hinting = setTimeout(() => { if (tell(KIND.hint)) done() }, 500) }
      else if (kind === 'link') cover(where, body)
      else if (kind === 'say') say(body)
      else if (kind === 'cursor') document.getElementById('surface').style.cursor = where
      else if (kind === 'again') again()
      else if (kind === 'theme') { wear(where); try { localStorage.setItem(themeKey, where) } catch {} }
      else if (kind === 'remember') { try { localStorage.setItem(viewKey, body) } catch {} }
      else if (kind === 'soon') requestAnimationFrame(() => setTimeout(() => { tell(KIND.soon, 0, Number(tag)); done() }))
      else if (kind === 'prepare') idle(() => { tell(KIND.prepare, 0, Number(tag)); serve() })
      else if (kind === 'warm') warm(Number(tag), JSON.parse(body))
      else if (kind === 'focus' && body === 'now') { const field = fieldNamed(where); field?.focus({ preventScroll: true }); field?.select() }
      else if (kind === 'focus') setTimeout(() => fieldNamed(where)?.focus({ preventScroll: true }))
      else if (kind === 'blur') document.activeElement?.blur()
    }
    return copied
  }
  const idle = work => globalThis.requestIdleCallback ? requestIdleCallback(work, { timeout: 1000 }) : setTimeout(() => work({ timeRemaining: () => 8 }), 30)
  /** The first time words are drawn takes several times as long as the next, so they are drawn once out of sight. */
  let spare = null
  const warmed = new Set()
  function warm(tag, words) {
    if (!spare) {
      spare = document.createElement('canvas').getContext('2d')
      spare.canvas.width = 1024
      spare.canvas.height = 256
    }
    const left = words.filter(({ text, size, face }) => {
      const mark = text.charCodeAt(0)
      if (mark === 0xe000) for (const one of text.slice(1).split('|').slice(0, -1)) picture(one.replace(/^(circle|ink):/, ''))
      const name = `${face} ${size} ${text}`
      if ((mark >= 0xe000 && mark <= 0xe003) || warmed.has(name)) return false
      return warmed.add(name)
    })
    const step = deadline => {
      do {
        const one = left.pop()
        if (!one) break
        spare.font = `${[400, 500, 600, 700][one.face] ?? 400} ${one.size}px "Inter Variable",sans-serif`
        spare.fillText(one.text, 4, 128)
      } while (deadline.timeRemaining() > 2)
      if (left.length) return idle(step)
      tell(KIND.prepared, 0, tag)
      serve()
    }
    idle(step)
  }
  /** The page's own CSS follows `data-theme`, for fields and what is around the canvas. */
  const themeKey = `${app.keep}-theme`, viewKey = `${app.keep}-view`
  const wear = name => { document.documentElement.dataset.theme = name; document.documentElement.style.colorScheme = name }
  let hinting = 0
  /** Repeats the last move on the next frame, for a drag that holds still past an edge. */
  let repeating = 0, moved = null
  function again() {
    cancelAnimationFrame(repeating)
    repeating = requestAnimationFrame(() => { if (moved && tell(KIND.move, ...moved)) done() })
  }
  /** Runs a job in a second copy of the module, so the page never waits for it. */
  let worker = null
  async function rerun(job) {
    const finish = (failed, text) => { tell(KIND.run, 0, failed ? 1 : 0, 0, 0, 0, text); done() }
    if (!worker) {
      worker = new Worker(app.worker, { type: 'module' })
      worker.postMessage(await app.wasm)
    }
    worker.onmessage = ({ data }) => finish(!data, data ?? '')
    worker.onerror = () => { worker?.terminate(); worker = null; finish(true, '') }
    worker.postMessage(job)
  }
  /** An invisible link over a drawn one, so the browser's own ways to open it in a new tab work. */
  const link = Object.assign(document.createElement('a'), { tabIndex: -1, ariaHidden: 'true' })
  link.style.cssText = 'position:absolute;display:none;pointer-events:auto;cursor:default;-webkit-user-drag:none'
  link.addEventListener('click', v => { if (!(v.ctrlKey || v.metaKey || v.shiftKey || v.altKey)) v.preventDefault() })
  function cover(where, body) {
    if (!link.isConnected) document.getElementById('surface').append(link)
    link.style.display = where ? 'block' : 'none'
    if (!where) return
    const [x, y, w, h] = body.split(' ')
    link.href = where
    Object.assign(link.style, { left: `${x}px`, top: `${y}px`, width: `${w}px`, height: `${h}px` })
  }
  const say = text => { const live = document.getElementById('blood-ui-live-polite'); if (live) live.textContent = text }
  const done = () => { const copied = serve(); wake(); return copied }
  const fieldNamed = label => [...document.querySelectorAll('#access input,#access-overlay input')].find(one => one.ariaLabel === label)

  async function send(tag, method, where, body) {
    let status = 0, text = ''
    try {
      const answer = await fetch(where, { method, ...(body && { body, headers: { 'content-type': 'application/json' } }) })
      status = answer.status
      text = await answer.text()
    } catch {}
    if (status === 401) return location.reload()
    tell(KIND.reply, 0, status, 0, 0, 0, `${tag}\n${text}`)
    done()
  }
  function save(name, text) {
    const url = URL.createObjectURL(new Blob([text], { type: 'text/csv' }))
    Object.assign(document.createElement('a'), { href: url, download: name }).click()
    setTimeout(() => URL.revokeObjectURL(url), 1000)
  }

  /** A number's commas come and go as it is typed, so the caret keeps the same digits after it. */
  const isNumber = field => typing(field) && /^[-$\d,.]*%?$/.test(field.value)
  const digitsAfter = (text, at) => text.slice(at).replaceAll(',', '').length
  let digitsLeft = null
  addEventListener('beforeinput', v => {
    const field = v.target
    digitsLeft = null
    if (!isNumber(field) || v.isComposing) return
    const isDelete = v.inputType === 'deleteContentForward' && field.selectionStart === field.selectionEnd
    digitsLeft = Math.max(0, digitsAfter(field.value, field.selectionEnd) - (isDelete ? 1 : 0))
  }, true)
  // Runs once the field has made the edit. Any sooner and the selection would be gone before what is typed replaces it.
  const placeCaret = v => {
    const field = v.target
    if (digitsLeft === null || (v.type === 'beforeinput' && !v.defaultPrevented)) return
    if (document.activeElement === field && isNumber(field)) {
      let caret = field.value.length
      for (let left = digitsLeft; left > 0 && caret > 0; caret -= 1) if (field.value[caret - 1] !== ',') left -= 1
      field.setSelectionRange(caret, caret)
    }
    digitsLeft = null
  }
  for (const type of ['beforeinput', 'input']) addEventListener(type, placeCaret)

  let lastKey = 0
  const typing = target => target instanceof HTMLInputElement
  addEventListener('keydown', v => {
    if (v.isComposing) return
    const quick = v.timeStamp - lastKey < 700 ? 1 : 0
    lastKey = v.timeStamp
    // A focused button's name goes along, so an app can tell a list's button from the rest.
    const on = v.target instanceof HTMLButtonElement ? v.target.ariaLabel ?? '' : ''
    const used = tell(KIND.key, mods(v), typing(v.target) ? 1 : 0, quick, 0, 0, `${v.key}\n${on}`)
    if (used) { v.preventDefault(); v.stopImmediatePropagation() }
    done()
    if (used) return
    // Steps over a comma, so the key removes the digit beyond it. Drawing puts the caret back, so this comes last.
    if (isNumber(v.target) && v.target.selectionStart === v.target.selectionEnd) {
      const { selectionStart: at, value } = v.target
      if (v.key === 'Backspace' && value[at - 1] === ',') v.target.setSelectionRange(at - 1, at - 1)
      if (v.key === 'Delete' && value[at] === ',') v.target.setSelectionRange(at + 1, at + 1)
    }
  }, true)
  addEventListener('wheel', v => {
    if (v.ctrlKey || v.metaKey) return
    v.preventDefault()
    v.stopImmediatePropagation()
    const unit = v.deltaMode === 1 ? 24 : v.deltaMode === 2 ? innerHeight : 1
    const [dx, dy] = v.shiftKey && !v.deltaX ? [v.deltaY, 0] : [v.deltaX, v.deltaY]
    if (tell(KIND.wheel, mods(v), v.clientX, v.clientY, dx * unit, dy * unit)) done()
  }, { capture: true, passive: false })

  // A finger that moves scrolls, and keeps going for a while after it lifts. One that stays is a tap.
  let finger = null, coast = 0
  let last = { x: 0, y: 0, time: 0, clicks: 0 }
  addEventListener('pointerdown', v => {
    if (v.button !== 0 || !v.isPrimary) return
    // Left to the browser, which opens the link in a new tab or window.
    if (v.target === link && (v.ctrlKey || v.metaKey || v.shiftKey || v.altKey)) return v.stopImmediatePropagation()
    cancelAnimationFrame(coast)
    const isNear = v.timeStamp - last.time < 400 && Math.hypot(v.clientX - last.x, v.clientY - last.y) < 6
    last = { x: v.clientX, y: v.clientY, time: v.timeStamp, clicks: isNear ? last.clicks + 1 : 1 }
    if (v.pointerType === 'touch') finger = { x: v.clientX, y: v.clientY, isMoving: false, vx: 0, vy: 0, time: v.timeStamp, from: { x: v.clientX, y: v.clientY } }
    // Something Blood drags itself, such as a curve, takes the finger.
    const used = tell(KIND.down, mods(v), v.clientX, v.clientY, last.clicks, finger ? 1 : 0)
    if (finger && used === 2) finger = null
    if (used) done()
  }, true)
  addEventListener('pointermove', v => {
    moved = [mods(v), v.clientX, v.clientY, v.buttons]
    if (!finger) { if (tell(KIND.move, ...moved)) done(); return }
    const [dx, dy] = [finger.x - v.clientX, finger.y - v.clientY]
    if (!finger.isMoving && Math.hypot(v.clientX - finger.from.x, v.clientY - finger.from.y) < 8) return
    finger.isMoving = true
    const time = Math.max(1, v.timeStamp - finger.time)
    Object.assign(finger, { x: v.clientX, y: v.clientY, time: v.timeStamp, vx: 0.7 * dx / time + 0.3 * finger.vx, vy: 0.7 * dy / time + 0.3 * finger.vy })
    v.stopImmediatePropagation()
    if (tell(KIND.wheel, 0, finger.from.x, finger.from.y, dx, dy)) done()
  }, true)
  const lift = v => {
    const own = finger
    finger = null
    if (own?.isMoving) {
      // The press under the finger was a scroll, so it is called off.
      dispatchEvent(new Event('nako-cancel'))
      let time = performance.now()
      const step = now => {
        const passed = Math.min(40, now - time)
        time = now
        own.vx *= 0.996 ** passed
        own.vy *= 0.996 ** passed
        if (Math.hypot(own.vx, own.vy) < 0.03) return
        if (tell(KIND.wheel, 0, own.from.x, own.from.y, own.vx * passed, own.vy * passed)) { done(); coast = requestAnimationFrame(step) }
      }
      coast = requestAnimationFrame(step)
      return
    }
    if (tell(KIND.up, mods(v), v.clientX, v.clientY, last.clicks, own ? 1 : 0)) done()
  }
  addEventListener('pointerup', lift, true)
  addEventListener('pointercancel', lift, true)
  document.documentElement.addEventListener('pointerleave', () => { if (tell(KIND.leave)) done() })

  for (const type of ['copy', 'cut']) addEventListener(type, v => {
    if (typing(v.target)) return
    if (!tell(KIND[type])) return
    const text = done()
    if (text === undefined) return
    v.clipboardData.setData('text/plain', text)
    v.preventDefault()
  }, true)
  addEventListener('paste', v => {
    const text = v.clipboardData?.getData('text/plain')
    if (text && tell(KIND.paste, 0, typing(v.target) ? 1 : 0, 0, 0, 0, text)) { v.preventDefault(); done() }
  }, true)
  addEventListener('focusin', v => { if (typing(v.target)) setTimeout(() => { const field = v.target; if (document.activeElement === field && !field.dataset.typed) field.select() }) })
  addEventListener('beforeinput', v => { if (typing(v.target)) v.target.dataset.typed = '1' }, true)
  addEventListener('focusout', v => { if (typing(v.target)) delete v.target.dataset.typed })
  addEventListener('popstate', () => { tell(KIND.address, 0, 0, 0, 0, 0, address()); done() })
  addEventListener('focus', () => { tell(KIND.focus); done() })
  /** What a phone's rounded corners and bars take at each edge. */
  const edges = document.createElement('div')
  edges.style.cssText = 'position:fixed;visibility:hidden;padding:env(safe-area-inset-top) 0 env(safe-area-inset-bottom) env(safe-area-inset-left)'
  document.body.append(edges)
  const size = () => {
    const { paddingTop, paddingBottom, paddingLeft } = getComputedStyle(edges)
    tell(KIND.size, (matchMedia('(pointer: coarse)').matches ? 1 : 0) | (isMac ? 2 : 0), innerWidth, innerHeight, 0, 0, [paddingTop, paddingBottom, paddingLeft].map(one => Math.round(parseFloat(one) || 0)).join(' '))
  }
  addEventListener('resize', () => { size(); done() })

  /** Lets the app read what its pages start from. Blood shows their shape meanwhile. */
  const begin = async () => {
    size()
    const worn = localStorage.getItem(themeKey)
    if (worn) { wear(worn); tell(KIND.theme, 0, worn === 'dark' ? 1 : 0) }
    const view = localStorage.getItem(viewKey)
    if (view) tell(KIND.remembered, 0, 0, 0, 0, 0, view)
    tell(KIND.id, 0, 0, 0, 0, 0, crypto.randomUUID())
    tell(KIND.address, 0, 0, 0, 0, 0, address())
    serve()
    await app.start(e, handle, put, sessionStorage.getItem(app.keep) ?? localStorage.getItem(app.keep) ?? '')
    done()
    if (app.ready) setTimeout(app.ready)
  }
  return { begin, serve }
}
