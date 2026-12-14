<script setup lang="ts">
import type { OS } from '#shared/content'
// A platform page passes its own OS; the home page uses the visitor's.
const props = defineProps<{ fixed?: OS }>()
const seen = useOs()
const os = computed(() => props.fixed ?? seen.value)
</script>

<template>
  <section class="cta" aria-labelledby="cta-title">
    <div class="glow" aria-hidden="true" />
    <div class="wrap inner">
      <h2 id="cta-title" v-reveal class="title">Make your mouse <em class="accent">feel new.</em></h2>
      <p v-reveal="80" class="lede">Free forever, open source, and about a minute to set up.</p>
      <div v-reveal="160" class="ctas">
        <a class="btn btn-primary" :href="`/download/${os ?? 'macos'}`">{{ os ? `Download for ${osName[os]}` : 'Download for macOS' }}</a>
        <a class="btn btn-quiet" href="https://github.com/panelab/smooly" rel="noopener">Star on GitHub</a>
      </div>
    </div>
  </section>
</template>

<style scoped>
.cta { position: relative; isolation: isolate; overflow: clip; margin-block-start: clamp(96px, 12vw, 160px); padding-block: clamp(96px, 12vw, 160px); border-block-start: 1px solid var(--line); }
.glow { position: absolute; z-index: -1; inset: 0; background: radial-gradient(40% 60% at 50% 100%, oklch(1 0 0 / 0.12), transparent 70%); }
.inner { text-align: center; display: flex; flex-direction: column; align-items: center; }
.title { font-size: clamp(44px, 7vw, 96px); line-height: 0.98; letter-spacing: -0.05em; font-weight: 560; }
.title .accent { font-size: 1.08em; }
.lede { margin-inline: auto; }
.ctas { display: flex; flex-wrap: wrap; justify-content: center; gap: 12px; margin-block-start: 36px; }
</style>
