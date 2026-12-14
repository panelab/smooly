<script setup lang="ts">
import { chapters, faq, matrix, smoothness } from '#shared/content'

useSmoolySeo({
  title: 'smooly: smooth scrolling, mouse button remapping and gestures for Mac, Windows and Linux',
  description: 'Free, open-source mouse utility. Momentum scrolling for any mouse wheel, 65+ actions for every button, trackpad-style Spaces and Mission Control swipes, keyboard modifiers and per-app profiles on macOS, Windows and Linux.',
  path: '/',
  faq,
})
const [scrolling, buttons, pointer, profiles] = chapters
</script>

<template>
  <div>
    <HeroSection />
    <ProductTour />

    <section class="intro wrap" aria-label="What smooly is">
      <p v-reveal class="intro-text">
        <strong>smooly is one small, native app</strong> for macOS, Windows and Linux.
        It turns any mouse wheel into <strong>momentum scrolling</strong>, gives every button
        <strong>sixty-five things to do</strong>, and makes a click and drag
        <strong>swipe between Spaces</strong> like a trackpad. Free, open source, and idle when you are.
      </p>
    </section>

    <FeatureChapter :c="scrolling!">
      <ScrollDemo />
      <template #after>
        <div v-reveal class="table">
          <SpecTable caption="Messages sent per wheel notch at each smoothness level" :head="smoothness.head" :rows="smoothness.rows"
            note="Messages per notch and glide length, measured by smooly's physics test harness." />
        </div>
      </template>
    </FeatureChapter>

    <section id="modifiers" class="band" aria-labelledby="mods-title">
      <div class="wrap">
        <hr class="rule">
        <div class="band-head">
          <p v-reveal class="label"><b>01</b> Keyboard modifiers</p>
          <h2 id="mods-title" v-reveal="60" class="h2">One key, <em class="accent">one way to scroll.</em></h2>
        </div>
        <div v-reveal="100"><ModifierDemo /></div>
      </div>
    </section>

    <FeatureChapter :c="buttons!" />

    <section id="gestures" class="band" aria-labelledby="gestures-title">
      <div class="wrap">
        <hr class="rule">
        <div class="split">
          <div>
            <p v-reveal class="label"><b>02</b> Trackpad gestures, on a mouse</p>
            <h2 id="gestures-title" v-reveal="60" class="h2">Swipe between Spaces <em class="accent">with your hand.</em></h2>
            <p v-reveal="120" class="lede">Hold a button and drag. On a Mac the desktop slides with you and Mission Control opens as far as you pull, then finishes on a flick or past halfway, or springs back. Exactly like three fingers on a trackpad. Drag the screen here to feel it.</p>
          </div>
          <div v-reveal="100"><SpacesDemo /></div>
        </div>
      </div>
    </section>

    <FeatureChapter :c="pointer!" />
    <FeatureChapter :c="profiles!" />

    <section id="platforms" class="band" aria-labelledby="platforms-title">
      <div class="wrap">
        <hr class="rule">
        <div class="band-head">
          <p v-reveal class="label"><b>05</b> Platforms</p>
          <h2 id="platforms-title" v-reveal="60" class="h2">One app, <em class="accent">three systems.</em></h2>
          <p v-reveal="120" class="lede">One C++ engine per platform and one settings window for all three, so your setup carries over when you switch machines.</p>
        </div>
        <div v-reveal="100"><SpecTable caption="What smooly supports on each platform" :head="matrix.head" :rows="matrix.rows" /></div>
        <nav class="plat-links" aria-label="Platform pages">
          <NuxtLink to="/mac" class="plat"><span class="label">macOS 12+</span><span class="pn">smooly for Mac <span aria-hidden="true">→</span></span></NuxtLink>
          <NuxtLink to="/windows" class="plat"><span class="label">Windows 10, 11</span><span class="pn">smooly for Windows <span aria-hidden="true">→</span></span></NuxtLink>
          <NuxtLink to="/linux" class="plat"><span class="label">Wayland, X11</span><span class="pn">smooly for Linux <span aria-hidden="true">→</span></span></NuxtLink>
        </nav>
      </div>
    </section>

    <section id="install" class="band" aria-labelledby="install-title">
      <div class="wrap">
        <hr class="rule">
        <div class="split">
          <div>
            <p v-reveal class="label"><b>06</b> Install</p>
            <h2 id="install-title" v-reveal="60" class="h2">Ready <em class="accent">in a minute.</em></h2>
            <p v-reveal="120" class="lede">One command, or a download. smooly checks for updates once a day and every update is verified with an Ed25519 signature.</p>
          </div>
          <div v-reveal="100"><InstallTabs /></div>
        </div>
      </div>
    </section>

    <section id="faq" class="band" aria-labelledby="faq-title">
      <div class="wrap">
        <hr class="rule">
        <div class="split">
          <div>
            <p v-reveal class="label"><b>07</b> Questions</p>
            <h2 id="faq-title" v-reveal="60" class="h2">Good <em class="accent">to know.</em></h2>
          </div>
          <FaqList v-reveal="100" :items="faq" />
        </div>
      </div>
    </section>

    <CtaBand />
  </div>
</template>

<style scoped>
.intro { padding-block: clamp(96px, 12vw, 160px) 0; }
.intro-text { margin: 0 auto; font-family: var(--display); font-size: clamp(1.75rem, 3.4vw, 3rem); line-height: 1.15; letter-spacing: -0.03em; max-width: 26ch; color: oklch(0.5 0 0); font-weight: 600; text-align: center; }
.intro-text strong { color: var(--text); font-weight: 600; }
.table { margin-block-start: 48px; }
.band { padding-block: clamp(72px, 10vw, 128px) 0; }
.band-head { padding-block: 32px clamp(32px, 4vw, 56px); }
.band-head .h2 { margin-block-start: 22px; }
.split { display: grid; grid-template-columns: minmax(0, 5fr) minmax(0, 7fr); gap: clamp(32px, 6vw, 96px); padding-block-start: 32px; align-items: start; }
.split .h2 { margin-block-start: 22px; }
.plat-links { display: grid; grid-template-columns: repeat(3, minmax(0, 1fr)); margin-block-start: 40px; border-block-start: 1px solid var(--line); }
.plat { display: flex; flex-direction: column; gap: 8px; padding: 24px 0; transition: color 150ms ease-out; }
.plat + .plat { padding-inline-start: 24px; border-inline-start: 1px solid var(--line); }
.pn { font-size: clamp(18px, 2vw, 24px); letter-spacing: -0.02em; font-weight: 500; }
.pn span { display: inline-block; transition: translate 200ms var(--ease-out); }
@media (hover: hover) { .plat:hover .pn span { translate: 4px 0; } }
@media (max-width: 960px) { .split { grid-template-columns: minmax(0, 1fr); } }
@media (max-width: 640px) {
  .plat-links { grid-template-columns: minmax(0, 1fr); }
  .plat + .plat { padding-inline-start: 0; border-inline-start: 0; border-block-start: 1px solid var(--line); }
}
</style>
