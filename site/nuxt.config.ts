// smooly landing page: Nuxt (Vite) on Cloudflare Pages. The home page is
// prerendered to static HTML (fast first paint, fully crawlable); /download/* runs as a
// Pages Function and redirects to the newest GitHub release asset.
const siteUrl = process.env.NUXT_PUBLIC_SITE_URL || 'https://smooly.pages.dev'

export default defineNuxtConfig({
  compatibilityDate: '2026-11-01',
  devtools: { enabled: false },
  css: ['~/assets/main.css'],
  runtimeConfig: { public: { siteUrl } },
  app: {
    head: {
      htmlAttrs: { lang: 'en' },
      meta: [
        { name: 'viewport', content: 'width=device-width, initial-scale=1, viewport-fit=cover' },
        { name: 'theme-color', content: '#000000' },
        { name: 'color-scheme', content: 'dark' },
      ],
      link: [{ rel: 'icon', type: 'image/svg+xml', href: '/favicon.svg' }],
    },
  },
  nitro: {
    preset: 'cloudflare_pages',
    prerender: { routes: ['/', '/sitemap.xml', '/robots.txt'], crawlLinks: false },
    cloudflare: { deployConfig: false, nodeCompat: true },
  },
  routeRules: {
    '/_nuxt/**': { headers: { 'cache-control': 'public, max-age=31536000, immutable' } },
  },
  experimental: { payloadExtraction: true },
})
