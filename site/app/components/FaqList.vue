<script setup lang="ts">
// Native <details>: works without JavaScript, searchable with find-in-page, and the
// same list feeds the FAQPage JSON-LD on the page.
defineProps<{ items: readonly { q: string; a: string }[] }>()
</script>

<template>
  <div class="faq">
    <details v-for="it in items" :key="it.q" class="item">
      <summary>
        <span>{{ it.q }}</span>
        <svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 5v14M5 12h14" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round"/></svg>
      </summary>
      <p>{{ it.a }}</p>
    </details>
  </div>
</template>

<style scoped>
.faq { max-width: 820px; margin-inline: auto; border-block-start: 1px solid var(--line); }
.item { border-block-end: 1px solid var(--line); }
summary { list-style: none; display: flex; align-items: center; justify-content: space-between; gap: 24px; padding: 22px 4px; cursor: pointer; font-size: 17px; font-weight: 560; letter-spacing: -0.01em; }
summary::-webkit-details-marker { display: none; }
summary svg { width: 20px; height: 20px; flex: none; color: var(--text-2); transition: rotate 250ms var(--ease-out); }
.item[open] summary svg { rotate: 45deg; }
p { margin: 0; padding: 0 4px 24px; color: var(--text-2); max-width: 64ch; text-wrap: pretty; }
@media (hover: hover) { summary:hover svg { color: var(--text); } }
</style>
