// smooly landing site: Nuxt (Vite) on Cloudflare Pages. Every page is prerendered to
// static HTML (fast first paint, fully crawlable, readable by AI agents without
// JavaScript); /download/* runs as a Pages Function and redirects to the newest release.
import { readFileSync } from 'node:fs'

const siteUrl = process.env.NUXT_PUBLIC_SITE_URL || 'https://smooly.pages.dev'
// The app's version, from the main CMakeLists.txt, for structured data.
const version = (() => {
  try { return /project\(\s*smooly\s+VERSION\s+([\d.]+)/i.exec(readFileSync('../CMakeLists.txt', 'utf8'))?.[1] ?? '' } catch { return '' }
})()

export default defineNuxtConfig({
  compatibilityDate: '2026-11-01',
  devtools: { enabled: false },
  css: [
    // SF Pro on Apple devices (the system font, never downloaded); Inter with optical
    // sizing everywhere else; SF Mono or Geist Mono for code.
    '@fontsource-variable/inter/opsz.css',
    '@fontsource-variable/geist-mono/index.css',
    '~/assets/main.css',
  ],
  runtimeConfig: { public: { siteUrl, version, built: new Date().toISOString().slice(0, 10) } },
  app: {
    head: {
      htmlAttrs: { lang: 'en' },
      meta: [
        { name: 'viewport', content: 'width=device-width, initial-scale=1, viewport-fit=cover' },
        { name: 'theme-color', content: '#000000' },
        { name: 'color-scheme', content: 'dark' },
        { name: 'author', content: 'panelab' },
      ],
      link: [
        { rel: 'icon', type: 'image/svg+xml', href: '/favicon.svg' },
        { rel: 'apple-touch-icon', href: '/apple-touch-icon.png' },
        { rel: 'alternate', type: 'text/markdown', href: '/llms.txt', title: 'smooly for AI assistants' },
      ],
    },
  },
  nitro: {
    preset: 'cloudflare_pages',
    prerender: {
      routes: ['/', '/mac', '/windows', '/linux', '/sitemap.xml', '/robots.txt', '/llms.txt', '/llms-full.txt'],
      crawlLinks: false,
      // mac.html rather than mac/index.html: Pages then serves /mac itself, matching the
      // canonical URL, instead of redirecting to /mac/.
      autoSubfolderIndex: false,
    },
  },
  routeRules: {
    '/_nuxt/**': { headers: { 'cache-control': 'public, max-age=31536000, immutable' } },
    '/shots/**': { headers: { 'cache-control': 'public, max-age=86400' } },
  },
  experimental: { payloadExtraction: true },
})
