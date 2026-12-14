export default defineEventHandler((event) => {
  const { siteUrl: site, built } = useRuntimeConfig(event).public
  setHeader(event, 'content-type', 'application/xml; charset=utf-8')
  const pages: [string, string][] = [['/', '1.0'], ['/mac', '0.9'], ['/windows', '0.9'], ['/linux', '0.9']]
  const urls = pages.map(([p, pr]) =>
    `  <url><loc>${site}${p}</loc><lastmod>${built}</lastmod><changefreq>weekly</changefreq><priority>${pr}</priority>` +
    (p === '/' ? `<image:image><image:loc>${site}/og.png</image:loc></image:image>` : '') + '</url>').join('\n')
  return `<?xml version="1.0" encoding="UTF-8"?>
<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9" xmlns:image="http://www.google.com/schemas/sitemap-image/1.1">
${urls}
</urlset>
`
})
