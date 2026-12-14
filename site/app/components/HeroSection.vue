<script setup lang="ts">
import { stats } from '#shared/content'
const os = useOs()
</script>

<template>
  <section class="hero" aria-labelledby="hero-title">
    <div class="glow" aria-hidden="true" />
    <div class="wrap stage inner">
      <p class="eyebrow" style="--i: 0">smooly {{ $config.public.version }}</p>
      <h1 id="hero-title" style="--i: 1">Any mouse.<br><em class="accent">Trackpad smooth.</em></h1>
      <p class="sub" style="--i: 2">
        smooly is a small native app that gives any mouse momentum scrolling, a dozen jobs for every button and
        trackpad-style swipes between Spaces and desktops. For macOS, Windows and Linux.
      </p>
      <div class="ctas" style="--i: 3">
        <a class="btn btn-primary" :href="`/download/${os ?? 'macos'}`">
          <svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 4v11m0 0l-4.5-4.5M12 15l4.5-4.5M5 19.5h14" fill="none" stroke="currentColor" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round" /></svg>
          <span>{{ os ? `Download for ${osName[os]}` : 'Download for macOS' }}</span>
        </a>
        <NuxtLink class="more" to="#tour">See how it works</NuxtLink>
      </div>
      <p class="meta" style="--i: 4">
        Free and open source for
        <NuxtLink class="link" to="/mac">Mac</NuxtLink>,
        <NuxtLink class="link" to="/windows">Windows</NuxtLink> and
        <NuxtLink class="link" to="/linux">Linux</NuxtLink>. No account, no telemetry.
      </p>
    </div>

    <div class="wrap shot-wrap">
      <figure class="window tilt hero-shot">
        <img src="/shots/buttons.webp" width="1160" height="1280" alt="The smooly settings window, Buttons page: the middle button set to Click and Drag with flick gestures for Task View, Show desktop and switching desktops" fetchpriority="high" decoding="async">
      </figure>
      <div class="fade" aria-hidden="true" />
    </div>

    <div class="wrap">
      <dl class="stats">
        <div v-for="(s, n) in stats" :key="s.d" v-reveal="n * 80" class="stat">
          <dt class="sr-only">{{ s.d }}</dt>
          <dd><span class="num tnum">{{ s.n }}<small>{{ s.u }}</small></span><span class="d">{{ s.d }}</span></dd>
        </div>
      </dl>
    </div>
  </section>
</template>

<style scoped>
.hero { position: relative; isolation: isolate; padding-block-start: clamp(64px, 10vw, 128px); overflow: clip; }
.glow { position: absolute; z-index: -1; inset-inline: 0; inset-block-start: 30%; height: 70%;
  background: radial-gradient(50% 45% at 50% 50%, oklch(1 0 0 / 0.1), transparent 70%); }
.inner { text-align: center; display: flex; flex-direction: column; align-items: center; }
.eyebrow { margin: 0; font-size: clamp(1.0625rem, 1.6vw, 1.5rem); font-weight: 600; letter-spacing: -0.02em; color: var(--text-2); }
h1 { margin-block-start: 12px; font-size: clamp(3.5rem, 10vw, 8rem); line-height: 1.0; letter-spacing: -0.045em; font-weight: 700; }
.sub { margin: 28px 0 0; max-width: 40ch; color: var(--text-2); font-size: clamp(1.1875rem, 1.9vw, 1.5rem); line-height: 1.4; letter-spacing: -0.015em; font-weight: 450; }
.ctas { margin-block-start: 36px; display: flex; flex-wrap: wrap; gap: 28px; align-items: center; justify-content: center; }
.meta { margin: 24px 0 0; color: var(--text-3); font-size: 0.875rem; }
.shot-wrap { position: relative; margin-block-start: clamp(56px, 8vw, 104px); max-width: 860px; }
.hero-shot { margin: 0; max-height: 640px; }
.fade { position: absolute; inset-inline: 0; inset-block-end: -1px; height: 40%; background: linear-gradient(transparent, var(--bg) 92%); pointer-events: none; }
.stats { position: relative; display: grid; grid-template-columns: repeat(4, minmax(0, 1fr)); gap: 32px; margin: -24px 0 0; padding-block: 8px 0; }
.stat { padding: 0; text-align: center; }
dd { margin: 0; display: flex; flex-direction: column; gap: 8px; align-items: center; }
.num { font-family: var(--display); font-size: clamp(2.5rem, 5vw, 4rem); line-height: 1; letter-spacing: -0.04em; font-weight: 700; }
.num small { font-size: 0.45em; color: var(--text-3); margin-inline-start: 4px; letter-spacing: -0.01em; font-weight: 600; }
.d { color: var(--text-3); font-size: 0.9375rem; font-weight: 500; }
@media (max-width: 760px) { .stats { grid-template-columns: repeat(2, minmax(0, 1fr)); row-gap: 40px; } }
</style>
