<script setup lang="ts">
import { matrix } from '#shared/content'
</script>

<template>
  <div class="frame">
    <div class="card wrap">
      <table>
        <caption class="sr-only">What smooly supports on each platform</caption>
        <thead><tr><th v-for="(h, i) in matrix.head" :key="i" scope="col">{{ i === 0 ? 'Feature' : h }}</th></tr></thead>
        <tbody>
          <tr v-for="r in matrix.rows" :key="r[0]">
            <th scope="row">{{ r[0] }}</th>
            <td v-for="(v, i) in r.slice(1)" :key="i" :data-os="['macOS', 'Windows', 'Linux'][i]">
              <span v-if="v.startsWith('✓')" class="cell"><svg class="yes" viewBox="0 0 16 16" role="img" aria-label="Yes"><path d="M3.5 8.5l3 3 6-7" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" /></svg><span v-if="v.length > 1" class="note">{{ v.slice(2) }}</span></span>
              <span v-else-if="v" class="note">{{ v }}</span>
              <span v-else class="no" aria-label="No">–</span>
            </td>
          </tr>
        </tbody>
      </table>
    </div>
  </div>
</template>

<style scoped>
table { width: 100%; border-collapse: collapse; font-size: 14px; }
th, td { padding: 11px 14px; text-align: start; vertical-align: top; }
thead th { font-size: 12px; font-weight: 500; color: var(--text-3); border-bottom: 1px solid var(--line); white-space: nowrap; }
tbody th { font-weight: 450; color: var(--text); width: 40%; }
tbody tr + tr > * { border-top: 1px solid var(--line); }
td { color: var(--text-2); }
.cell { display: inline-flex; gap: 6px; align-items: flex-start; }
.yes { flex: none;  width: 16px; height: 16px; color: var(--ok); margin-top: 2px; }
.note { font-size: 13px; color: var(--text-2); }
.no { color: var(--text-3); }
@media (max-width: 600px) {
  thead { display: none; }
  tbody tr { display: grid; grid-template-columns: repeat(3, minmax(0, 1fr)); padding: 12px 14px; gap: 6px 10px; }
  tbody tr + tr { border-top: 1px solid var(--line); }
  tbody tr + tr > * { border-top: 0; }
  tbody th { grid-column: 1 / -1; width: auto; padding: 0; }
  td { padding: 0; display: grid; gap: 2px; align-content: start; }
  td::before { content: attr(data-os); font-size: 11px; color: var(--text-3); }
}
</style>
