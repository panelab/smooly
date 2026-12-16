<template>
  <div>
    <a class="skip" href="#main">Skip to content</a>
    <SiteHeader />
    <main id="main"><NuxtPage /></main>
    <SiteFooter />
  </div>
</template>

<style>
.skip { position: absolute; inset-inline-start: 16px; inset-block-start: -60px; z-index: 60; padding: 10px 16px; background: var(--invert); color: var(--invert-text); border-radius: 8px; font-weight: 520; }
.skip:focus { inset-block-start: 12px; }
</style>
