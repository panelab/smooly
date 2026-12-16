<script setup lang="ts">
// Hold and flick: drag on the pad in any of eight directions and the action fires on
// release, as a toast. Each label is also a button (keyboard and single-pointer users).
// The trail is written to the SVG directly; nothing renders per pointer move.
import { flicks } from '#shared/content'
const pad = ref<HTMLElement | null>(null)
const line = ref<SVGLineElement | null>(null)
const toast = ref<{ id: number; a: string; dir: string } | null>(null)
const dragging = ref(false)
let x0 = 0, y0 = 0, pid = -1, n = 0, hide = 0
const ARROW: Record<string, string> = { up: '↑', 'up-right': '↗', right: '→', 'down-right': '↘', down: '↓', 'down-left': '↙', left: '←', 'up-left': '↖' }

function fire(i: number) {
  const f = flicks[i]!
  toast.value = { id: ++n, a: f.a, dir: f.dir }
  clearTimeout(hide)
  hide = window.setTimeout(() => { toast.value = null }, 2200)
}
function local(e: PointerEvent) { const r = pad.value!.getBoundingClientRect(); return [e.clientX - r.left, e.clientY - r.top] as const }
function down(e: PointerEvent) {
  if (e.button !== 0) return
  pid = e.pointerId; pad.value?.setPointerCapture(pid)
  ;[x0, y0] = local(e); dragging.value = true
  line.value?.setAttribute('x1', String(x0)); line.value?.setAttribute('y1', String(y0))
  line.value?.setAttribute('x2', String(x0)); line.value?.setAttribute('y2', String(y0))
}
function move(e: PointerEvent) {
  if (!dragging.value || e.pointerId !== pid) return
  const [x, y] = local(e)
  line.value?.setAttribute('x2', String(x)); line.value?.setAttribute('y2', String(y))
}
function up(e: PointerEvent) {
  if (!dragging.value || e.pointerId !== pid) return
  dragging.value = false
  const [x, y] = local(e), dx = x - x0, dy = y - y0
  if (Math.hypot(dx, dy) < 24) return
  // 0 = up, clockwise in 45° sectors.
  const a = (Math.atan2(dx, -dy) * 180) / Math.PI
  fire(((Math.round(a / 45) % 8) + 8) % 8)
}
onBeforeUnmount(() => clearTimeout(hide))
</script>

<template>
  <div class="frame">
    <div class="card body">
      <div ref="pad" class="pad" :class="{ dragging }" @pointerdown="down" @pointermove="move" @pointerup="up" @pointercancel="dragging = false">
        <svg class="trail" aria-hidden="true"><line ref="line" /></svg>
        <button v-for="(f, i) in flicks" :key="f.dir" type="button" class="dir" :class="f.dir" :aria-label="`Flick ${f.dir}: ${f.a}`" @pointerdown.stop @click="fire(i)">
          <span class="arr" aria-hidden="true">{{ ARROW[f.dir] }}</span>{{ f.a }}
        </button>
        <div class="center" aria-hidden="true">
          <svg viewBox="0 0 24 36"><rect x="2" y="2" width="20" height="32" rx="10" fill="none" stroke="currentColor" stroke-width="1.5" /><path d="M12 7v6" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" /></svg>
          <span>Hold and flick</span>
        </div>
      </div>
      <div class="toasts" aria-live="polite">
        <div v-if="toast" :key="toast.id" class="toast">
          <span class="ta" aria-hidden="true">{{ ARROW[toast.dir] }}</span>
          <span><strong>{{ toast.a }}</strong><span class="tm"> · flick {{ toast.dir }}</span></span>
        </div>
      </div>
    </div>
  </div>
</template>

<style scoped>
.body { position: relative; padding: 8px; overflow: hidden; }
.pad { position: relative; height: 300px; border-radius: 6px; touch-action: none; user-select: none; -webkit-user-select: none; cursor: grab;
  background-image: radial-gradient(var(--line-2) 1px, transparent 1px); background-size: 16px 16px; background-position: center; }
.pad.dragging { cursor: grabbing; }
.trail { position: absolute; inset: 0; width: 100%; height: 100%; pointer-events: none; opacity: 0; transition: opacity 150ms ease-out; }
.dragging .trail { opacity: 1; }
.trail line { stroke: var(--accent); stroke-width: 2; stroke-linecap: round; }
.center { position: absolute; inset: 0; margin: auto; width: max-content; height: max-content; display: grid; justify-items: center; gap: 8px; color: var(--text-3); font-size: 12px; pointer-events: none; }
.center svg { width: 20px; height: 30px; }
.dir { position: absolute; display: inline-flex; align-items: center; gap: 6px; padding: 6px 9px; border-radius: 8px; font-size: 12px; color: var(--text-2); background: var(--card);
  box-shadow: var(--shadow); border: 1px solid transparent; white-space: nowrap; translate: -50% -50%;
  transition-property: scale, color; transition-duration: 150ms; transition-timing-function: ease-out; }
.dir:active { scale: 0.96; }
@media (hover: hover) { .dir:hover { color: var(--text); } }
.arr { color: var(--text-3); font-size: 13px; }
.up { left: 50%; top: 12%; } .down { left: 50%; top: 88%; }
.left { left: 15%; top: 50%; } .right { left: 85%; top: 50%; }
.up-right { left: 80%; top: 22%; } .up-left { left: 20%; top: 22%; }
.down-right { left: 80%; top: 78%; } .down-left { left: 20%; top: 78%; }
.toasts { position: absolute; inset-inline: 0; bottom: 18px; display: flex; justify-content: center; pointer-events: none; }
.toast { display: flex; align-items: center; gap: 10px; padding: 10px 14px; border-radius: 10px; background: var(--card); box-shadow: var(--shadow); border: 1px solid transparent; font-size: 14px; }
.toast strong { font-weight: 560; }
.tm { color: var(--text-3); }
.ta { display: grid; place-items: center; width: 22px; height: 22px; border-radius: 6px; background: var(--accent-bg); color: var(--accent); font-size: 13px; }
@media (prefers-reduced-motion: no-preference) { .toast { animation: toast 400ms var(--ease-drawer); } }
@keyframes toast { from { opacity: 0; translate: 0 16px; scale: 0.97; } }
@media (max-width: 520px) { .dir { font-size: 11px; padding: 5px 7px; } .arr { display: none; } .up-right, .down-right { left: 76%; } .up-left, .down-left { left: 24%; } }
</style>
