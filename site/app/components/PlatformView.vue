<script setup lang="ts">
// One page per platform (/mac, /windows, /linux): its own title, description, intro,
// highlights, install commands and FAQ, so each ranks for its own searches.
import { chapters, faq as allFaq, platforms, type OS } from '#shared/content'
const props = defineProps<{ os: OS }>()
const p = platforms[props.os]
const faq = [...p.faq, ...allFaq.slice(1, 6)]
useSmoolySeo({ title: p.title, description: p.description, path: '/' + p.slug, faq, crumb: `smooly for ${p.name}`, os: p.requires })
const shot = props.os === 'macos' ? chapters[1]!.shot! : props.os === 'windows' ? chapters[2]!.shot! : chapters[0]!.shot!
const others = (Object.keys(platforms) as OS[]).filter((o) => o !== props.os)
</script>

<template>
  <div>
    <section class="hero" aria-labelledby="p-title">
      <div class="glow" aria-hidden="true" />
      <div class="wrap stage">
        <nav class="crumbs label" aria-label="Breadcrumb" style="--i: 0"><NuxtLink to="/">smooly</NuxtLink> <span aria-hidden="true">/</span> <span aria-current="page">{{ p.name }}</span></nav>
        <h1 id="p-title" style="--i: 1">{{ p.h1 }} <em class="accent">{{ p.em }}</em></h1>
        <p class="lede" style="--i: 2">{{ p.intro }}</p>
        <div class="ctas" style="--i: 3">
          <a class="btn btn-primary" :href="`/download/${os}`">Download for {{ p.name }}</a>
          <NuxtLink class="more" to="#install">Install with a command</NuxtLink>
        </div>
        <p class="req label" style="--i: 4">{{ p.requires }} · Free · MIT · v{{ $config.public.version }}</p>
      </div>
    </section>

    <section class="wrap" aria-labelledby="hl-title">
      <hr class="rule">
      <div class="split">
        <div>
          <p class="label"><b>01</b> Highlights</p>
          <h2 id="hl-title" class="h2">What smooly adds <em class="accent">to {{ p.name }}.</em></h2>
        </div>
        <ol class="hl">
          <li v-for="(h, n) in p.highlights" :key="h.t" v-reveal="(n % 2) * 60">
            <span class="n mono">{{ String(n + 1).padStart(2, '0') }}</span>
            <div><h3>{{ h.t }}</h3><p>{{ h.d }}</p></div>
          </li>
        </ol>
      </div>
      <figure v-reveal class="window tilt shot"><img :src="shot.src" width="1160" height="1280" :alt="shot.alt" loading="lazy" decoding="async"></figure>
    </section>

    <section id="install" class="wrap band" aria-labelledby="in-title">
      <hr class="rule">
      <div class="split">
        <div>
          <p class="label"><b>02</b> Install</p>
          <h2 id="in-title" class="h2">Install on <em class="accent">{{ p.name }}.</em></h2>
        </div>
        <InstallTabs :start="os" />
      </div>
    </section>

    <section class="wrap band" aria-labelledby="pf-title">
      <hr class="rule">
      <div class="split">
        <div>
          <p class="label"><b>03</b> Questions</p>
          <h2 id="pf-title" class="h2">smooly on {{ p.name }}, <em class="accent">answered.</em></h2>
          <p class="lede">Every feature is on the <NuxtLink class="link" to="/">home page</NuxtLink>. Also for
            <template v-for="(o, i) in others" :key="o"><NuxtLink class="link" :to="'/' + platforms[o].slug">{{ platforms[o].name }}</NuxtLink><template v-if="i === 0"> and </template></template>.
          </p>
        </div>
        <FaqList :items="faq" />
      </div>
    </section>

    <CtaBand :fixed="os" />
  </div>
</template>

<style scoped>
.hero { position: relative; isolation: isolate; padding-block: clamp(72px, 11vw, 140px) clamp(56px, 8vw, 96px); overflow: clip; }
.glow { position: absolute; z-index: -1; inset: -30% 0 auto; height: 110%; background: radial-gradient(40% 50% at 30% 30%, oklch(1 0 0 / 0.1), transparent 70%); }
.crumbs a { color: var(--text-2); }
h1 { margin-block-start: 24px; font-size: clamp(44px, 7.4vw, 96px); line-height: 0.98; letter-spacing: -0.05em; font-weight: 580; max-width: 14ch; }
h1 .accent { font-size: 1.08em; }
.ctas { margin-block-start: 34px; display: flex; flex-wrap: wrap; align-items: center; gap: 28px; }
.req { margin-block-start: 22px; }
.band { padding-block-start: clamp(72px, 10vw, 128px); }
.split { display: grid; grid-template-columns: minmax(0, 5fr) minmax(0, 7fr); gap: clamp(32px, 6vw, 96px); padding-block-start: 32px; align-items: start; }
.split .h2 { margin-block-start: 22px; }
.hl { list-style: none; margin: 0; padding: 0; display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); column-gap: 40px; }
.hl li { display: flex; gap: 16px; padding-block: 22px; border-block-start: 1px solid var(--line); }
.n { color: var(--text-3); font-size: 13px; padding-block-start: 3px; }
h3 { font-size: 16px; font-weight: 560; letter-spacing: -0.01em; }
.hl p { margin: 6px 0 0; color: var(--text-2); font-size: 15px; }
.shot { margin: clamp(48px, 7vw, 88px) auto 0; max-width: 760px; max-height: 620px; }
@media (max-width: 960px) { .split { grid-template-columns: minmax(0, 1fr); } }
@media (max-width: 600px) { .hl { grid-template-columns: minmax(0, 1fr); } }
</style>
