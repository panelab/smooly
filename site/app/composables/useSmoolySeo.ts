// Per-page SEO: title, description, canonical, Open Graph and one JSON-LD @graph
// (WebSite, Organization, SoftwareApplication, FAQPage, BreadcrumbList) so search
// engines and AI assistants get the same facts the page shows.
import { chapters, REPO, RELEASES, summary } from '#shared/content'

type Faq = readonly { q: string; a: string }[]
export function useSmoolySeo(o: { title: string; description: string; path: string; faq: Faq; crumb?: string; os?: string }) {
  const { public: { siteUrl, version } } = useRuntimeConfig()
  const url = siteUrl + o.path
  const image = siteUrl + '/og.png'
  useSeoMeta({
    title: o.title,
    description: o.description,
    ogType: 'website', ogSiteName: 'smooly', ogLocale: 'en_US',
    ogTitle: o.title, ogDescription: o.description, ogUrl: url,
    ogImage: image, ogImageWidth: 1200, ogImageHeight: 630, ogImageAlt: 'smooly: any mouse, trackpad smooth',
    twitterCard: 'summary_large_image', twitterTitle: o.title, twitterDescription: o.description, twitterImage: image,
    robots: 'index, follow, max-image-preview:large, max-snippet:-1',
  })
  const app = {
    '@type': 'SoftwareApplication',
    '@id': siteUrl + '/#app',
    name: 'smooly',
    alternateName: 'smooly mouse utility',
    description: summary,
    url: siteUrl + '/',
    applicationCategory: 'UtilitiesApplication',
    applicationSubCategory: 'Mouse utility',
    operatingSystem: o.os ?? 'macOS 12+, Windows 10, Windows 11, Linux',
    softwareVersion: version || undefined,
    license: 'https://opensource.org/licenses/MIT',
    isAccessibleForFree: true,
    downloadUrl: RELEASES,
    installUrl: siteUrl + '/#install',
    softwareHelp: REPO + '#readme',
    releaseNotes: REPO + '/releases',
    codeRepository: REPO,
    image,
    screenshot: chapters.filter((c) => c.shot).map((c) => ({ '@type': 'ImageObject', url: siteUrl + c.shot!.src, caption: c.shot!.alt })),
    featureList: chapters.flatMap((c) => c.points.map((p) => p.t)),
    publisher: { '@id': siteUrl + '/#org' },
    offers: { '@type': 'Offer', price: '0', priceCurrency: 'USD' },
  }
  const graph: Record<string, unknown>[] = [
    { '@type': 'WebSite', '@id': siteUrl + '/#site', url: siteUrl + '/', name: 'smooly', description: summary, publisher: { '@id': siteUrl + '/#org' }, inLanguage: 'en' },
    { '@type': 'Organization', '@id': siteUrl + '/#org', name: 'panelab', url: siteUrl + '/', logo: siteUrl + '/apple-touch-icon.png', sameAs: [REPO, 'https://github.com/panelab'] },
    app,
    { '@type': 'WebPage', '@id': url + '#page', url, name: o.title, description: o.description, isPartOf: { '@id': siteUrl + '/#site' }, about: { '@id': siteUrl + '/#app' }, primaryImageOfPage: image, inLanguage: 'en' },
    { '@type': 'FAQPage', '@id': url + '#faq', mainEntity: o.faq.map((f) => ({ '@type': 'Question', name: f.q, acceptedAnswer: { '@type': 'Answer', text: f.a } })) },
  ]
  if (o.crumb) graph.push({ '@type': 'BreadcrumbList', itemListElement: [
    { '@type': 'ListItem', position: 1, name: 'smooly', item: siteUrl + '/' },
    { '@type': 'ListItem', position: 2, name: o.crumb, item: url },
  ] })
  useHead({
    link: [{ rel: 'canonical', href: url }],
    noscript: [{ innerHTML: '<style>.reveal{opacity:1!important;translate:none!important;filter:none!important}</style>' }],
    script: [{ type: 'application/ld+json', innerHTML: JSON.stringify({ '@context': 'https://schema.org', '@graph': graph }) }],
  })
}
