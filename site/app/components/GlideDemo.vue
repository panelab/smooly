<script setup lang="ts">
// Pick a smoothness level and see one notch: where a plain wheel jumps at once, and how
// far smooly's glide has travelled over time. Numbers come from the physics harness
// (content.smoothness). Static SVG; nothing runs until a level is picked.
import { smoothness } from '#shared/content'
const levels = smoothness.rows.map((r) => ({ name: r[0]!, hz60: r[1]!, hz120: r[2]!, hz144: r[3]!, glide: parseInt(r[4]!) }))
const pick = ref(2)
const lv = computed(() => levels[pick.value]!)
const W = 680, H = 150, T = 420            // plot size and time span (ms)
// Eased approach that reaches the target at the glide length (99 %).
const path = computed(() => {
  const tau = lv.value.glide / 4.6
  let d = ''
  for (let i = 0; i <= 64; i++) {
    const t = (i / 64) * T
    const y = 1 - Math.exp(-t / tau)
    d += `${i ? 'L' : 'M'}${((t / T) * W).toFixed(1)} ${(H - y * H).toFixed(1)}`
  }
  return d
})
const endX = computed(() => (lv.value.glide / T) * W)
</script>

<template>
  <div class="frame">
    <div class="card body">
      <div class="top">
        <div class="seg" role="group" aria-label="Smoothness">
          <button v-for="(l, i) in levels" :key="l.name" type="button" :aria-pressed="pick === i" @click="pick = i">{{ l.name }}</button>
        </div>
      </div>
      <svg class="plot" :viewBox="`-8 -10 ${W + 16} ${H + 30}`" role="img" :aria-label="`One wheel notch at ${lv.name}: a plain wheel jumps at once; smooly glides there over ${lv.glide} milliseconds.`">
        <line x1="0" :y1="H" :x2="W" :y2="H" class="axis" />
        <line x1="0" y1="0" :x2="W" y2="0" class="grid" />
        <path :d="`M0 ${H}L0 0L${W} 0`" class="plain" />
        <path :d="path" class="curve" />
        <line :x1="endX" y1="0" :x2="endX" :y2="H" class="mark" />
        <circle :cx="endX" cy="0" r="3.5" class="dot" />
        <text x="0" :y="H + 18" class="t">0 ms</text>
        <text :x="endX" :y="H + 18" class="t strong" text-anchor="middle">{{ lv.glide }} ms</text>
        <text :x="W" :y="H + 18" class="t" text-anchor="end">{{ T }} ms</text>
      </svg>
      <div class="legend small"><span><i class="sw plain-sw" />Plain wheel: jumps at once</span><span><i class="sw curve-sw" />smooly: glides to rest</span></div>
      <dl class="stats">
        <div><dt>Glide at 120 Hz</dt><dd class="tnum">{{ lv.glide }} ms</dd></div>
        <div><dt><span class="lg">Messages per notch </span>at 60 Hz</dt><dd class="tnum">{{ lv.hz60 }}</dd></div>
        <div><dt>at 120 Hz</dt><dd class="tnum">{{ lv.hz120 }}</dd></div>
        <div><dt>at 144 Hz</dt><dd class="tnum">{{ lv.hz144 }}</dd></div>
      </dl>
    </div>
  </div>
</template>

<style scoped>
.body { padding: 16px; }
.top { display: flex; justify-content: center; }
@media (max-width: 520px) {
  .top .seg { display: grid; grid-template-columns: repeat(5, minmax(0, 1fr)); width: 100%; }
  .top .seg button { padding-inline: 2px; font-size: 11.5px; white-space: nowrap; }
  .plot .t { font-size: 26px; }
  .curve, .plain, .axis, .grid, .mark { vector-effect: non-scaling-stroke; }
  .plot .dot { r: 7px; }
}
.plot { width: 100%; height: auto; margin-block: 24px 8px; padding-inline: 8px; overflow: visible; }
.axis { stroke: var(--line-2); stroke-width: 1; }
.grid { stroke: var(--line-2); stroke-width: 1; stroke-dasharray: 3 4; }
.plain { fill: none; stroke: var(--text-3); stroke-width: 1.5; stroke-dasharray: 4 4; }
.curve { fill: none; stroke: var(--accent); stroke-width: 2; stroke-linecap: round; }
.mark { stroke: var(--accent); stroke-width: 1; opacity: 0.3; }
.dot { fill: var(--accent); }
.t { font-size: 13px; fill: var(--text-3); font-family: var(--sans); font-variant-numeric: tabular-nums; }
.t.strong { fill: var(--text); font-weight: 560; }
.legend { display: flex; flex-wrap: wrap; gap: 6px 18px; justify-content: center; font-size: 13px; }
.sw { display: inline-block; width: 14px; height: 0; margin-inline-end: 6px; vertical-align: middle; border-top: 2px solid; }
.plain-sw { border-color: var(--text-3); border-top-style: dashed; }
.curve-sw { border-color: var(--accent); }
.stats { display: grid; grid-template-columns: repeat(4, minmax(0, 1fr)); margin: 16px 0 0; padding-top: 14px; border-top: 1px solid var(--line); }
.stats div { text-align: center; }
dt { font-size: 12px; color: var(--text-3); }
@media (max-width: 520px) { .lg { display: none; } .stats { position: relative; padding-bottom: 22px; } .stats::after { content: "Messages per notch"; position: absolute; inset-inline: 0; bottom: 0; text-align: center; font-size: 11px; color: var(--text-3); } }
dd { margin: 2px 0 0; font-size: 17px; font-weight: 560; letter-spacing: -0.01em; }
@media (max-width: 520px) { .stats { grid-template-columns: repeat(2, minmax(0, 1fr)); row-gap: 12px; } .stats div:nth-child(2) dt { white-space: nowrap; } }
</style>
