<template>
  <footer class="footer">
    <div class="wrap grid">
      <div class="about">
        <NuxtLink to="/" class="brand"><img src="/favicon.svg" alt="" width="22" height="22"><span>smooly</span></NuxtLink>
        <p>Smooth scrolling, button remapping and trackpad-style gestures for any mouse. Free and open source under the MIT License.</p>
      </div>
      <nav aria-label="Download">
        <p class="label">Download</p>
        <NuxtLink to="/mac">smooly for Mac</NuxtLink>
        <NuxtLink to="/windows">smooly for Windows</NuxtLink>
        <NuxtLink to="/linux">smooly for Linux</NuxtLink>
        <a href="https://github.com/panelab/smooly/releases" rel="noopener">All releases</a>
      </nav>
      <nav aria-label="Features">
        <p class="label">Features</p>
        <NuxtLink to="/#scrolling">Smooth scrolling</NuxtLink>
        <NuxtLink to="/#buttons">Buttons and gestures</NuxtLink>
        <NuxtLink to="/#pointer">Pointer and cursors</NuxtLink>
        <NuxtLink to="/#profiles">Per-app profiles</NuxtLink>
      </nav>
      <nav aria-label="Project">
        <p class="label">Project</p>
        <a href="https://github.com/panelab/smooly" rel="noopener">Source code</a>
        <a href="https://github.com/panelab/smooly/issues" rel="noopener">Report an issue</a>
        <a href="https://github.com/panelab/smooly/blob/master/LICENSE" rel="noopener">MIT License</a>
        <a href="/llms.txt">llms.txt</a>
      </nav>
    </div>
    <div class="wrap mark" aria-hidden="true">smooly</div>
  </footer>
</template>

<style scoped>
.footer { border-block-start: 1px solid var(--line); padding-block-start: 64px; color: var(--text-2); font-size: 14px; overflow: clip; }
.grid { display: grid; grid-template-columns: minmax(0, 2fr) repeat(3, minmax(0, 1fr)); gap: 40px; }
.brand { display: inline-flex; align-items: center; gap: 10px; color: var(--text); font-weight: 600; font-size: 17px; letter-spacing: -0.02em; }
.brand img { border-radius: 5px; }
.about p { margin: 14px 0 0; max-width: 36ch; color: var(--text-3); }
nav { display: flex; flex-direction: column; gap: 10px; align-items: flex-start; }
nav .label { margin-block-end: 6px; }
nav a { transition: color 150ms ease-out; }
@media (hover: hover) { nav a:hover { color: var(--text); } }
.mark { font-size: clamp(96px, 22vw, 300px); font-weight: 600; letter-spacing: -0.07em; line-height: 0.8; margin-block-start: 56px;
  background: linear-gradient(oklch(1 0 0 / 0.14), transparent 85%); -webkit-background-clip: text; background-clip: text; color: transparent; user-select: none; }
@media (max-width: 860px) { .grid { grid-template-columns: repeat(2, minmax(0, 1fr)); } .about { grid-column: 1 / -1; } }
</style>
