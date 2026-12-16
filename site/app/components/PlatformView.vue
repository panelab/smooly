<script setup lang="ts">
import { platforms, type OS } from '#shared/content'
const props = defineProps<{ os: OS }>()
const p = platforms[props.os]
useSmoolySeo({ title: p.title, description: p.description, path: '/' + p.slug, faq: p.faq, crumb: 'smooly for ' + p.name, os: p.requires })
const others = (['macos', 'windows', 'linux'] as OS[]).filter((o) => o !== props.os)
</script>

<template>
  <div>
    <section class="hero">
      <div class="col center">
        <LogoMark class="icon enter" />
        <h1 class="title enter" style="--i: 1">{{ p.h1 }} {{ p.em }}</h1>
        <p class="p sub enter" style="--i: 2">{{ p.intro }}</p>
        <div class="ctas enter" style="--i: 3"><DownloadButton :os="os" /><NuxtLink class="btn btn-ghost" to="/">Every feature</NuxtLink></div>
        <p class="small meta enter" style="--i: 4">{{ p.requires }}</p>
      </div>
    </section>

    <section class="section" aria-labelledby="hl">
      <div class="col"><h2 id="hl" class="h2">What you get on {{ p.name }}</h2></div>
      <div class="wide grid">
        <div v-for="h in p.highlights" :key="h.t" class="card hc"><h3 class="h3">{{ h.t }}</h3><p class="d">{{ h.d }}</p></div>
      </div>
    </section>

    <section class="section" aria-labelledby="demo-t">
      <div class="col">
        <h2 id="demo-t" class="h2">Feel the difference</h2>
        <p class="p">The same notches, with and without smooly. Scroll over it with your own wheel.</p>
      </div>
      <div class="wide demo"><ScrollDemo /></div>
    </section>

    <section id="install" class="section" aria-labelledby="install-t">
      <div class="col"><h2 id="install-t" class="h2">Install on {{ p.name }}</h2></div>
      <div class="wide demo"><InstallCard :only="os" /></div>
    </section>

    <section class="section" aria-labelledby="faq-t">
      <div class="col">
        <h2 id="faq-t" class="h2">Questions</h2>
        <FaqList class="faq" :items="p.faq" />
        <p class="p other">Also for <template v-for="(o, i) in others" :key="o"><NuxtLink class="link" :to="'/' + platforms[o].slug">{{ platforms[o].name }}</NuxtLink>{{ i === 0 ? ' and ' : '.' }}</template></p>
      </div>
    </section>
  </div>
</template>

<style scoped>
.hero { padding-block-start: clamp(64px, 12vw, 120px); }
.center { display: flex; flex-direction: column; align-items: center; text-align: center; }
.icon { width: 48px; height: 48px; color: var(--text); border-radius: 12px; }
.title { margin-block-start: 24px; font-size: clamp(30px, 6vw, 40px); line-height: 1.1; letter-spacing: -0.035em; font-weight: 580; text-wrap: balance; max-width: 560px; }
.sub { margin-block-start: 16px; max-width: 540px; }
.ctas { display: flex; flex-wrap: wrap; justify-content: center; gap: 10px; margin-block-start: 26px; }
.meta { margin-block-start: 14px; }
.grid { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 12px; margin-block-start: 28px; }
.hc { padding: 18px; border-radius: 14px; display: grid; gap: 6px; align-content: start; }
.h3 { font-size: 15px; }
.d { font-size: 14px; line-height: 1.55; color: var(--text-2); }
.demo { margin-block-start: 28px; }
.faq { margin-block-start: 24px; }
.other { margin-block-start: 32px; }
@media (max-width: 600px) { .grid { grid-template-columns: minmax(0, 1fr); } }
</style>
