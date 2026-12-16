<script setup lang="ts">
// The same wheel notches, twice. Left: each notch jumps, as a plain wheel does. Right:
// each notch feeds a glide that eases out, as smooly scrolls. Wheel over the demo to drive
// it yourself; otherwise it plays a script of notches while on screen.
// Cost: frames run only while the glide is moving (it stops itself when settled); the
// script is one timeout per notch, cancelled when off screen, in a hidden tab, or paused.
// Transforms are written straight to the two panes, so Vue does no work per frame.
const root = ref<HTMLElement | null>(null)
const plain = ref<HTMLElement | null>(null)
const smooth = ref<HTMLElement | null>(null)
const visible = useVisible(root)
const reduced = useReducedMotion()
const playing = ref(true)
const wheels = ref<SVGElement[]>([])

const NOTCH = 84            // px per notch
const TAU = 70              // ms: glide time constant (≈ High, 283 ms to rest)
const RANGE = NOTCH * 10
const SCRIPT: [number, number][] = [
  [700, 1], [140, 1], [140, 1], [800, 1], [120, 1], [120, 1], [120, 1], [900, 1], [150, 1], [150, 1],
  [1000, -1], [90, -1], [90, -1], [90, -1], [90, -1], [90, -1], [90, -1], [90, -1], [90, -1], [90, -1],
]
let target = 0, pos = 0, raf = 0, last = 0, step = 0, timer = 0, userUntil = 0, acc = 0

function paint() {
  if (plain.value) plain.value.style.transform = `translate3d(0,${-target}px,0)`
  if (smooth.value) smooth.value.style.transform = `translate3d(0,${-pos}px,0)`
}
function frame(t: number) {
  const dt = last ? Math.min(t - last, 64) : 16
  last = t
  pos += (target - pos) * (1 - Math.exp(-dt / TAU))
  if (Math.abs(target - pos) < 0.1) { pos = target; paint(); raf = 0; last = 0; return }
  paint()
  raf = requestAnimationFrame(frame)
}
function notch(dir: number) {
  const next = Math.max(0, Math.min(RANGE, target + dir * NOTCH))
  if (next === target) return false
  target = next
  // Nudge the wheel icons: a composited animation on the <svg> box, no re-render, no layout.
  if (!reduced.value) for (const w of wheels.value) w.animate([{ translate: '0 2px', opacity: 1 }, { translate: '0 0', opacity: 0.7 }], { duration: 240, easing: 'ease-out' })
  if (reduced.value) { pos = target; paint(); return true }
  if (!raf) raf = requestAnimationFrame(frame)
  return true
}

// The script: one timeout per notch, only while it should run.
const running = computed(() => visible.value && playing.value && !reduced.value)
function tick() {
  timer = 0
  if (!running.value) return
  if (performance.now() >= userUntil) {
    notch(SCRIPT[step]![1])
    step = (step + 1) % SCRIPT.length
  }
  timer = window.setTimeout(tick, SCRIPT[step]![0])
}
onMounted(() => watch(running, (on) => {
  clearTimeout(timer); timer = 0
  if (on) timer = window.setTimeout(tick, SCRIPT[step]![0])
}, { immediate: true }))

// A real wheel: pixel deltas add up to notches (a mouse sends ~100 px each; a trackpad
// sends many small ones). At either end the page scrolls instead, so nobody gets stuck.
function onWheel(e: WheelEvent) {
  if (e.ctrlKey || Math.abs(e.deltaX) > Math.abs(e.deltaY)) return
  const dy = e.deltaMode === 1 ? e.deltaY * 40 : e.deltaMode === 2 ? e.deltaY * 400 : e.deltaY
  const dir = Math.sign(dy)
  if ((dir > 0 && target >= RANGE) || (dir < 0 && target <= 0)) { acc = 0; return }
  e.preventDefault()
  userUntil = performance.now() + 2500
  acc += dy
  while (Math.abs(acc) >= 60) { notch(Math.sign(acc)); acc -= Math.sign(acc) * 100; if (Math.sign(acc) !== dir) acc = 0 }
}
onMounted(() => root.value?.addEventListener('wheel', onWheel, { passive: false }))
onBeforeUnmount(() => { root.value?.removeEventListener('wheel', onWheel); cancelAnimationFrame(raf); clearTimeout(timer) })

// Fixed content so the prerendered HTML and the client agree.
const rows = [86, 62, 94, 41, 0, 78, 90, 57, 0, 92, 68, 83, 36, 0, 74, 95, 59, 88, 0, 64, 91, 47, 0, 82, 70, 96, 52, 0, 89, 61, 77, 0, 93, 55, 84, 0]
</script>

<template>
  <div ref="root" class="frame demo">
    <div class="panes" role="img" aria-label="The same scroll wheel notches on two pages: without smooly the page jumps in steps; with smooly it glides to a stop.">
      <div v-for="side in ['plain', 'smooth']" :key="side" class="card pane">
        <div class="head">
          <span class="label">{{ side === 'plain' ? 'Without smooly' : 'With smooly' }}</span>
          <svg ref="wheels" class="wheel" viewBox="0 0 16 24" aria-hidden="true">
            <rect x="1.5" y="1.5" width="13" height="21" rx="6.5" fill="none" stroke="currentColor" stroke-width="1.5" />
            <path d="M8 5.5v4" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" />
          </svg>
        </div>
        <div class="viewport">
          <div :ref="(el) => side === 'plain' ? (plain = el as HTMLElement) : (smooth = el as HTMLElement)" class="content">
            <template v-for="(w, i) in rows" :key="i">
              <div v-if="w === 0" class="block" />
              <div v-else class="row" :style="{ width: w + '%' }" />
            </template>
          </div>
        </div>
      </div>
    </div>
    <div class="foot">
      <span class="small">{{ reduced ? 'Motion is reduced on this device, so the glide is off.' : 'Scroll over the pages to try it with your own wheel.' }}</span>
      <button v-if="!reduced" class="pause small" type="button" :aria-pressed="!playing" @click="playing = !playing">{{ playing ? 'Pause' : 'Play' }}</button>
    </div>
  </div>
</template>

<style scoped>
.panes { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 8px; }
.pane { overflow: hidden; }
.head { display: flex; align-items: center; justify-content: space-between; padding: 10px 14px; box-shadow: 0 1px 0 var(--line); }
.label { font-size: 13px; font-weight: 500; color: var(--text-2); }
.wheel { width: 12px; height: 18px; color: var(--text-2); opacity: 0.7; }
.viewport { position: relative; height: clamp(220px, 40vw, 300px); overflow: hidden;
  mask-image: linear-gradient(#000 70%, transparent); -webkit-mask-image: linear-gradient(#000 70%, transparent); }
.content { padding: 16px; display: grid; gap: 11px; will-change: transform; }
.row { height: 8px; border-radius: 4px; background: var(--bg-3); }
.block { height: 56px; border-radius: 8px; background: var(--bg-2); }
.foot { display: flex; align-items: center; justify-content: space-between; gap: 12px; padding: 10px 8px 2px; }
.pause { padding: 2px 8px; border-radius: 6px; color: var(--text-3); transition: color 150ms ease, background-color 150ms ease; }
@media (hover: hover) { .pause:hover { color: var(--text); background: var(--bg-2); } }
</style>
