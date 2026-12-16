<script setup lang="ts">
// "Download for <your OS>" once the visitor's OS is known; before that (and in the
// prerendered HTML) a neutral link to the install section.
const props = defineProps<{ os?: 'macos' | 'windows' | 'linux' }>()
const guessed = useOs()
const os = computed(() => props.os ?? guessed.value)
</script>

<template>
  <a v-if="os" class="btn btn-primary" :href="`/download/${os}`">
    <svg viewBox="0 0 16 16" aria-hidden="true"><path d="M8 2.5v8m0 0L4.75 7.25M8 10.5l3.25-3.25M3 13.5h10" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" /></svg>
    Download for {{ osName[os] }}
  </a>
  <a v-else class="btn btn-primary" href="/#install">Download smooly</a>
</template>
