<script setup lang="ts">
// A grid of small cards: an icon, a title, a line, and optionally chips. Icons are one
// stroke set (1.5px, currentColor) so they match the 15px text beside them.
defineProps<{ items: { icon: string; t: string; d: string; chips?: readonly string[] }[] }>()
const ICONS: Record<string, string> = {
  curve: 'M3 17c5 0 6-10 14-12',
  shake: 'M6 4l-2 3 2 3M14 4l2 3-2 3M10 3v14M7 15l3 3 3-3',
  cursor: 'M5 3l11 6-5 1.5L8.5 16Z',
  apps: 'M3.5 3.5h5v5h-5zM11.5 3.5h5v5h-5zM3.5 11.5h5v5h-5zM11.5 11.5h5v5h-5z',
  mouse: 'M10 2.5a5 5 0 0 1 5 5v5a5 5 0 0 1-10 0v-5a5 5 0 0 1 5-5ZM10 5.5v3',
  logi: 'M4 10h3l2-5 2 10 2-5h3',
  shield: 'M10 2.5l6 2.5v4.5c0 4-2.7 6.7-6 8-3.3-1.3-6-4-6-8V5Z',
  wheel: 'M10 3v14M6.5 6.5 10 3l3.5 3.5M6.5 13.5 10 17l3.5-3.5',
  bolt: 'M11 2.5 4.5 11h5l-1 6.5L15 9h-5Z',
  key: 'M7 3.5h6M4.5 7h11v9.5h-11ZM8 11h4',
}
</script>

<template>
  <div class="grid">
    <div v-for="c in items" :key="c.t" class="card fc">
      <span class="ic"><svg viewBox="0 0 20 20" aria-hidden="true"><path :d="ICONS[c.icon]" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" /></svg></span>
      <h3 class="h3">{{ c.t }}</h3>
      <p class="d">{{ c.d }}</p>
      <div v-if="c.chips" class="chips"><span v-for="x in c.chips" :key="x" class="chip">{{ x }}</span></div>
    </div>
  </div>
</template>

<style scoped>
.grid { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 12px; }
.fc { padding: 18px; display: flex; flex-direction: column; gap: 6px; border-radius: 14px; }
.ic { width: 32px; height: 32px; display: grid; place-items: center; border-radius: 8px; background: var(--bg-2); color: var(--text-2); margin-bottom: 8px; }
.ic svg { width: 18px; height: 18px; }
.h3 { font-size: 15px; }
.d { font-size: 14px; line-height: 1.55; color: var(--text-2); }
.chips { margin-top: 8px; }
.chips .chip { font-size: 12px; padding: 5px 7px; }
@media (max-width: 600px) { .grid { grid-template-columns: minmax(0, 1fr); } }
</style>
