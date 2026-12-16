<script setup lang="ts">
import { actions, chapters, faq, faqGroups, macro, rules, stats, triggers } from '#shared/content'

useSmoolySeo({
  title: 'smooly: smooth scrolling, mouse button remapping and gestures for Mac, Windows and Linux',
  description: 'Free, open-source mouse utility. Momentum scrolling for any mouse wheel, 65+ actions for every button, trackpad-style Spaces and Mission Control swipes, keyboard modifiers and per-app profiles on macOS, Windows and Linux.',
  path: '/',
  faq,
})
const [scrolling, buttons, pointer, profiles] = chapters as [typeof chapters[0], typeof chapters[0], typeof chapters[0], typeof chapters[0]]
const pt = (c: typeof scrolling, t: string) => c.points.find((p) => p.t === t)!.d

const more = [
  { icon: 'curve', t: 'Your own acceleration curve', d: pt(pointer, 'Custom acceleration curve') },
  { icon: 'shake', t: 'Shake to find the pointer', d: pt(pointer, 'Shake to locate') },
  { icon: 'cursor', t: '14 vector cursor themes', d: 'Sharp from 32 to 256 px, sized 50 to 400 percent, plus any .cur or .ani pack.' },
  { icon: 'apps', t: 'Rules per app and window', d: 'Ignore an app, ignore just scrolling or buttons, scroll in whole notches, or switch profile.', chips: rules },
  { icon: 'mouse', t: 'A profile per mouse', d: pt(profiles, 'A profile per mouse') },
  { icon: 'logi', t: 'Logitech, without Logitech software', d: pt(buttons, 'Logitech without Logitech software') },
  { icon: 'wheel', t: 'Hi-res and free-spinning wheels', d: pt(scrolling, 'Hi-res and free-spinning wheels') },
  { icon: 'shield', t: 'Signed updates', d: 'Checked once a day, installed only when you say so, verified with an Ed25519 signature.' },
]
const scrollPoints = ['Physical deceleration', 'Paced to the screen', 'Glides stop when they should', 'Speed, acceleration and precision', 'Direction and tilt', 'Apps that misread the wheel']
</script>

