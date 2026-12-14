// /download/macos | windows | linux: a 302 to that platform's file in the newest GitHub
// release, so the buttons never go stale. The release list is cached at Cloudflare's edge
// for 10 minutes; if GitHub can't be reached, the releases page is the fallback.
const REPO = 'panelab/smooly'
const PICK: Record<string, (n: string) => boolean> = {
  macos: (n) => n.endsWith('-macos.dmg'),
  windows: (n) => n.endsWith('-setup.exe'),
  linux: (n) => n.endsWith('.AppImage'),
}

export default defineEventHandler(async (event) => {
  const os = getRouterParam(event, 'os') ?? ''
  const pick = PICK[os]
  if (!pick) throw createError({ statusCode: 404, statusMessage: 'Unknown platform' })
  const fallback = `https://github.com/${REPO}/releases/latest`
  try {
    const res = await fetch(`https://api.github.com/repos/${REPO}/releases/latest`, {
      headers: { accept: 'application/vnd.github+json', 'user-agent': 'smooly-site' },
      // Cloudflare edge cache: one GitHub call per colo per 10 minutes.
      cf: { cacheTtl: 600, cacheEverything: true },
    } as RequestInit)
    if (!res.ok) return sendRedirect(event, fallback, 302)
    const rel = (await res.json()) as { assets?: { name: string; browser_download_url: string }[] }
    const asset = rel.assets?.find((a) => pick(a.name))
    setHeader(event, 'cache-control', 'public, max-age=300')
    return sendRedirect(event, asset?.browser_download_url ?? fallback, 302)
  } catch {
    return sendRedirect(event, fallback, 302)
  }
})
