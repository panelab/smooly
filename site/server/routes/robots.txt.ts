// Every crawler is welcome, AI assistants and answer engines included: being findable
// from ChatGPT, Claude, Perplexity and Gemini is the point. Only the redirects are off-limits.
const AI_BOTS = ['GPTBot', 'OAI-SearchBot', 'ChatGPT-User', 'ClaudeBot', 'Claude-User', 'Claude-SearchBot', 'anthropic-ai',
  'PerplexityBot', 'Perplexity-User', 'Google-Extended', 'Applebot', 'Applebot-Extended', 'Bingbot', 'DuckAssistBot',
  'Amazonbot', 'meta-externalagent', 'MistralAI-User', 'CCBot', 'cohere-ai', 'YouBot']

export default defineEventHandler((event) => {
  const site = useRuntimeConfig(event).public.siteUrl
  setHeader(event, 'content-type', 'text/plain; charset=utf-8')
  const ai = AI_BOTS.map((b) => `User-agent: ${b}\nAllow: /\nDisallow: /download/\n`).join('\n')
  return `User-agent: *\nAllow: /\nDisallow: /download/\n\n${ai}\n# A plain-text guide for AI assistants: ${site}/llms.txt\nSitemap: ${site}/sitemap.xml\n`
})