<template>
  <div>
    <HeroSection />

    <section class="section" aria-labelledby="why">
      <div class="col">
        <h2 id="why" class="h2">A mouse wheel moves in clicks.</h2>
        <p class="p">Turn it one notch and the page jumps. Turn it fast and the page lurches, stops, and lurches again. Trackpads never feel like that, because the content glides with your fingers and coasts to a stop.</p>
        <p class="p">Meanwhile the extra buttons on most mice do almost nothing, and the gestures that make a trackpad fast, like swiping between desktops, simply don't exist for a mouse.</p>
        <p class="p"><strong>smooly fixes all three</strong>, for every mouse, in every app, on the three systems you might use. It is one small native app that sits in the menu bar or tray and does nothing at all while your hand is still.</p>
      </div>
    </section>

    <section class="section" aria-labelledby="what">
      <div class="col">
        <h2 id="what" class="h2">What smooly does</h2>
        <ul class="list">
          <li><strong>Smooth scrolling.</strong> Every notch becomes eased motion paced to your display, with momentum that builds on long scrolls. <a class="link" href="#scrolling">See the curve</a></li>
          <li><strong>Keyboard modifiers.</strong> Hold a key while you scroll to go sideways, zoom, go fast or go precise. <a class="link" href="#modifiers">Try the keys</a></li>
          <li><strong>Buttons and gestures.</strong> Every button reacts to clicks, holds, scrolls, drags, flicks and drawn shapes, with 65+ actions and macros. <a class="link" href="#buttons">Flick one</a></li>
          <li><strong>Trackpad swipes on a mouse.</strong> Hold and drag to slide between Spaces or open Mission Control as far as you pull. <a class="link" href="#gestures">Swipe it</a></li>
          <li><strong>Profiles.</strong> Separate settings per app, per window and per mouse, and out of the way in games. <a class="link" href="#more">Everything else</a></li>
        </ul>
      </div>
    </section>

    <section id="scrolling" class="section" aria-labelledby="scrolling-title">
      <div class="col">
        <h2 id="scrolling-title" class="h2">Notches in, a glide out</h2>
        <p class="p">{{ scrolling.lede }} Pick a smoothness and see what one notch does.</p>
      </div>
      <div class="wide demo"><GlideDemo /></div>
      <div class="col after">
        <ul class="list">
          <li v-for="t in scrollPoints" :key="t"><strong>{{ t }}.</strong> {{ pt(scrolling, t) }}</li>
        </ul>
      </div>
    </section>

    <section id="modifiers" class="section" aria-labelledby="modifiers-title">
      <div class="col">
        <h2 id="modifiers-title" class="h2">One key, one way to scroll</h2>
        <p class="p">Hold a modifier and the wheel changes job. Your trackpad can use them too, if you want it to; otherwise it is left exactly as your system makes it.</p>
      </div>
      <div class="wide demo"><ModifierDemo /></div>
    </section>

    <section id="buttons" class="section" aria-labelledby="buttons-title">
      <div class="col">
        <h2 id="buttons-title" class="h2">Every button, a dozen jobs</h2>
        <p class="p">{{ buttons.lede }}</p>
        <div class="chips" aria-label="Triggers"><span v-for="t in triggers" :key="t" class="chip">{{ t }}</span></div>
        <p class="p">Hold a button and flick. Each of eight directions can do something different, and the action fires as you let go. Try it on the pad.</p>
      </div>
      <div class="wide demo"><GestureDemo /></div>
      <div class="col after">
        <p class="p">The actions cover <strong>keyboard shortcuts, typed text, programs, files and URLs, commands, media, audio, windows, desktops and more</strong>, more than 65 in all:</p>
        <div class="chips"><span v-for="a in actions" :key="a" class="chip">{{ a }}</span></div>
        <p class="p">Anything missing, chain yourself. A macro is a list of steps separated by commas:</p>
        <div class="frame"><code class="card code mono">{{ macro }}</code></div>
      </div>
    </section>

    <section id="gestures" class="section" aria-labelledby="gestures-title">
      <div class="col">
        <h2 id="gestures-title" class="h2">Swipe between Spaces with your hand</h2>
        <p class="p">Hold a button and drag. On a Mac the desktop slides with you and Mission Control opens as far as you pull, then finishes on a flick or past halfway, or springs back. Exactly like three fingers on a trackpad. On Windows the same drag switches virtual desktops or opens Task View.</p>
      </div>
      <div class="wide demo"><SpacesDemo /></div>
    </section>

    <section id="more" class="section" aria-labelledby="more-title">
      <div class="col">
        <h2 id="more-title" class="h2">You also get</h2>
        <p class="p">{{ profiles.lede }}</p>
      </div>
      <div class="wide demo"><FeatureCards :items="more" /></div>
    </section>

    <section class="section" aria-labelledby="light-title">
      <div class="col">
        <h2 id="light-title" class="h2">Idle when you are</h2>
        <p class="p">smooly is a native C++ engine, not a web view. When the mouse is still it draws nothing and wakes nothing, and the settings window gives its memory back a minute after you close it.</p>
      </div>
      <div class="wide demo">
        <div class="stats">
          <div v-for="s in stats" :key="s.d" class="card stat">
            <p class="n tnum">{{ s.n }}<span>{{ s.u }}</span></p>
            <p class="small">{{ s.d }}</p>
          </div>
        </div>
      </div>
    </section>

    <section id="platforms" class="section" aria-labelledby="platforms-title">
      <div class="col">
        <h2 id="platforms-title" class="h2">One app, three systems</h2>
        <p class="p">One engine per platform and the same settings window on all three, so your setup carries over when you switch machines.</p>
      </div>
      <div class="wide demo"><PlatformTable /></div>
      <nav class="wide plats" aria-label="Platform pages">
        <NuxtLink to="/mac" class="card plat"><span class="small">macOS 12+</span><span class="pn">smooly for Mac <span aria-hidden="true">→</span></span></NuxtLink>
        <NuxtLink to="/windows" class="card plat"><span class="small">Windows 10 and 11</span><span class="pn">smooly for Windows <span aria-hidden="true">→</span></span></NuxtLink>
        <NuxtLink to="/linux" class="card plat"><span class="small">Wayland and X11</span><span class="pn">smooly for Linux <span aria-hidden="true">→</span></span></NuxtLink>
      </nav>
    </section>

    <section id="install" class="section" aria-labelledby="install-title">
      <div class="col">
        <h2 id="install-title" class="h2">Ready in a minute</h2>
        <p class="p">One command or one download. smooly opens its settings on first launch and keeps running quietly from then on.</p>
      </div>
      <div class="wide demo"><InstallCard /></div>
    </section>

    <section id="faq" class="section" aria-labelledby="faq-title">
      <div class="col">
        <h2 id="faq-title" class="h2">Questions</h2>
        <div v-for="g in faqGroups" :key="g" class="group">
          <h3 class="gh">{{ g }}</h3>
          <FaqList :items="faq.filter((f) => f.g === g)" />
        </div>
      </div>
    </section>
  </div>
</template>

<style scoped>
.demo { margin-block-start: 32px; }
.after { margin-block-start: 32px; }
.after > * + * { margin-block-start: 20px; }
.code { display: block; padding: 14px 16px; font-size: 13px; line-height: 1.55; color: var(--text); white-space: pre-wrap; overflow-wrap: anywhere; }
.stats { display: grid; grid-template-columns: repeat(4, minmax(0, 1fr)); gap: 12px; }
.stat { padding: 18px; border-radius: 14px; display: grid; gap: 4px; }
.n { font-size: 28px; font-weight: 580; letter-spacing: -0.03em; }
.n span { color: var(--text-3); font-size: 18px; margin-inline-start: 2px; }
.plats { display: grid; grid-template-columns: repeat(3, minmax(0, 1fr)); gap: 12px; margin-block-start: 12px; }
.plat { display: grid; gap: 4px; padding: 16px 18px; border-radius: 14px; transition: background-color 150ms ease; }
.pn { font-weight: 560; letter-spacing: -0.01em; }
.pn span { display: inline-block; transition: translate 200ms ease-out; }
@media (hover: hover) { .plat:hover { background: var(--bg-1); } .plat:hover .pn span { translate: 3px 0; } }
.group + .group { margin-block-start: 36px; }
.gh { font-size: 14px; font-weight: 500; color: var(--text-3); margin-block: 32px 4px; }
@media (max-width: 640px) { .stats { grid-template-columns: repeat(2, minmax(0, 1fr)); } .plats { grid-template-columns: minmax(0, 1fr); } }
</style>
