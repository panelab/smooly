<script setup lang="ts">
// Native <details>: works without JavaScript, findable with Ctrl+F, one open at a time
// isn't forced. The answer's height animates where the browser supports it.
defineProps<{ items: readonly { q: string; a: string }[] }>()
</script>

<template>
  <div class="faq">
    <details v-for="f in items" :key="f.q" class="item">
      <summary><span>{{ f.q }}</span><svg viewBox="0 0 16 16" aria-hidden="true"><path d="M4 6l4 4 4-4" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" /></svg></summary>
      <p class="a">{{ f.a }}</p>
    </details>
  </div>
</template>

<style scoped>
.faq { border-top: 1px solid var(--line); }
.item { border-bottom: 1px solid var(--line); interpolate-size: allow-keywords; }
.item::details-content { block-size: 0; overflow: clip; transition-property: block-size, content-visibility; transition-duration: 250ms; transition-timing-function: cubic-bezier(0.2, 0, 0, 1); transition-behavior: allow-discrete; }
.item[open]::details-content { block-size: auto; }
summary { display: flex; align-items: center; justify-content: space-between; gap: 16px; padding: 16px 0; cursor: pointer; list-style: none; font-size: 16px; font-weight: 500; letter-spacing: -0.01em; color: var(--text); }
summary::-webkit-details-marker { display: none; }
summary svg { width: 16px; height: 16px; flex: none; color: var(--text-3); transition: rotate 200ms ease-out; }
.item[open] summary svg { rotate: 180deg; }
.a { padding-bottom: 18px; font-size: 16px; line-height: 1.65; color: var(--text-2); max-width: 60ch; }
@media (prefers-reduced-motion: reduce) { .item::details-content { transition: none; } }
</style>
