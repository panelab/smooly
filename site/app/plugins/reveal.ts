// v-reveal: fades a block in the first time it enters the viewport, then forgets it.
// One IntersectionObserver for the whole page (not one per element), unobserved after
// the first hit, so a revealed section costs nothing afterwards.
import type { Directive } from 'vue'

export default defineNuxtPlugin((nuxtApp) => {
  let io: IntersectionObserver | null = null
  const observer = () =>
    (io ??= new IntersectionObserver(
      (entries) => {
        for (const e of entries) {
          if (!e.isIntersecting) continue
          e.target.classList.add('in')
          io!.unobserve(e.target)
        }
      },
      { rootMargin: '0px 0px -12% 0px', threshold: 0.08 },
    ))

  const reveal: Directive<HTMLElement, number | undefined> = {
    getSSRProps: () => ({ class: 'reveal' }),
    mounted(el, binding) {
      el.classList.add('reveal')
      if (binding.value) el.style.transitionDelay = `${binding.value}ms`
      observer().observe(el)
    },
    unmounted(el) { io?.unobserve(el) },
  }
  nuxtApp.vueApp.directive('reveal', reveal)
})
