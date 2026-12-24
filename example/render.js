// Blood's renderer. A picture that arrives after its frame is drawn asks for another.
import { marks } from './blood-render.js'
export * from './blood-render.js'

let isAsked = false
marks.onPicture = () => {
  if (isAsked) return
  isAsked = true
  requestAnimationFrame(() => { isAsked = false; dispatchEvent(new Event('nako-wake')) })
}
