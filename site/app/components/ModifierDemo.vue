<script setup lang="ts">
// The app's Keyboard modifiers grid. Holding the real key lights its tile (keydown /
// keyup on the window, only while this section is on screen).
const keys = [
  { key: 'Shift', sym: '⇧', name: 'Scroll horizontally', note: 'Wheel moves sideways' },
  { key: 'Meta', sym: '⌘', name: 'Zoom in or out', note: 'Smooth, pinch-like zoom' },
  { key: 'Control', sym: '⌃', name: 'Scroll swiftly', note: 'Covers long pages fast' },
  { key: 'Alt', sym: '⌥', name: 'Scroll precisely', note: 'A fraction of a notch' },
]
const held = ref(new Set<string>())
const root = ref<HTMLElement | null>(null)
const visible = useVisible(root)
const set = (k: string, on: boolean) => {
  if (!keys.some((x) => x.key === k)) return
  const s = new Set(held.value); on ? s.add(k) : s.delete(k); held.value = s
}
const kd = (e: KeyboardEvent) => set(e.key, true)
const ku = (e: KeyboardEvent) => set(e.key, false)
const clear = () => { held.value = new Set() }
watch(visible, (v) => {
  if (v) { window.addEventListener('keydown', kd); window.addEventListener('keyup', ku); window.addEventListener('blur', clear) }
  else { window.removeEventListener('keydown', kd); window.removeEventListener('keyup', ku); window.removeEventListener('blur', clear); clear() }
})
onBeforeUnmount(() => { window.removeEventListener('keydown', kd); window.removeEventListener('keyup', ku); window.removeEventListener('blur', clear) })
</script>

<template>
  <div ref="root" class="grid">
    <div v-for="k in keys" :key="k.key" class="tile card" :class="{ on: held.has(k.key) }">
      <kbd class="cap" :aria-label="k.key">{{ k.sym }}</kbd>
      <div>
        <p class="name">{{ k.name }}</p>
        <p class="note">{{ k.note }}</p>
      </div>
    </div>
    <p class="try">Try it: hold <kbd>⇧</kbd>, <kbd>⌘</kbd>, <kbd>⌃</kbd> or <kbd>⌥</kbd> now. On Windows and Linux it's Shift, Ctrl and Alt.</p>
  </div>
</template>

<style scoped>
.grid { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 14px; }
.tile { display: flex; align-items: center; gap: 18px; padding: 18px; transition: background-color 150ms ease-out, border-color 150ms ease-out; }
.cap { flex: none; width: 58px; height: 58px; display: grid; place-items: center; border-radius: 12px; font: 500 24px/1 ui-sans-serif, -apple-system, sans-serif;
  background: var(--bg-2); border: 1px solid var(--line-2); box-shadow: inset 0 -3px 0 oklch(0 0 0 / 0.5), 0 1px 0 oklch(1 0 0 / 0.06);
  transition-property: scale, background-color, color, box-shadow; transition-duration: 150ms; transition-timing-function: ease-out; }
.name { margin: 0; font-weight: 600; }
.note { margin: 2px 0 0; color: var(--text-2); font-size: 14px; }
.tile.on { background: oklch(0.2 0 0); border-color: var(--line-2); }
.tile.on .cap { background: var(--text); color: var(--bg); scale: 0.96; box-shadow: inset 0 -1px 0 oklch(0 0 0 / 0.3); }
.try { grid-column: 1 / -1; margin: 6px 0 0; color: var(--text-3); font-size: 14px; }
.try kbd { font: inherit; color: var(--text-2); padding: 1px 6px; border: 1px solid var(--line-2); border-radius: 6px; }
@media (max-width: 640px) { .grid { grid-template-columns: minmax(0, 1fr); } }
</style>
