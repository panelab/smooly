<script setup lang="ts">
// One numbered chapter: a sticky heading column, then the live demo (slot), a real
// screenshot and every detail as a ruled definition list. No boxes: hairlines and space.
import type { Chapter } from '#shared/content'
defineProps<{ c: Chapter }>()
</script>

<template>
  <section :id="c.id" class="chapter" :aria-labelledby="`${c.id}-title`">
    <div class="wrap">
      <hr class="rule">
      <div class="grid">
        <header class="head">
          <div class="sticky">
            <p v-reveal class="label"><b>{{ c.n }}</b> {{ c.kicker }}</p>
            <h2 :id="`${c.id}-title`" v-reveal="60" class="h2">{{ c.title }} <em class="accent">{{ c.em }}</em></h2>
            <p v-reveal="120" class="lede">{{ c.lede }}</p>
          </div>
        </header>
        <div class="body">
          <div v-if="$slots.default" v-reveal="100" class="demo"><slot /></div>
          <dl class="points">
            <div v-for="(p, n) in c.points" :key="p.t" v-reveal="(n % 2) * 60" class="point">
              <dt>{{ p.t }}</dt>
              <dd>{{ p.d }}</dd>
            </div>
          </dl>
          <slot name="after" />
          <figure v-if="c.shot" class="window tilt shot">
            <img :src="c.shot.src" width="1160" height="1280" :alt="c.shot.alt" loading="lazy" decoding="async">
          </figure>
        </div>
      </div>
    </div>
  </section>
</template>

<style scoped>
.chapter { padding-block: clamp(72px, 10vw, 128px) 0; }
.grid { display: grid; grid-template-columns: minmax(0, 5fr) minmax(0, 7fr); gap: clamp(32px, 6vw, 96px); padding-block-start: 32px; }
.sticky { position: sticky; inset-block-start: calc(var(--header-h) + 32px); }
.h2 { margin-block-start: 22px; }
.demo { margin-block-end: 48px; }
.points { margin: 0; display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); column-gap: 40px; }
.point { padding-block: 22px; border-block-start: 1px solid var(--line); }
dt { font-weight: 560; letter-spacing: -0.01em; font-size: 16px; }
dd { margin: 6px 0 0; color: var(--text-2); font-size: 15px; line-height: 1.55; }
.shot { margin: 48px 0 0; max-height: 560px; }
@media (max-width: 960px) {
  .grid { grid-template-columns: minmax(0, 1fr); }
  .sticky { position: static; }
}
@media (max-width: 600px) { .points { grid-template-columns: minmax(0, 1fr); } }
</style>
