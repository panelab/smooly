<script setup lang="ts">
import { REPO } from '#shared/content'
const { public: { version } } = useRuntimeConfig()
</script>

<template>
  <section class="hero" aria-labelledby="hero-title">
    <div class="col center">
      <LogoMark class="icon enter" />
      <h1 id="hero-title" class="title enter" style="--i: 1">Any mouse,<br>trackpad smooth.</h1>
      <p class="p sub enter" style="--i: 2">
        smooly turns the notches of any mouse wheel into a glide, gives every button a dozen jobs,
        and lets a click and drag swipe between Spaces like three fingers would.
        One small native app for macOS, Windows and Linux.
      </p>
      <div class="ctas enter" style="--i: 3">
        <DownloadButton />
        <a class="btn btn-ghost" :href="REPO">
          <svg viewBox="0 0 16 16" aria-hidden="true"><path fill="currentColor" d="M8 1.2l1.9 4.1 4.5.5-3.3 3 .9 4.4L8 11l-4 2.2.9-4.4-3.3-3 4.5-.5Z" /></svg>
          Star on GitHub
        </a>
      </div>
      <p class="meta small enter" style="--i: 4">Free and open source<span aria-hidden="true">·</span>No account<span aria-hidden="true">·</span><span v-if="version" class="tnum">v{{ version }}</span><template v-else>MIT</template></p>
    </div>
    <div class="wide demo enter" style="--i: 5">
      <ScrollDemo />
    </div>
  </section>
</template>

<style scoped>
.hero { padding-block-start: clamp(64px, 12vw, 128px); }
.center { display: flex; flex-direction: column; align-items: center; text-align: center; }
.icon { width: 56px; height: 56px; color: var(--text); border-radius: 14px; box-shadow: 0 8px 24px -8px #00000040; }
.title { margin-block-start: 28px; font-size: clamp(34px, 7vw, 44px); line-height: 1.08; letter-spacing: -0.038em; font-weight: 580; text-wrap: balance; }
.sub { margin-block-start: 18px; max-width: 520px; }
.ctas { display: flex; flex-wrap: wrap; justify-content: center; gap: 10px; margin-block-start: 28px; }
.meta { margin-block-start: 16px; display: flex; gap: 8px; flex-wrap: wrap; justify-content: center; }
.demo { margin-block-start: 64px; }
</style>
