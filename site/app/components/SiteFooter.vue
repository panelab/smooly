<template>
  <footer class="footer">
    <div class="wrap row">
      <div class="brand"><img src="/favicon.svg" alt="" width="20" height="20"><span>smooly</span></div>
      <nav aria-label="Project" class="links">
        <a href="https://github.com/panelab/smooly" rel="noopener">Source</a>
        <a href="https://github.com/panelab/smooly/releases" rel="noopener">Releases</a>
        <a href="https://github.com/panelab/smooly/issues" rel="noopener">Report an issue</a>
        <a href="https://github.com/panelab/smooly/blob/master/LICENSE" rel="noopener">MIT License</a>
      </nav>
    </div>
  </footer>
</template>

<style scoped>
.footer { border-block-start: 1px solid var(--line); padding-block: 40px; color: var(--text-3); font-size: 14px; }
.row { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: 20px; }
.brand { display: inline-flex; align-items: center; gap: 10px; color: var(--text); font-weight: 650; }
.brand img { border-radius: 5px; }
.links { display: flex; flex-wrap: wrap; gap: 8px 24px; }
.links a { transition: color 150ms ease-out; }
@media (hover: hover) { .links a:hover { color: var(--text); } }
</style>
