<script setup lang="ts">
// A plain, crawlable HTML table: hairline rows, mono numbers, first column as row
// headers. Scrolls sideways on narrow screens instead of squeezing.
defineProps<{ caption: string; head: readonly string[]; rows: readonly (readonly string[])[]; note?: string }>()
</script>

<template>
  <figure class="spec">
    <div class="scroll" tabindex="0" role="region" :aria-label="caption">
      <table>
        <caption class="sr-only">{{ caption }}</caption>
        <thead><tr><th v-for="(h, i) in head" :key="i" scope="col">{{ h }}</th></tr></thead>
        <tbody>
          <tr v-for="r in rows" :key="r[0]">
            <th scope="row">{{ r[0] }}</th>
            <td v-for="(v, i) in r.slice(1)" :key="i" :class="{ yes: v === '✓', no: !v }">
              <template v-if="v === '✓'"><span aria-hidden="true">✓</span><span class="sr-only">Yes</span></template>
              <template v-else-if="!v"><span aria-hidden="true">—</span><span class="sr-only">No</span></template>
              <template v-else>{{ v }}</template>
            </td>
          </tr>
        </tbody>
      </table>
    </div>
    <figcaption v-if="note">{{ note }}</figcaption>
  </figure>
</template>

<style scoped>
.spec { margin: 0; }
.scroll { position: relative; overflow-x: auto; overscroll-behavior-inline: contain; }
/* The screen-reader "Yes"/"No" spans are absolutely positioned: keep them inside the scroller. */
table { width: 100%; border-collapse: collapse; font-size: 15px; min-width: 560px; }
th, td { text-align: start; padding: 14px 16px 14px 0; border-block-end: 1px solid var(--line); vertical-align: top; }
thead th { font-family: var(--mono); font-size: 12px; font-weight: 450; letter-spacing: 0.06em; text-transform: uppercase; color: var(--text-3); padding-block-start: 0; }
tbody th { font-weight: 500; color: var(--text); }
td { color: var(--text-2); font-family: var(--mono); font-size: 14px; font-variant-numeric: tabular-nums; }
td.yes { color: var(--text); }
td.no { color: oklch(0.4 0 0); }
figcaption { margin-block-start: 14px; color: var(--text-3); font-size: 13px; }
</style>
