<script setup lang="ts">
import { REPO, RELEASES } from '#shared/content'
const { public: { version } } = useRuntimeConfig()
</script>

<template>
  <footer class="foot">
    <div class="col inner">
      <div class="brand"><LogoMark class="mark" /><span>smooly</span><span v-if="version" class="ver mono">v{{ version }}</span></div>
      <nav class="links" aria-label="Footer">
        <NuxtLink to="/mac">Mac</NuxtLink>
        <NuxtLink to="/windows">Windows</NuxtLink>
        <NuxtLink to="/linux">Linux</NuxtLink>
        <a :href="REPO">GitHub</a>
        <a :href="RELEASES">Releases</a>
        <a href="/llms.txt">llms.txt</a>
      </nav>
    </div>
    <p class="col small legal">Free and open source under the MIT License. Made by panelab.</p>
  </footer>
</template>

<style scoped>
.foot { margin-block-start: 160px; padding-block: 32px 48px; border-block-start: 1px solid var(--line); }
.inner { display: flex; align-items: center; justify-content: space-between; gap: 16px; flex-wrap: wrap; }
.brand { display: flex; align-items: center; gap: 8px; font-weight: 600; letter-spacing: -0.02em; }
.mark { width: 20px; height: 20px; color: var(--text); }
.ver { color: var(--text-3); font-weight: 400; font-size: 12px; }
.links { display: flex; flex-wrap: wrap; gap: 4px 18px; font-size: 14px; color: var(--text-3); }
.links a { transition: color 150ms ease; }
@media (hover: hover) { .links a:hover { color: var(--text); } }
.legal { margin-block-start: 16px; }
</style>
