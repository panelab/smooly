<script setup lang="ts">
import { REPO } from '#shared/content'
// The bar is clear over the hero and gains a backdrop once the page moves. A sentinel at
// the top drives it, so nothing runs per scroll event.
const scrolled = ref(false)
onMounted(() => {
  const el = document.getElementById('top-sentinel')
  if (!el) return
  const io = new IntersectionObserver(([e]) => { scrolled.value = !e?.isIntersecting })
  io.observe(el)
  onBeforeUnmount(() => io.disconnect())
})
const route = useRoute()
const home = computed(() => route.path === '/')
</script>

<template>
  <header class="bar" :class="{ scrolled }">
    <div class="inner">
      <NuxtLink to="/" class="brand" aria-label="smooly home"><LogoMark class="mark" /><span>smooly</span></NuxtLink>
      <nav class="nav" aria-label="Main">
        <NuxtLink :to="home ? '#scrolling' : '/#scrolling'" class="hide-sm">Features</NuxtLink>
        <NuxtLink :to="home ? '#platforms' : '/#platforms'" class="hide-sm">Platforms</NuxtLink>
        <NuxtLink :to="home ? '#faq' : '/#faq'" class="hide-sm">FAQ</NuxtLink>
        <a :href="REPO" class="gh" aria-label="smooly on GitHub">
          <svg viewBox="0 0 16 16" aria-hidden="true"><path fill="currentColor" d="M8 0a8 8 0 0 0-2.53 15.59c.4.07.55-.17.55-.38v-1.34c-2.23.48-2.7-1.07-2.7-1.07-.36-.93-.89-1.17-.89-1.17-.73-.5.05-.49.05-.49.8.06 1.23.83 1.23.83.72 1.22 1.87.87 2.33.67.07-.52.28-.87.5-1.07-1.78-.2-3.65-.89-3.65-3.95 0-.87.31-1.59.82-2.15-.08-.2-.36-1.02.08-2.12 0 0 .67-.21 2.2.82a7.6 7.6 0 0 1 4 0c1.53-1.04 2.2-.82 2.2-.82.44 1.1.16 1.92.08 2.12.51.56.82 1.28.82 2.15 0 3.07-1.87 3.75-3.66 3.95.29.25.54.73.54 1.48v2.2c0 .21.15.46.55.38A8 8 0 0 0 8 0Z" /></svg>
        </a>
        <ThemeToggle />
        <NuxtLink :to="home ? '#install' : '/#install'" class="btn btn-primary get">Download</NuxtLink>
      </nav>
    </div>
  </header>
</template>

<style scoped>
.bar { position: sticky; top: 0; z-index: 50; height: var(--header-h); transition: background-color 200ms ease, box-shadow 200ms ease; }
.bar.scrolled { background: color-mix(in srgb, var(--bg) 82%, transparent); backdrop-filter: blur(12px) saturate(1.4); -webkit-backdrop-filter: blur(12px) saturate(1.4); box-shadow: 0 1px 0 var(--line); }
.inner { width: min(100% - 2 * var(--pad), 960px); height: 100%; margin-inline: auto; display: flex; align-items: center; justify-content: space-between; gap: 16px; }
.brand { display: flex; align-items: center; gap: 9px; font-weight: 600; font-size: 16px; letter-spacing: -0.02em; }
.mark { width: 24px; height: 24px; color: var(--text); }
.nav { display: flex; align-items: center; gap: 4px; font-size: 14px; color: var(--text-3); }
.nav > a:not(.btn) { padding: 6px 10px; border-radius: 8px; transition: color 150ms ease, background-color 150ms ease; }
.gh { display: grid; place-items: center; width: 32px; height: 32px; padding: 0 !important; }
.gh svg { width: 17px; height: 17px; }
.get { height: 32px; padding-inline: 13px; font-size: 14px; margin-inline-start: 6px; }
@media (hover: hover) { .nav > a:not(.btn):hover { color: var(--text); background: var(--bg-2); } }
@media (max-width: 560px) { .hide-sm { display: none; } }
</style>
