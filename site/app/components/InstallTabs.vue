<script setup lang="ts">
// Install commands per OS. Tabs follow the ARIA tabs pattern (arrow keys move between
// them); the indicator travels between tabs, the panel swaps instantly. Copy cross-fades
// its icon to a check and back after 1.6 s.
const tabs = [
  { id: 'macos', label: 'macOS', rows: [
    { k: 'Homebrew', c: 'brew tap panelab/smooly https://github.com/panelab/smooly && brew install --cask smooly' },
  ], note: 'Or download the .dmg. On first run, macOS asks for Accessibility once; updates keep the permission.' },
  { id: 'windows', label: 'Windows', rows: [
    { k: 'Scoop', c: 'scoop bucket add smooly https://github.com/panelab/smooly && scoop install smooly' },
    { k: 'PowerShell', c: 'irm https://raw.githubusercontent.com/panelab/smooly/master/install.ps1 | iex' },
  ], note: 'Or download the installer. smooly updates itself from inside the app.' },
  { id: 'linux', label: 'Linux', rows: [
    { k: 'Shell', c: 'curl -fsSL https://raw.githubusercontent.com/panelab/smooly/master/install.sh | sh' },
  ], note: 'Or download the AppImage. A Nix flake is in the repository. Works on X11 and Wayland.' },
] as const
const active = ref(0)
const tabEls = ref<HTMLElement[]>([])
const ind = reactive({ x: 0, w: 0 })
function place() { const t = tabEls.value[active.value]; if (t) { ind.x = t.offsetLeft; ind.w = t.offsetWidth } }
onMounted(() => { place(); document.fonts?.ready.then(place) })
watch(active, () => nextTick(place))
function key(e: KeyboardEvent) {
  const d = e.key === 'ArrowRight' ? 1 : e.key === 'ArrowLeft' ? -1 : 0
  if (!d) return
  e.preventDefault()
  active.value = (active.value + d + tabs.length) % tabs.length
  nextTick(() => tabEls.value[active.value]?.focus())
}
const copied = ref<string | null>(null)
let t: ReturnType<typeof setTimeout> | undefined
async function copy(c: string) {
  try { await navigator.clipboard.writeText(c) } catch { return }
  copied.value = c
  clearTimeout(t); t = setTimeout(() => { copied.value = null }, 1600)
}
onBeforeUnmount(() => clearTimeout(t))
</script>

<template>
  <div class="install card">
    <div class="tabs" role="tablist" aria-label="Operating system" @keydown="key">
      <span class="ind" aria-hidden="true" :style="{ translate: `${ind.x}px 0`, width: `${ind.w}px` }" />
      <button v-for="(tb, n) in tabs" :id="`tab-${tb.id}`" :key="tb.id" ref="tabEls" role="tab" type="button"
        :aria-selected="active === n" :aria-controls="`panel-${tb.id}`" :tabindex="active === n ? 0 : -1"
        class="tab" @click="active = n">{{ tb.label }}</button>
    </div>
    <div v-for="(tb, n) in tabs" v-show="active === n" :id="`panel-${tb.id}`" :key="tb.id" role="tabpanel" :aria-labelledby="`tab-${tb.id}`" class="panel">
      <div v-for="r in tb.rows" :key="r.k" class="cmd">
        <span class="k">{{ r.k }}</span>
        <code class="mono">{{ r.c }}</code>
        <button type="button" class="copy" :aria-label="copied === r.c ? 'Copied' : `Copy ${r.k} command`" @click="copy(r.c)">
          <span class="ic" :class="{ on: copied !== r.c }"><svg viewBox="0 0 24 24" aria-hidden="true"><rect x="8" y="8" width="12" height="12" rx="2.5" fill="none" stroke="currentColor" stroke-width="1.5"/><path d="M16 8V6.5A2.5 2.5 0 0 0 13.5 4h-7A2.5 2.5 0 0 0 4 6.5v7A2.5 2.5 0 0 0 6.5 16H8" fill="none" stroke="currentColor" stroke-width="1.5"/></svg></span>
          <span class="ic" :class="{ on: copied === r.c }"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M5 12.5l4.5 4.5L19 7.5" fill="none" stroke="currentColor" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round"/></svg></span>
        </button>
      </div>
      <p class="note">{{ tb.note }}</p>
      <div class="dl">
        <a class="btn btn-primary" :href="`/download/${tb.id}`">Download for {{ tb.label }}</a>
        <a class="btn btn-quiet" href="https://github.com/panelab/smooly/releases/latest" rel="noopener">All downloads</a>
      </div>
    </div>
    <p class="sr" aria-live="polite">{{ copied ? 'Copied to clipboard' : '' }}</p>
  </div>
</template>

<style scoped>
.install { padding: 8px; max-width: 860px; margin-inline: auto; }
.tabs { position: relative; display: flex; gap: 4px; padding: 4px; background: var(--bg); border-radius: 12px; border: 1px solid var(--line); width: max-content; max-width: 100%; }
.tab { position: relative; z-index: 1; background: none; border: 0; padding: 8px 16px; min-height: 36px; border-radius: 8px; cursor: pointer; color: var(--text-2); font-size: 14px; font-weight: 550; transition: color 150ms ease-out; -webkit-tap-highlight-color: transparent; }
.tab[aria-selected="true"] { color: var(--bg); }
.ind { position: absolute; inset-block: 4px; inset-inline-start: 0; border-radius: 8px; background: var(--text); }
@media (prefers-reduced-motion: no-preference) { .ind { transition-property: translate, width; transition-duration: 300ms; transition-timing-function: var(--ease-out); } }
@media (hover: hover) { .tab[aria-selected="false"]:hover { color: var(--text); } }
.panel { padding: 20px 14px 14px; }
.cmd { display: grid; grid-template-columns: 96px minmax(0, 1fr) auto; align-items: center; gap: 12px; padding: 10px 10px 10px 14px; background: var(--bg); border: 1px solid var(--line); border-radius: 10px; }
.cmd + .cmd { margin-block-start: 8px; }
.k { color: var(--text-3); font-size: 13px; }
code { font-size: 13.5px; overflow-x: auto; white-space: nowrap; scrollbar-width: none; color: var(--text); }
.copy { position: relative; width: 36px; height: 36px; border-radius: 8px; border: 0; background: transparent; color: var(--text-2); cursor: pointer; transition-property: background-color, color, scale; transition-duration: 150ms; transition-timing-function: ease-out; -webkit-tap-highlight-color: transparent; }
.copy:active { scale: 0.96; }
@media (hover: hover) { .copy:hover { background: var(--bg-2); color: var(--text); } }
.ic { position: absolute; inset: 0; display: grid; place-items: center; opacity: 0; scale: 0.25; filter: blur(4px);
  transition-property: opacity, scale, filter; transition-duration: 300ms; transition-timing-function: var(--ease-out); }
.ic.on { opacity: 1; scale: 1; filter: blur(0); }
@media (prefers-reduced-motion: reduce) { .ic { scale: 1; filter: none; } }
.ic svg { width: 18px; height: 18px; }
.note { color: var(--text-2); font-size: 14px; margin: 16px 0 0; }
.dl { display: flex; flex-wrap: wrap; gap: 12px; margin-block-start: 20px; }
.sr { position: absolute; width: 1px; height: 1px; overflow: hidden; clip-path: inset(50%); white-space: nowrap; }
@media (max-width: 560px) { .cmd { grid-template-columns: minmax(0, 1fr) auto; } .k { grid-column: 1 / -1; } }
</style>
