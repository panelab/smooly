<script setup lang="ts">
// Trackpad simulation, in the page: drag the strip sideways and the Spaces follow the hand,
// then settle the way smooly's Dock swipe does: past half way, or a quick flick, moves one
// Space; anything less springs back. The arrows do the same for anyone not dragging.
const spaces = [
  { name: 'Desktop 1', wins: [[8, 12, 46, 52], [44, 30, 48, 58]] },
  { name: 'Desktop 2', wins: [[14, 10, 70, 70]] },
  { name: 'Desktop 3', wins: [[6, 18, 40, 44], [50, 10, 44, 36], [30, 54, 50, 36]] },
]
const index = ref(1)
const strip = ref<HTMLElement | null>(null)
const dragging = ref(false)
const offset = ref(0)            // px the hand has moved during this drag
let startX = 0, lastX = 0, lastT = 0, vel = 0, width = 1, pid = -1

function down(e: PointerEvent) {
  if (e.button > 1) return
  pid = e.pointerId
  strip.value?.setPointerCapture(pid)
  width = strip.value?.clientWidth || 1
  startX = lastX = e.clientX; lastT = e.timeStamp; vel = 0
  dragging.value = true
}
function move(e: PointerEvent) {
  if (!dragging.value || e.pointerId !== pid) return
  const dt = Math.max(1, e.timeStamp - lastT)
  vel = vel * 0.6 + ((e.clientX - lastX) / dt) * 0.4
  lastX = e.clientX; lastT = e.timeStamp
  let d = e.clientX - startX
  // Past the first or last Space the strip resists, as the Dock's does.
  if ((index.value === 0 && d > 0) || (index.value === spaces.length - 1 && d < 0)) d *= 0.25
  offset.value = d
}
function up(e: PointerEvent) {
  if (!dragging.value || e.pointerId !== pid) return
  dragging.value = false
  const ahead = offset.value + vel * 150       // where the hand would be 150 ms on
  let next = index.value
  if (ahead < -width / 2) next++
  else if (ahead > width / 2) next--
  else if (Math.abs(vel) > 0.6) next += vel < 0 ? 1 : -1
  index.value = Math.max(0, Math.min(spaces.length - 1, next))
  offset.value = 0
}
const go = (d: number) => { index.value = Math.max(0, Math.min(spaces.length - 1, index.value + d)) }
const tx = computed(() => `translate3d(calc(${-index.value * 100}% + ${offset.value}px), 0, 0)`)
</script>

<template>
  <div class="spaces">
    <div class="screen card">
      <div class="menubar"><span class="apple" /><span class="mb" /><span class="mb short" /><span class="mb-right mono tnum">9:41</span></div>
      <div
        ref="strip"
        class="strip"
        :class="{ dragging }"
        role="group"
        aria-roledescription="carousel"
        :aria-label="`Spaces, showing ${spaces[index]!.name}`"
        @pointerdown="down"
        @pointermove="move"
        @pointerup="up"
        @pointercancel="up"
      >
        <div class="track" :style="{ transform: tx }">
          <div v-for="(s, i) in spaces" :key="s.name" class="space" :aria-hidden="i !== index">
            <div v-for="(w, j) in s.wins" :key="j" class="win" :style="{ left: w[0] + '%', top: w[1] + '%', width: w[2] + '%', height: w[3] + '%' }">
              <div class="win-bar"><i /><i /><i /></div>
            </div>
            <span class="space-name">{{ s.name }}</span>
          </div>
        </div>
        <div class="hint" :class="{ gone: dragging }">
          <svg viewBox="0 0 24 24" aria-hidden="true"><path d="M7 12h10M7 12l3-3M7 12l3 3M17 12l-3-3M17 12l-3 3" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" /></svg>
          Hold and drag sideways
        </div>
      </div>
    </div>
    <div class="controls">
      <button class="nav" type="button" :disabled="index === 0" aria-label="Previous Space" @click="go(-1)">
        <svg viewBox="0 0 24 24" aria-hidden="true"><path d="M14.5 6l-6 6 6 6" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" /></svg>
      </button>
      <div class="dots" aria-hidden="true"><span v-for="(s, i) in spaces" :key="s.name" :class="{ on: i === index }" /></div>
      <button class="nav" type="button" :disabled="index === spaces.length - 1" aria-label="Next Space" @click="go(1)">
        <svg viewBox="0 0 24 24" aria-hidden="true"><path d="M9.5 6l6 6-6 6" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" /></svg>
      </button>
    </div>
  </div>
