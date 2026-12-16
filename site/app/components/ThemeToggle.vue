<script setup lang="ts">
// Light or dark. The page follows the system until the visitor picks; the pick is stored
// and applied before first paint by the inline script in nuxt.config.
const dark = ref(false)
const ready = ref(false)
onMounted(() => {
  const t = document.documentElement.dataset.theme
  dark.value = t ? t === 'dark' : window.matchMedia('(prefers-color-scheme: dark)').matches
  ready.value = true
})
function flip() {
  dark.value = !dark.value
  const t = dark.value ? 'dark' : 'light'
  const root = document.documentElement
  root.classList.add('no-transitions')
  root.dataset.theme = t
  void root.offsetHeight                       // flush styles with transitions off
  requestAnimationFrame(() => requestAnimationFrame(() => root.classList.remove('no-transitions')))
  try { localStorage.setItem('theme', t) } catch {}
}
</script>

<template>
  <button class="theme" type="button" :class="{ dark, ready }" :aria-label="dark ? 'Switch to light theme' : 'Switch to dark theme'" @click="flip">
    <svg class="sun" viewBox="0 0 20 20" aria-hidden="true"><circle cx="10" cy="10" r="3.5" fill="none" stroke="currentColor" stroke-width="1.5" /><path d="M10 1.75v1.5M10 16.75v1.5M1.75 10h1.5M16.75 10h1.5M4.17 4.17l1.06 1.06M14.77 14.77l1.06 1.06M4.17 15.83l1.06-1.06M14.77 5.23l1.06-1.06" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" /></svg>
    <svg class="moon" viewBox="0 0 20 20" aria-hidden="true"><path d="M16.5 12.2A6.75 6.75 0 0 1 7.8 3.5a6.75 6.75 0 1 0 8.7 8.7Z" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linejoin="round" /></svg>
  </button>
</template>

<style scoped>
.theme { position: relative; width: 32px; height: 32px; border-radius: 8px; display: grid; place-items: center; color: var(--text-3); transition: color 150ms ease, background-color 150ms ease; }
.theme svg { grid-area: 1 / 1; width: 18px; height: 18px; transition-property: opacity, scale, filter; transition-duration: 300ms; transition-timing-function: cubic-bezier(0.2, 0, 0, 1); }
.theme:not(.ready) svg { transition: none; }
.moon, .dark .sun { opacity: 0; scale: 0.25; filter: blur(4px); }
.dark .moon { opacity: 1; scale: 1; filter: blur(0); }
.theme { transition-property: color, background-color, scale; }
.theme:active { scale: 0.96; }
@media (hover: hover) { .theme:hover { color: var(--text); background: var(--bg-2); } }
</style>
