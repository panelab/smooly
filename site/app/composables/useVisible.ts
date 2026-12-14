// True while the element is on screen and the tab is visible: animation loops run only
// then (hidden means inert: no rAF burning battery behind another tab or below the fold).
import { computed, onBeforeUnmount, onMounted, ref, type Ref } from 'vue'

export function useVisible(el: Ref<HTMLElement | null>) {
  const onScreen = ref(false)
  const tabVisible = ref(true)
  const visible = computed(() => onScreen.value && tabVisible.value)
  let io: IntersectionObserver | null = null
  const onVis = () => { tabVisible.value = document.visibilityState === 'visible' }
  onMounted(() => {
    onVis()
    document.addEventListener('visibilitychange', onVis)
    io = new IntersectionObserver(([e]) => { onScreen.value = !!e?.isIntersecting }, { threshold: 0.05 })
    if (el.value) io.observe(el.value)
  })
  onBeforeUnmount(() => {
    document.removeEventListener('visibilitychange', onVis)
    io?.disconnect()
  })
  return visible
}

export function useReducedMotion() {
  const reduced = ref(false)
  onMounted(() => {
    const mq = window.matchMedia('(prefers-reduced-motion: reduce)')
    reduced.value = mq.matches
    mq.addEventListener('change', (e) => { reduced.value = e.matches })
  })
  return reduced
}
