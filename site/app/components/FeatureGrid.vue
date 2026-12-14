<script setup lang="ts">
// Feature cards with a cursor spotlight. The light is a radial gradient placed by two CSS
// variables; pointer moves are coalesced to one write per frame, and only on devices that
// can hover (the CSS never shows it elsewhere).
const features = [
  { t: 'Momentum scrolling', d: 'Chunky wheel notches become one eased glide, paced to your display from 60 to 240 Hz. Five smoothness levels, speed and acceleration.', i: 'M4 7h16M4 12h10M4 17h6' },
  { t: 'Trackpad gestures, on a mouse', d: 'Hold a button and drag: Spaces slide with your hand, Mission Control and App Exposé open as far as you pull, like a three-finger swipe.', i: 'M3 12h4m10 0h4M7 12l3-3m-3 3l3 3m7-3l-3-3m3 3l-3 3' },
  { t: 'Buttons that do more', d: 'Click, double, triple, hold, Click and Scroll, Click and Drag, flick gestures and shapes, mapped to 70 actions, shortcuts, text or macros.', i: 'M12 3a5 5 0 0 1 5 5v8a5 5 0 0 1-10 0V8a5 5 0 0 1 5-5zm0 3v4' },
  { t: 'Keyboard modifiers', d: '⇧ scrolls sideways, ⌘ zooms, ⌃ scrolls swiftly, ⌥ precisely. Each key takes one job, and the trackpad can use them too.', i: 'M5 7h14v10H5zM8 10h.01M12 10h.01M16 10h.01M8 14h8' },
  { t: 'Per-app profiles', d: 'Rules by app or window: turn scrolling off in a game, give an editor its own buttons, or a profile per mouse.', i: 'M4 5h7v7H4zM13 5h7v7h-7zM4 14h7v5H4zM13 14h7v5h-7z' },
  { t: 'Light and native', d: 'A small C++ engine per platform with one Qt settings window. Idle is idle: no polling, no frames drawn when nothing moves.', i: 'M13 3L5 14h6l-1 7 8-11h-6z' },
]
const grid = ref<HTMLElement | null>(null)
let raf = 0, px = 0, py = 0, target: HTMLElement | null = null
function onMove(e: PointerEvent) {
  if (e.pointerType !== 'mouse') return
  const card = (e.target as HTMLElement).closest<HTMLElement>('.feature')
  if (!card) return
  target = card; px = e.clientX; py = e.clientY
  if (raf) return
  raf = requestAnimationFrame(() => {
    raf = 0
    if (!target) return
    const r = target.getBoundingClientRect()
    target.style.setProperty('--x', `${px - r.left}px`)
    target.style.setProperty('--y', `${py - r.top}px`)
  })
}
onBeforeUnmount(() => cancelAnimationFrame(raf))
</script>

<template>
  <div ref="grid" class="grid" @pointermove="onMove">
    <article v-for="(f, n) in features" :key="f.t" v-reveal="n * 60" class="feature card">
      <svg class="icon" viewBox="0 0 24 24" aria-hidden="true"><path :d="f.i" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" /></svg>
      <h3>{{ f.t }}</h3>
      <p>{{ f.d }}</p>
    </article>
  </div>
</template>

<style scoped>
.grid { display: grid; grid-template-columns: repeat(3, minmax(0, 1fr)); gap: 14px; }
.feature { padding: 26px; min-height: 220px; isolation: isolate; }
.feature::before { content: ""; position: absolute; inset: 0; z-index: -1; opacity: 0; transition: opacity 250ms ease-out;
  background: radial-gradient(360px circle at var(--x, 50%) var(--y, 50%), oklch(1 0 0 / 0.09), transparent 60%); }
.feature::after { content: ""; position: absolute; inset: 0; border-radius: inherit; padding: 1px; opacity: 0; transition: opacity 250ms ease-out; pointer-events: none;
  background: radial-gradient(260px circle at var(--x, 50%) var(--y, 50%), oklch(1 0 0 / 0.4), transparent 70%);
  -webkit-mask: linear-gradient(#000 0 0) content-box, linear-gradient(#000 0 0); -webkit-mask-composite: xor; mask-composite: exclude; }
@media (hover: hover) { .grid:hover .feature::before, .grid:hover .feature::after { opacity: 1; } }
.icon { width: 26px; height: 26px; color: var(--text); margin-bottom: 22px; }
h3 { margin: 0; font-size: 17px; font-weight: 600; letter-spacing: -0.01em; }
p { margin: 8px 0 0; color: var(--text-2); font-size: 15px; text-wrap: pretty; }
@media (max-width: 900px) { .grid { grid-template-columns: repeat(2, minmax(0, 1fr)); } }
@media (max-width: 600px) { .grid { grid-template-columns: minmax(0, 1fr); } .feature { min-height: 0; } }
</style>
