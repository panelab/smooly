// The visitor's OS, guessed after mount only: prerendered HTML stays identical for
// everyone (cacheable, no hydration mismatch).
import type { OS } from '#shared/content'

export function useOs() {
  const os = ref<OS | null>(null)
  onMounted(() => {
    const p = (((navigator as any).userAgentData?.platform as string) || navigator.userAgent || '').toLowerCase()
    os.value = p.includes('win') ? 'windows' : p.includes('mac') ? 'macos' : (p.includes('linux') || p.includes('x11')) && !p.includes('android') ? 'linux' : null
  })
  return os
}

export const osName: Record<OS, string> = { macos: 'macOS', windows: 'Windows', linux: 'Linux' }
