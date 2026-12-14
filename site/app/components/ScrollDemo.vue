<script setup lang="ts">
// The same wheel notches, twice: on the left each notch jumps 120 px the way a plain wheel
// does; on the right the notches feed a glide that eases out, the way smooly scrolls.
// One rAF loop drives both, and runs only while the demo is on screen and the tab is
// visible. Under reduced motion it stays still and says what it would show.
const root = ref<HTMLElement | null>(null)
const plain = ref<HTMLElement | null>(null)
const smooth = ref<HTMLElement | null>(null)
const notchFlash = ref(0)
const visible = useVisible(root)
const reduced = useReducedMotion()

const NOTCH = 96               // px per notch
const TAU = 95                 // ms: the glide's time constant
const RANGE = NOTCH * 9        // how far the demo scrolls before it comes back
// One loop of the script: [delay before the notch in ms, direction].
const SCRIPT: [number, number][] = [
  [900, 1], [150, 1], [150, 1], [700, 1], [140, 1], [140, 1], [140, 1], [1000, 1], [160, 1], [160, 1],
  [1100, -1], [110, -1], [110, -1], [110, -1], [110, -1], [110, -1], [110, -1], [110, -1], [110, -1],
]

let raf = 0, last = 0, wait = SCRIPT[0]![0], step = 0
let target = 0, pos = 0

function frame(t: number) {
  const dt = last ? Math.min(t - last, 64) : 16
  last = t
  wait -= dt
  if (wait <= 0) {
    const [, dir] = SCRIPT[step]!
    target = Math.max(0, Math.min(RANGE, target + dir * NOTCH))
    notchFlash.value++
    step = (step + 1) % SCRIPT.length
    wait += SCRIPT[step]![0]
  }
  pos += (target - pos) * (1 - Math.exp(-dt / TAU))
  if (Math.abs(target - pos) < 0.05) pos = target
  if (plain.value) plain.value.style.transform = `translate3d(0, ${-target}px, 0)`
  if (smooth.value) smooth.value.style.transform = `translate3d(0, ${-pos}px, 0)`
  raf = requestAnimationFrame(frame)
}

// Refs inside v-for: set each pane by its side.
const setPane = (side: string) => (el: unknown) => {
  if (side === 'plain') plain.value = el as HTMLElement | null
  else smooth.value = el as HTMLElement | null
}

// Client only: the loop starts and stops with visibility (never during prerender).
onMounted(() => watchEffect(() => {
  cancelAnimationFrame(raf)
  last = 0
  if (visible.value && !reduced.value) raf = requestAnimationFrame(frame)
}))
onBeforeUnmount(() => cancelAnimationFrame(raf))

// Content rows: fixed widths so server and client render the same thing.
const rows = [92, 64, 78, 40, 0, 88, 70, 95, 52, 0, 84, 61, 90, 33, 0, 76, 94, 58, 81, 0, 66, 89, 45, 72, 0, 93, 57, 80, 38, 0, 86, 69, 91, 49, 0, 75, 62, 97, 54, 0]
</script>

<template>
  <div ref="root" class="demo" role="img" aria-label="The same scroll wheel notches: without smooly the page jumps in steps; with smooly it glides to a stop.">
    <div v-for="side in ['plain', 'smooth']" :key="side" class="pane card">
      <div class="pane-head">
        <span class="dot" /><span class="dot" /><span class="dot" />
        <span class="pane-label">{{ side === 'plain' ? 'Without smooly' : 'With smooly' }}</span>
        <svg class="wheel" viewBox="0 0 16 24" aria-hidden="true">
          <rect x="1.5" y="1.5" width="13" height="21" rx="6.5" fill="none" stroke="currentColor" stroke-width="1.5" />
          <path :key="notchFlash" class="wheel-line" d="M8 5.5v4" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" />
        </svg>
      </div>
      <div class="viewport">
        <div :ref="setPane(side)" class="content">
          <template v-for="(w, i) in rows" :key="i">
            <div v-if="w === 0" class="block" />
            <div v-else class="row" :style="{ width: w + '%' }" />
          </template>
        </div>
        <div class="fade" />
      </div>
    </div>
    <p v-if="reduced" class="still">Motion is reduced on this device, so the demo stays still. Without smooly a page jumps a notch at a time; with smooly it glides.</p>
  </div>
</template>

<style scoped>
.demo { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 14px; position: relative; }
.pane { box-shadow: 0 30px 80px -20px oklch(1 0 0 / 0.08), 0 0 0 1px oklch(1 0 0 / 0.02); }
.pane-head { display: flex; align-items: center; gap: 6px; padding: 12px 14px; border-bottom: 1px solid var(--line); }
.dot { width: 9px; height: 9px; border-radius: 50%; background: oklch(1 0 0 / 0.14); }
.pane-label { margin-inline-start: 8px; font-size: 13px; color: var(--text-2); }
.wheel { width: 14px; height: 21px; margin-inline-start: auto; color: var(--text-3); }
.wheel-line { animation: notch 260ms ease-out; }
@keyframes notch { from { color: var(--text); stroke: var(--text); translate: 0 2px; } }
.viewport { position: relative; height: clamp(260px, 34vw, 360px); overflow: hidden; }
.content { padding: 18px; display: grid; gap: 12px; will-change: transform; }
.row { height: 10px; border-radius: 6px; background: oklch(1 0 0 / 0.11); }
.block { height: 64px; border-radius: 10px; background: oklch(1 0 0 / 0.06); border: 1px solid var(--line); }
.fade { position: absolute; inset: auto 0 0; height: 64px; background: linear-gradient(transparent, var(--bg-1)); pointer-events: none; }
.still { grid-column: 1 / -1; margin: 0; color: var(--text-3); font-size: 13px; }
@media (max-width: 520px) { .demo { gap: 10px; } .pane-label { font-size: 12px; margin-inline-start: 4px; } .dot { display: none; } }
</style>
