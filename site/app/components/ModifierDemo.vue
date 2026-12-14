<script setup lang="ts">
// Four keycaps; holding the real key lights its cap. Key listeners exist only while the
// demo is on screen, so the rest of the page pays nothing for it.
import { modifiers as keys } from '#shared/content'
const root = ref<HTMLElement | null>(null)
const visible = useVisible(root)
const held = ref(new Set<string>())
function set(k: string, on: boolean) {
  if (!keys.some((x) => x.key === k)) return
  const s = new Set(held.value); on ? s.add(k) : s.delete(k); held.value = s
}
const kd = (e: KeyboardEvent) => set(e.key, true)
const ku = (e: KeyboardEvent) => set(e.key, false)
const clear = () => { held.value = new Set() }
function listen(on: boolean) {
  if (on) {
    window.addEventListener('keydown', kd); window.addEventListener('keyup', ku); window.addEventListener('blur', clear)
  } else {
    window.removeEventListener('keydown', kd); window.removeEventListener('keyup', ku); window.removeEventListener('blur', clear); clear()
  }
}
watch(visible, listen)
onBeforeUnmount(() => listen(false))
</script>

<template>
  <div ref="root" class="mods">
    <div class="row">
      <div v-for="k in keys" :key="k.key" class="key" :class="{ on: held.has(k.key) }">
        <kbd class="cap" :aria-label="k.key">{{ k.sym }}</kbd>
        <p class="name">{{ k.name }}</p>
        <p class="note">{{ k.note }}</p>
      </div>
    </div>
    <p class="try">Hold <kbd>⇧</kbd> <kbd>⌘</kbd> <kbd>⌃</kbd> or <kbd>⌥</kbd> now to light a key. These are the macOS defaults; any key can take any job, and Windows and Linux use Shift, Ctrl and Alt.</p>
  </div>
</template>

<style scoped>
.row { display: grid; grid-template-columns: repeat(4, minmax(0, 1fr)); gap: 24px; }
.cap { width: 88px; height: 76px; display: grid; place-items: center; border-radius: 14px;
  font: 400 30px/1 var(--sans);
  background: linear-gradient(oklch(0.2 0 0), oklch(0.14 0 0)); border: 1px solid var(--line-2);
  box-shadow: inset 0 -4px 0 oklch(0 0 0 / 0.55), inset 0 1px 0 oklch(1 0 0 / 0.08);
  transition-property: scale, background, color, box-shadow; transition-duration: 150ms; transition-timing-function: ease-out; }
.key.on .cap { background: var(--text); color: var(--bg); scale: 0.96; box-shadow: inset 0 -1px 0 oklch(0 0 0 / 0.3), 0 0 40px oklch(1 0 0 / 0.25); }
.name { margin: 18px 0 0; font-weight: 560; font-size: 15px; }
.note { margin: 2px 0 0; color: var(--text-3); font-size: 14px; }
.try { margin: 24px 0 0; color: var(--text-3); font-size: 14px; }
.try kbd { font: 13px var(--mono); color: var(--text-2); padding: 1px 6px; border: 1px solid var(--line-2); border-radius: 6px; }
@media (max-width: 560px) { .row { grid-template-columns: repeat(2, minmax(0, 1fr)); } }
</style>
