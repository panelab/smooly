<script setup lang="ts">
// Sticky header: transparent over the hero, a hairline and blurred black once the page
// scrolls. A sentinel + IntersectionObserver flips it, so no scroll listener runs.
const scrolled = ref(false)
let io: IntersectionObserver | null = null
onMounted(() => {
  const s = document.getElementById('top-sentinel')
  if (!s) return
  io = new IntersectionObserver(([e]) => { scrolled.value = !e?.isIntersecting })
  io.observe(s)
})
onBeforeUnmount(() => io?.disconnect())
</script>

<template>
  <header class="header material" :class="{ scrolled }">
    <div class="wrap row">
      <NuxtLink to="/" class="brand" aria-label="smooly home">
        <img src="/favicon.svg" alt="" width="24" height="24">
        <span>smooly</span>
      </NuxtLink>
      <nav aria-label="Sections" class="nav">
        <NuxtLink to="/#scrolling">Features</NuxtLink>
        <NuxtLink to="/mac">Mac</NuxtLink>
        <NuxtLink to="/windows">Windows</NuxtLink>
        <NuxtLink to="/linux">Linux</NuxtLink>
        <NuxtLink to="/#faq">FAQ</NuxtLink>
      </nav>
      <a class="btn btn-quiet gh" href="https://github.com/panelab/smooly" rel="noopener" aria-label="smooly on GitHub">
        <svg viewBox="0 0 24 24" aria-hidden="true"><path fill="currentColor" d="M12 .5a11.5 11.5 0 0 0-3.64 22.41c.58.1.79-.25.79-.56v-2c-3.2.7-3.88-1.37-3.88-1.37-.53-1.33-1.28-1.69-1.28-1.69-1.05-.71.08-.7.08-.7 1.16.08 1.77 1.19 1.77 1.19 1.03 1.77 2.7 1.26 3.36.96.1-.75.4-1.26.73-1.55-2.55-.29-5.24-1.28-5.24-5.69 0-1.26.45-2.28 1.19-3.09-.12-.29-.52-1.46.11-3.05 0 0 .97-.31 3.17 1.18a11 11 0 0 1 5.77 0c2.2-1.49 3.17-1.18 3.17-1.18.63 1.59.23 2.76.11 3.05.74.81 1.19 1.83 1.19 3.09 0 4.42-2.69 5.39-5.26 5.68.41.36.78 1.06.78 2.14v3.17c0 .31.21.67.8.56A11.5 11.5 0 0 0 12 .5z"/></svg>
        <span>GitHub</span>
      </a>
      <NuxtLink class="btn btn-primary dl" to="/#install">Download</NuxtLink>
    </div>
  </header>
</template>

<style scoped>
.header {
  position: sticky; inset-block-start: 0; z-index: 50; height: var(--header-h);
  /* A translucent material the page scrolls under, like Apple's global nav. Once
     content is beneath it, a soft edge fades in instead of a hard divider. */
  background: oklch(0.1 0 0 / 0.8);
  backdrop-filter: blur(20px) saturate(180%); -webkit-backdrop-filter: blur(20px) saturate(180%);
}
.header::after { content: ""; position: absolute; inset-inline: 0; inset-block-start: 100%; height: 16px; pointer-events: none;
  background: linear-gradient(oklch(0 0 0 / 0.5), transparent); opacity: 0; transition: opacity 250ms ease-out; }
.header.scrolled::after { opacity: 1; }
.row { height: 100%; display: flex; align-items: center; gap: 12px; }
.nav { margin-inline-end: 12px; }
.brand { display: inline-flex; align-items: center; gap: 10px; font-weight: 600; letter-spacing: -0.02em; font-size: 1.1875rem; }
.brand img { border-radius: 6px; }
.nav { display: flex; gap: 4px; margin-inline-start: auto; }
.nav a { padding: 8px 12px; border-radius: 999px; color: var(--text-2); font-size: 0.875rem; letter-spacing: -0.01em; transition: color 150ms ease-out, background-color 150ms ease-out; }
.gh, .dl { min-height: 36px; padding-inline: 14px; font-size: 14px; }
.nav a.router-link-exact-active { color: var(--text); }
@media (hover: hover) { .nav a:hover { color: var(--text); background: var(--bg-2); } }
@media (max-width: 820px) { .nav { display: none; } .gh { margin-inline-start: auto; } }
@media (max-width: 420px) { .gh span { display: none; } }
</style>
