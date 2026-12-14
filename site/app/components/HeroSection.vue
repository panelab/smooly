<script setup lang="ts">
import { stats } from '#shared/content'
const os = useOs()
</script>

<template>
  <section class="hero" aria-labelledby="hero-title">
    <div class="glow" aria-hidden="true" />
    <div class="lines" aria-hidden="true" />
    <div class="wrap stage inner">
      <p class="label" style="--i: 0"><b>v{{ $config.public.version }}</b> · Free and open source · macOS, Windows, Linux</p>
      <h1 id="hero-title" style="--i: 1">Any mouse,<br><em class="accent">trackpad smooth.</em></h1>
      <p class="sub" style="--i: 2">
        smooly is a small native app that gives any mouse momentum scrolling, a dozen jobs for every button and
        trackpad-style swipes between Spaces and desktops. For macOS, Windows and Linux.
      </p>
      <div class="ctas" style="--i: 3">
        <a class="btn btn-primary" :href="`/download/${os ?? 'macos'}`">
          <svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 4v11m0 0l-4.5-4.5M12 15l4.5-4.5M5 19.5h14" fill="none" stroke="currentColor" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round" /></svg>
          <span>{{ os ? `Download for ${osName[os]}` : 'Download for macOS' }}</span>
        </a>
        <NuxtLink class="btn btn-quiet" to="#install">Homebrew, Scoop, AUR, Nix</NuxtLink>
      </div>
      <p class="meta" style="--i: 4">
        Pages for
        <NuxtLink class="link" to="/mac">Mac</NuxtLink>,
        <NuxtLink class="link" to="/windows">Windows</NuxtLink> and
        <NuxtLink class="link" to="/linux">Linux</NuxtLink>. MIT licensed, no account, no telemetry.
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
          <dd><span class="num mono tnum">{{ s.n }}<small>{{ s.u }}</small></span><span class="d">{{ s.d }}</span></dd>
        </div>
      </dl>
    </div>
  </section>
</template>

<style scoped>
.hero { position: relative; isolation: isolate; padding-block-start: clamp(80px, 13vw, 160px); overflow: clip; }
.glow { position: absolute; z-index: -1; inset-inline: 0; inset-block-start: -20%; height: 90%;
  background: radial-gradient(45% 50% at 50% 30%, oklch(1 0 0 / 0.12), transparent 70%); }
.lines { position: absolute; z-index: -1; inset: 0;
  background-image: linear-gradient(var(--line) 1px, transparent 1px), linear-gradient(90deg, var(--line) 1px, transparent 1px);
  background-size: 72px 72px; background-position: center top;
  mask-image: radial-gradient(55% 40% at 50% 12%, #000 0%, transparent 75%);
  -webkit-mask-image: radial-gradient(55% 40% at 50% 12%, #000 0%, transparent 75%); opacity: 0.5; }
.inner { text-align: center; display: flex; flex-direction: column; align-items: center; }
h1 { margin-block-start: 28px; font-size: clamp(52px, 10vw, 128px); line-height: 0.95; letter-spacing: -0.055em; font-weight: 600; }
h1 .accent { font-size: 1.1em; letter-spacing: -0.03em; color: oklch(0.82 0 0); }
.sub { margin: 30px 0 0; max-width: 54ch; color: var(--text-2); font-size: clamp(17px, 1.7vw, 20px); }
.ctas { margin-block-start: 38px; display: flex; flex-wrap: wrap; gap: 12px; justify-content: center; }
.meta { margin: 22px 0 0; color: var(--text-3); font-size: 14px; }
.shot-wrap { position: relative; margin-block-start: clamp(56px, 8vw, 96px); max-width: 820px; }
.hero-shot { margin: 0; max-height: 620px; }
.fade { position: absolute; inset-inline: 0; inset-block-end: -1px; height: 45%; background: linear-gradient(transparent, var(--bg) 92%); pointer-events: none; }
.stats { position: relative; display: grid; grid-template-columns: repeat(4, minmax(0, 1fr)); margin: -40px 0 0; border-block: 1px solid var(--line); }
.stat { padding: 28px 24px 30px; }
.stat + .stat { border-inline-start: 1px solid var(--line); }
dd { margin: 0; display: flex; flex-direction: column; gap: 6px; }
.num { font-size: clamp(32px, 4vw, 48px); line-height: 1; letter-spacing: -0.04em; font-weight: 500; }
.num small { font-size: 0.5em; color: var(--text-3); margin-inline-start: 4px; letter-spacing: 0; }
.d { color: var(--text-2); font-size: 14px; }
@media (max-width: 760px) {
  .stats { grid-template-columns: repeat(2, minmax(0, 1fr)); }
  .stat:nth-child(3) { border-inline-start: 0; }
  .stat:nth-child(n + 3) { border-block-start: 1px solid var(--line); }
}
</style>
