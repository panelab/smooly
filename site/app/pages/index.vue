<script setup lang="ts">
const { public: { siteUrl } } = useRuntimeConfig()
const title = 'smooly: smooth scrolling and mouse buttons for macOS, Windows and Linux'
const description = 'Free, open-source mouse utility. Momentum scrolling for any wheel, button remapping, trackpad-style Spaces and Mission Control gestures, keyboard modifiers and per-app profiles.'

const faq = [
  { q: 'Is smooly free?', a: 'Yes. smooly is free and open source under the MIT License. There is no account, trial or telemetry.' },
  { q: 'Does it work with my mouse?', a: 'Any mouse with a wheel works, from a five-dollar office mouse to a gaming mouse. Free-spinning and high-resolution wheels scroll the right distance, and Logitech thumb buttons and SmartShift are supported on Windows.' },
  { q: 'Will it change how my trackpad scrolls?', a: 'No. On macOS trackpad scrolling is left exactly as it is. Only the keyboard modifiers you choose apply to it, so ⌘ can still zoom with two fingers if you want.' },
  { q: 'Why does macOS ask for Accessibility?', a: 'smooly reads and replaces mouse events with an event tap, which macOS allows only with the Accessibility permission. You grant it once, and updates keep it.' },
  { q: 'How do I update?', a: 'smooly checks for new versions and updates itself on macOS and Windows. On Linux, run the install script again or download the newest AppImage.' },
  { q: 'Can I turn it off for one app?', a: 'Yes. Rules match an app or window and can turn off smooth scrolling, buttons or both, or switch to another profile. The menu bar also has quick Buttons and Smooth scrolling switches.' },
] as const

useSeoMeta({
  title,
  description,
  ogType: 'website',
  ogSiteName: 'smooly',
  ogTitle: 'smooly: any mouse, trackpad smooth',
  ogDescription: description,
  ogUrl: siteUrl + '/',
  ogImage: siteUrl + '/og.png',
  ogImageWidth: 1200,
  ogImageHeight: 630,
  ogImageAlt: 'smooly: any mouse, trackpad smooth',
  twitterCard: 'summary_large_image',
  twitterTitle: 'smooly: any mouse, trackpad smooth',
  twitterDescription: description,
  twitterImage: siteUrl + '/og.png',
  robots: 'index, follow',
})
useHead({
  link: [{ rel: 'canonical', href: siteUrl + '/' }],
  // Without JavaScript the reveal directive never runs: show everything.
  noscript: [{ innerHTML: '<style>.reveal{opacity:1!important;translate:none!important;filter:none!important}</style>' }],
  script: [{
    type: 'application/ld+json',
    innerHTML: JSON.stringify([
      {
        '@context': 'https://schema.org',
        '@type': 'SoftwareApplication',
        name: 'smooly',
        description,
        url: siteUrl + '/',
        applicationCategory: 'UtilitiesApplication',
        operatingSystem: 'macOS 12+, Windows 10, Windows 11, Linux',
        license: 'https://opensource.org/licenses/MIT',
        downloadUrl: 'https://github.com/panelab/smooly/releases/latest',
        codeRepository: 'https://github.com/panelab/smooly',
        image: siteUrl + '/og.png',
        offers: { '@type': 'Offer', price: '0', priceCurrency: 'USD' },
      },
      {
        '@context': 'https://schema.org',
        '@type': 'FAQPage',
        mainEntity: faq.map((f) => ({ '@type': 'Question', name: f.q, acceptedAnswer: { '@type': 'Answer', text: f.a } })),
      },
    ]),
  }],
})
</script>

<template>
  <div id="top">
    <span id="top-sentinel" aria-hidden="true" />
    <a class="skip" href="#main">Skip to content</a>
    <SiteHeader />
    <main id="main">
      <HeroSection />

      <section class="section tight" aria-labelledby="scroll-title">
        <div class="wrap">
          <div v-reveal class="head">
            <p class="eyebrow">Momentum scrolling</p>
            <h2 id="scroll-title" class="section-title">Notches in. A glide out.</h2>
            <p class="section-lede">A wheel moves in clicks. smooly spreads each one over a few frames at your display's refresh rate, then lets it coast to a stop the way a trackpad does.</p>
          </div>
          <div v-reveal="100"><ScrollDemo /></div>
        </div>
      </section>

      <section id="gestures" class="section" aria-labelledby="gestures-title">
        <div class="wrap split">
          <div v-reveal class="head">
            <p class="eyebrow">Click and drag</p>
            <h2 id="gestures-title" class="section-title">Swipe between Spaces with a mouse.</h2>
            <p class="section-lede">Hold a button and drag. The desktop follows your hand, and a flick or a drag past halfway finishes the swipe, the same as three fingers on a trackpad. Try it here.</p>
          </div>
          <div v-reveal="100"><SpacesDemo /></div>
        </div>
      </section>

      <section class="section" aria-labelledby="mods-title">
        <div class="wrap">
          <div v-reveal class="head">
            <p class="eyebrow">Keyboard modifiers</p>
            <h2 id="mods-title" class="section-title">One key, one way to scroll.</h2>
            <p class="section-lede">Hold a key while you scroll. Press one now to see it light up.</p>
          </div>
          <div v-reveal="100"><ModifierDemo /></div>
        </div>
      </section>

      <section id="features" class="section" aria-labelledby="features-title">
        <div class="wrap">
          <div v-reveal class="head">
            <p class="eyebrow">Everything else</p>
            <h2 id="features-title" class="section-title">Small app. Lots of mouse.</h2>
          </div>
          <FeatureGrid />
        </div>
      </section>

      <section id="install" class="section" aria-labelledby="install-title">
        <div class="wrap">
          <div v-reveal class="head center">
            <p class="eyebrow">Install</p>
            <h2 id="install-title" class="section-title">Ready in a minute.</h2>
          </div>
          <div v-reveal="100"><InstallTabs /></div>
        </div>
      </section>

      <section id="faq" class="section" aria-labelledby="faq-title">
        <div class="wrap">
          <div v-reveal class="head center">
            <p class="eyebrow">Questions</p>
            <h2 id="faq-title" class="section-title">Good to know.</h2>
          </div>
          <FaqList v-reveal="100" :items="faq" />
        </div>
      </section>
    </main>
    <SiteFooter />
    <div class="grain" aria-hidden="true" />
  </div>
</template>

<style scoped>
#top-sentinel { position: absolute; inset-block-start: 0; height: 8px; width: 1px; }
.skip { position: absolute; inset-inline-start: 16px; inset-block-start: -60px; z-index: 60; padding: 10px 16px; background: var(--text); color: var(--bg); border-radius: 8px; font-weight: 600; }
.skip:focus { inset-block-start: 12px; }
.head { margin-block-end: clamp(36px, 5vw, 56px); }
.center { text-align: center; display: flex; flex-direction: column; align-items: center; }
.center .section-lede { margin-inline: auto; }
.tight { padding-block-start: 0; }
.split { display: grid; grid-template-columns: minmax(0, 5fr) minmax(0, 7fr); gap: clamp(32px, 5vw, 72px); align-items: center; }
.split .head { margin: 0; }
@media (max-width: 900px) { .split { grid-template-columns: minmax(0, 1fr); } }
</style>
