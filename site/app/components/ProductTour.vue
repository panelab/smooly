<script setup lang="ts">
// Apple-style scroll tour: the app window stays pinned while the steps scroll past, and
// the window shows the settings page each step talks about. One IntersectionObserver
// picks the step crossing the middle of the screen; the swap is a short cross-fade
// (transitions, so a fast scroll simply retargets). On narrow screens each step carries
// its own screenshot and nothing is pinned.
const steps = [
  { id: 'buttons', img: '/shots/buttons.webp', title: 'Every button,', em: 'a dozen jobs.', text: 'Click, double, hold, scroll while held or drag while held. Flick in eight directions, draw a shape, run a macro. Sixty-five actions, any button.', alt: 'smooly Buttons page: the middle button set to flick gestures for Task View, Show desktop and switching desktops' },
  { id: 'scrolling', img: '/shots/scrolling.webp', title: 'Scrolling that', em: 'glides to a stop.', text: 'Five smoothness levels, speed, acceleration and a precision mode for slow turns, paced to your display from 60 to 240 Hz.', alt: 'smooly Scrolling page: smoothness, glide, speed, precision and acceleration' },
  { id: 'pointer', img: '/shots/pointer.webp', title: 'A pointer that', em: 'lands where you look.', text: 'Your own acceleration curve, linear 1:1 movement, shake to find the pointer and fourteen sharp cursor themes.', alt: 'smooly Pointer page: pointer speed, acceleration curve, shake to find and cursor theme' },
  { id: 'apps', img: '/shots/apps.webp', title: 'Right for every app.', em: 'Gone in your games.', text: 'Rules by app, window or mouse switch profiles, or turn smooly off where an app wants the raw mouse.', alt: 'smooly Apps page: rules per app and per mouse' },
]
const active = ref(0)
const els = ref<HTMLElement[]>([])
let io: IntersectionObserver | null = null
onMounted(() => {
  io = new IntersectionObserver((entries) => {
    for (const e of entries) if (e.isIntersecting) active.value = Number((e.target as HTMLElement).dataset.i)
  }, { rootMargin: '-45% 0px -45% 0px' })
  for (const el of els.value) io.observe(el)
})
onBeforeUnmount(() => io?.disconnect())
</script>

<template>
  <section id="tour" class="tour" aria-labelledby="tour-title">
    <div class="wrap">
      <h2 id="tour-title" v-reveal class="h2 intro">Everything your mouse <em class="accent">was missing.</em></h2>
      <div class="grid">
        <ol class="steps">
          <li v-for="(s, i) in steps" :key="s.id" ref="els" :data-i="i" class="step" :class="{ on: active === i }">
            <h3>{{ s.title }} <em class="accent">{{ s.em }}</em></h3>
            <p>{{ s.text }}</p>
            <NuxtLink class="more" :to="`#${s.id === 'apps' ? 'profiles' : s.id}`">The details</NuxtLink>
            <figure class="window inline-shot"><img :src="s.img" width="1160" height="1280" :alt="s.alt" loading="lazy" decoding="async"></figure>
          </li>
        </ol>
        <div class="stage-col" aria-hidden="true">
          <div class="pin">
            <figure class="window frame">
              <img v-for="(s, i) in steps" :key="s.id" :src="s.img" width="1160" height="1280" alt="" :class="{ on: active === i }" :loading="i ? 'lazy' : 'eager'" decoding="async">
            </figure>
          </div>
        </div>
      </div>
    </div>
  </section>
</template>

<style scoped>
.tour { padding-block-start: clamp(96px, 12vw, 160px); }
.intro { text-align: center; max-width: 16ch; margin-inline: auto; }
.grid { display: grid; grid-template-columns: minmax(0, 5fr) minmax(0, 7fr); gap: clamp(32px, 6vw, 96px); }
.steps { list-style: none; margin: 0; padding: 0; }
.step { min-height: 78vh; display: flex; flex-direction: column; justify-content: center; gap: 0; opacity: 0.35; transition: opacity 300ms ease-out; }
.step.on { opacity: 1; }
.step h3 { font-size: clamp(1.75rem, 3vw, 2.5rem); line-height: 1.1; letter-spacing: -0.03em; font-weight: 700; }
.step p { margin: 16px 0 20px; color: var(--text-2); font-size: 1.1875rem; line-height: 1.45; letter-spacing: -0.012em; max-width: 34ch; }
.inline-shot { display: none; }
.pin { position: sticky; inset-block-start: calc(var(--header-h) + max(24px, (100vh - var(--header-h) - 640px) / 2)); padding-block: 0 24px; }
.frame { margin: 0; display: grid; max-height: 640px; }
.frame img { grid-area: 1 / 1; opacity: 0; transition: opacity 300ms ease-out; }
.frame img.on { opacity: 1; }
@media (prefers-reduced-motion: no-preference) {
  .frame img { scale: 1.02; transition-property: opacity, scale; transition-duration: 450ms; transition-timing-function: var(--ease-out); }
  .frame img.on { scale: 1; }
}
@media (max-width: 900px) {
  .grid { grid-template-columns: minmax(0, 1fr); }
  .stage-col { display: none; }
  .step { min-height: 0; opacity: 1; padding-block: 56px 0; }
  .inline-shot { display: block; margin: 24px 0 0; max-height: 460px; }
}
</style>
