<template>
  <div>
    <span id="top-sentinel" aria-hidden="true" />
    <a class="skip" href="#main">Skip to content</a>
    <SiteHeader />
    <main id="main"><NuxtPage /></main>
    <SiteFooter />
    <div class="grain" aria-hidden="true" />
  </div>
</template>

<style>
#top-sentinel { position: absolute; inset-block-start: 0; height: 8px; width: 1px; }
.skip { position: absolute; inset-inline-start: 16px; inset-block-start: -60px; z-index: 60; padding: 10px 16px; background: var(--text); color: var(--bg); border-radius: 8px; font-weight: 600; }
.skip:focus { inset-block-start: 12px; }
</style>
