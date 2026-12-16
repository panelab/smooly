<script setup lang="ts">
// Four modifier keys. Click a cap, or hold the real key while the demo is on screen.
// Key listeners exist only while it is visible.
import { modifiers as keys } from '#shared/content'
const root = ref<HTMLElement | null>(null)
const visible = useVisible(root)
const active = ref(0)
const held = ref<string | null>(null)
const shown = computed(() => keys[held.value ? keys.findIndex((k) => k.key === held.value) : active.value]!)
const kd = (e: KeyboardEvent) => { if (keys.some((k) => k.key === e.key)) held.value = e.key }
const ku = (e: KeyboardEvent) => { if (e.key === held.value) held.value = null }
const clear = () => { held.value = null }
function listen(on: boolean) {
  const f = on ? 'addEventListener' : 'removeEventListener'
  window[f]('keydown', kd as EventListener); window[f]('keyup', ku as EventListener); window[f]('blur', clear)
  if (!on) clear()
}
watch(visible, listen)
onBeforeUnmount(() => listen(false))
</script>

<template>
  <div ref="root" class="frame">
    <div class="card body">
      <div class="keys" role="group" aria-label="Modifier keys">
        <button v-for="(k, i) in keys" :key="k.key" type="button" class="cap" :class="{ on: held ? held === k.key : active === i }" :aria-pressed="held ? held === k.key : active === i" @click="active = i">
          <span class="sym">{{ k.sym }}</span><span class="nm">{{ k.key === 'Meta' ? 'Command' : k.key === 'Alt' ? 'Option' : k.key }}</span>
        </button>
      </div>
      <div class="out" aria-live="polite">
        <span class="plus small">{{ shown.sym }} + wheel</span>
        <p :key="shown.key" class="res">{{ shown.name }}</p>
        <p class="small">{{ shown.note }}</p>
      </div>
    </div>
    <p class="caption">Hold <kbd>⇧</kbd> <kbd>⌘</kbd> <kbd>⌃</kbd> or <kbd>⌥</kbd> on your keyboard. On Windows and Linux: Shift, Ctrl, Alt.</p>
  </div>
</template>

<style scoped>
.body { padding: 20px; display: grid; gap: 20px; }
.keys { display: grid; grid-template-columns: repeat(4, minmax(0, 1fr)); gap: 8px; }
.cap { display: flex; flex-direction: column; align-items: flex-start; justify-content: space-between; height: 72px; padding: 10px 12px; border-radius: 10px; text-align: start;
  background: var(--bg-1); box-shadow: inset 0 -2px 0 var(--line-2), 0 0 0 1px var(--line-2); border: 1px solid transparent;
  transition-property: translate, box-shadow, background-color; transition-duration: 150ms; transition-timing-function: ease-out; }
.sym { font-size: 20px; line-height: 1; color: var(--text-2); }
.nm { font-size: 12px; color: var(--text-3); }
.cap.on { background: var(--accent-bg); box-shadow: inset 0 0 0 1px var(--accent); translate: 0 1px; }
.cap.on .sym, .cap.on .nm { color: var(--accent); }
.cap:active { scale: 0.96; }
@media (hover: hover) { .cap:not(.on):hover { background: var(--bg-2); } }
.out { text-align: center; padding-block: 4px 4px; }
.plus { font-family: var(--mono); font-size: 12px; }
.res { margin-block: 6px 2px; font-size: 22px; font-weight: 560; letter-spacing: -0.02em; }
@media (prefers-reduced-motion: no-preference) { .res { animation: swap 200ms ease-out; } }
@keyframes swap { from { opacity: 0; translate: 0 4px; filter: blur(2px); } }
@media (max-width: 420px) { .nm { display: none; } .cap { height: 56px; align-items: center; justify-content: center; } }
</style>
