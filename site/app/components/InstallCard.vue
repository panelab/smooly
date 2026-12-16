<script setup lang="ts">
// The "price" card: free, what you get, and the install command for each system with a
// copy button. The tab follows the visitor's OS once known.
import { platforms, type OS } from '#shared/content'
const props = defineProps<{ only?: OS }>()
const guessed = useOs()
const tab = ref<OS>(props.only ?? 'macos')
watch(guessed, (o) => { if (o && !props.only) tab.value = o }, { immediate: true })
const tabs = (['macos', 'windows', 'linux'] as OS[]).filter((o) => !props.only || o === props.only)
const p = computed(() => platforms[tab.value])
const copied = ref<string | null>(null)
let t = 0
async function copy(c: string) {
  try { await navigator.clipboard.writeText(c) } catch { return }
  copied.value = c
  clearTimeout(t); t = window.setTimeout(() => { copied.value = null }, 1600)
}
onBeforeUnmount(() => clearTimeout(t))
const perks = ['Smooth scrolling for any wheel', 'Every button, 65+ actions, gestures and macros', 'Per-app and per-mouse profiles', 'Signed automatic updates', 'No account, ads or telemetry']
</script>

<template>
  <div class="frame">
    <div class="card body">
      <div class="price-row">
        <div>
          <p class="price">Free<span class="small"> forever, MIT licensed</span></p>
          <ul class="perks">
            <li v-for="k in perks" :key="k"><svg viewBox="0 0 16 16" aria-hidden="true"><path d="M3.5 8.5l3 3 6-7" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" /></svg>{{ k }}</li>
          </ul>
        </div>
      </div>
      <div v-if="tabs.length > 1" class="seg tabs" role="tablist" aria-label="Your system">
        <button v-for="o in tabs" :key="o" type="button" role="tab" :aria-selected="tab === o" @click="tab = o">{{ osName[o] }}</button>
      </div>
      <div class="cmds" role="tabpanel">
        <div v-for="i in p.install" :key="p.slug + i.k" class="cmd">
          <span class="k small">{{ i.k }}</span>
          <code class="c mono">{{ i.c }}</code>
          <button type="button" class="copy" :class="{ done: copied === i.c }" :aria-label="copied === i.c ? 'Copied' : `Copy the ${i.k} command`" @click="copy(i.c)">
            <svg class="ic-copy" viewBox="0 0 16 16" aria-hidden="true"><rect x="5.25" y="5.25" width="8" height="8" rx="2" fill="none" stroke="currentColor" stroke-width="1.5" /><path d="M10.75 3.25v-.5a1.5 1.5 0 0 0-1.5-1.5h-5a2 2 0 0 0-2 2v5a1.5 1.5 0 0 0 1.5 1.5h.5" fill="none" stroke="currentColor" stroke-width="1.5" /></svg>
            <svg class="ic-done" viewBox="0 0 16 16" aria-hidden="true"><path d="M3.5 8.5l3 3 6-7" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" /></svg>
          </button>
        </div>
      </div>
      <p class="small note">{{ p.note }}</p>
      <div class="actions">
        <DownloadButton :os="tab" />
        <span class="small">{{ p.requires }}</span>
      </div>
    </div>
  </div>
</template>

<style scoped>
.body { padding: 24px; display: grid; gap: 20px; }
.price { font-size: 32px; font-weight: 580; letter-spacing: -0.03em; line-height: 1; }
.price .small { font-size: 14px; letter-spacing: 0; font-weight: 400; margin-inline-start: 8px; }
.perks { list-style: none; margin: 16px 0 0; padding: 0; display: grid; gap: 8px; font-size: 15px; color: var(--text-2); }
.perks li { display: flex; align-items: center; gap: 10px; }
.perks svg { width: 16px; height: 16px; color: var(--ok); flex: none; }
.tabs { justify-self: start; }
.cmds { display: grid; gap: 8px; }
.cmd { display: grid; grid-template-columns: minmax(0, 1fr) auto; align-items: center; gap: 2px 8px; padding: 10px 6px 10px 12px; border-radius: 10px; background: var(--bg-1); box-shadow: inset 0 0 0 1px var(--line); }
.k { grid-column: 1; font-size: 12px; }
.c { grid-column: 1; font-size: 13px; line-height: 1.55; color: var(--text); white-space: pre-wrap; overflow-wrap: anywhere; }
.copy { grid-column: 2; grid-row: 1 / 3; width: 32px; height: 32px; display: grid; place-items: center; border-radius: 8px; color: var(--text-3);
  transition-property: color, background-color, scale; transition-duration: 150ms; transition-timing-function: ease-out; }
.copy:active { scale: 0.96; }
@media (hover: hover) { .copy:hover { color: var(--text); background: var(--bg-2); } }
.copy svg { grid-area: 1 / 1; width: 16px; height: 16px; transition-property: opacity, scale, filter; transition-duration: 300ms; transition-timing-function: cubic-bezier(0.2, 0, 0, 1); }
.ic-done, .done .ic-copy { opacity: 0; scale: 0.25; filter: blur(4px); }
.done .ic-done { opacity: 1; scale: 1; filter: blur(0); color: var(--ok); }
.note { margin-top: -6px; }
.actions { display: flex; align-items: center; gap: 14px; flex-wrap: wrap; padding-top: 18px; border-top: 1px solid var(--line); }
</style>
