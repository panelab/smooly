<script setup lang="ts">
// The OS guess runs after mount only, so the prerendered HTML is identical for every
// visitor (cacheable) and hydration never mismatches. Before it runs, the button says
// "Download" and goes to the macOS build, the most common visitor.
type OS = 'macos' | 'windows' | 'linux'
const names: Record<OS, string> = { macos: 'macOS', windows: 'Windows', linux: 'Linux' }
const os = ref<OS | null>(null)
onMounted(() => {
  const p = ((navigator as any).userAgentData?.platform || navigator.userAgent || '').toLowerCase()
  os.value = p.includes('win') ? 'windows' : p.includes('mac') ? 'macos' : (p.includes('linux') || p.includes('x11')) && !p.includes('android') ? 'linux' : null
})
const others = computed(() => (Object.keys(names) as OS[]).filter((k) => k !== os.value))
</script>

<template>
  <section class="hero" aria-labelledby="hero-title">
    <div class="glow" aria-hidden="true" />
    <div class="lines" aria-hidden="true" />
    <div class="wrap stage inner">
      <p class="eyebrow" style="--i: 0">Free and open source · macOS · Windows · Linux</p>
      <h1 id="hero-title" style="--i: 1">Any mouse.<br><span class="dim">Trackpad smooth.</span></h1>
      <p class="lede" style="--i: 2">
        smooly turns a cheap wheel into momentum scrolling, gives every button a job and lets you swipe
        between Spaces with a click and a drag. One small native app, in your menu bar or tray.
      </p>
      <div class="ctas" style="--i: 3">
        <a class="btn btn-primary" :href="`/download/${os ?? 'macos'}`">
          <svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 4v11m0 0l-4.5-4.5M12 15l4.5-4.5M5 19.5h14" fill="none" stroke="currentColor" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round"/></svg>
          <span>{{ os ? `Download for ${names[os]}` : 'Download' }}</span>
        </a>
        <a class="btn btn-quiet" href="#install">Other ways to install</a>
      </div>
      <p class="meta" style="--i: 4">
        <template v-if="os">Also for
          <a v-for="(o, n) in others" :key="o" :href="`/download/${o}`">{{ names[o] }}<template v-if="n === 0"> and </template></a>.
        </template>
        <template v-else>macOS 12+, Windows 10 and 11, Linux on X11 and Wayland.</template>
        MIT licensed.
      </p>
    </div>
  </section>
</template>

<style scoped>
.hero { position: relative; isolation: isolate; padding-block: clamp(96px, 16vw, 180px) clamp(64px, 10vw, 120px); overflow: clip; }
.glow { position: absolute; z-index: -1; inset-inline: 0; inset-block-start: -30%; height: 120%;
  background: radial-gradient(50% 50% at 50% 30%, oklch(1 0 0 / 0.11), transparent 70%); }
.lines { position: absolute; z-index: -1; inset: 0;
  background-image: linear-gradient(var(--line) 1px, transparent 1px), linear-gradient(90deg, var(--line) 1px, transparent 1px);
  background-size: 64px 64px; background-position: center top;
  mask-image: radial-gradient(60% 55% at 50% 20%, #000 0%, transparent 75%);
  -webkit-mask-image: radial-gradient(60% 55% at 50% 20%, #000 0%, transparent 75%); opacity: 0.55; }
.inner { text-align: center; display: flex; flex-direction: column; align-items: center; }
h1 { margin: 0; font-size: clamp(46px, 9vw, 104px); line-height: 0.98; letter-spacing: -0.05em; font-weight: 680; text-wrap: balance; }
.dim { background: linear-gradient(180deg, oklch(0.98 0 0), oklch(0.5 0 0)); -webkit-background-clip: text; background-clip: text; color: transparent; }
.lede { margin: 28px 0 0; max-width: 56ch; color: var(--text-2); font-size: clamp(17px, 1.8vw, 20px); text-wrap: pretty; }
.ctas { margin-block-start: 36px; display: flex; flex-wrap: wrap; gap: 12px; justify-content: center; }
.meta { margin: 22px 0 0; color: var(--text-3); font-size: 14px; }
.meta a { color: var(--text-2); text-decoration: underline; text-decoration-color: var(--line-2); text-underline-offset: 3px; }
@media (hover: hover) { .meta a:hover { color: var(--text); } }
</style>