</template>

<style scoped>
.screen { aspect-ratio: 16 / 10; display: flex; flex-direction: column; box-shadow: 0 40px 120px -30px oklch(1 0 0 / 0.1); }
.menubar { display: flex; align-items: center; gap: 10px; height: 26px; padding-inline: 12px; border-bottom: 1px solid var(--line); font-size: 11px; color: var(--text-3); flex: none; }
.apple { width: 10px; height: 10px; border-radius: 3px; background: oklch(1 0 0 / 0.5); }
.mb { width: 34px; height: 6px; border-radius: 3px; background: oklch(1 0 0 / 0.16); }
.mb.short { width: 22px; }
.mb-right { margin-inline-start: auto; }
.strip { position: relative; flex: 1; overflow: hidden; cursor: grab; touch-action: pan-y; user-select: none; -webkit-user-select: none; }
.strip.dragging { cursor: grabbing; }
.track { display: flex; height: 100%; transition: transform 450ms var(--ease-out); }
.strip.dragging .track { transition: none; }
.space { position: relative; flex: 0 0 100%; height: 100%;
  background: radial-gradient(120% 80% at 50% 0%, oklch(0.22 0 0), oklch(0.08 0 0)); }
.space:nth-child(2) { background: radial-gradient(120% 80% at 20% 100%, oklch(0.2 0 0), oklch(0.07 0 0)); }
.space:nth-child(3) { background: radial-gradient(120% 90% at 90% 10%, oklch(0.24 0 0), oklch(0.06 0 0)); }
.win { position: absolute; border-radius: 8px; background: oklch(0.15 0 0 / 0.92); border: 1px solid var(--line-2);
  box-shadow: 0 18px 40px -12px oklch(0 0 0 / 0.8); }
.win-bar { display: flex; gap: 4px; padding: 7px 8px; border-bottom: 1px solid var(--line); }
.win-bar i { width: 6px; height: 6px; border-radius: 50%; background: oklch(1 0 0 / 0.2); }
.space-name { position: absolute; inset-inline-start: 14px; bottom: 12px; font-size: 12px; color: var(--text-3); }
.hint { position: absolute; inset-inline: 0; bottom: 14px; margin-inline: auto; width: max-content; display: flex; align-items: center; gap: 8px;
  padding: 7px 12px; border-radius: 999px; font-size: 12px; color: var(--text-2);
  background: oklch(0 0 0 / 0.6); border: 1px solid var(--line); backdrop-filter: blur(8px);
  transition: opacity 150ms ease-out; pointer-events: none; }
.hint svg { width: 16px; height: 16px; }
.hint.gone { opacity: 0; }
.controls { display: flex; align-items: center; justify-content: center; gap: 16px; margin-top: 18px; }
.nav { width: 40px; height: 40px; display: grid; place-items: center; border-radius: 50%; background: var(--bg-1); border: 1px solid var(--line);
  cursor: pointer; transition-property: scale, background-color, opacity; transition-duration: 150ms; transition-timing-function: ease-out; }
.nav svg { width: 18px; height: 18px; }
.nav:not(:disabled):active { scale: 0.96; }
.nav:disabled { opacity: 0.35; cursor: default; }
@media (hover: hover) { .nav:not(:disabled):hover { background: var(--bg-2); } }
.dots { display: flex; gap: 8px; }
.dots span { width: 6px; height: 6px; border-radius: 3px; background: oklch(1 0 0 / 0.25); transition: width 250ms var(--ease-out), background-color 150ms ease-out; }
.dots span.on { width: 18px; background: var(--text); }
@media (prefers-reduced-motion: reduce) { .track { transition-duration: 1ms; } }
</style>
