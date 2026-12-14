export default defineEventHandler((event) => {
  const { siteUrl, version } = useRuntimeConfig(event).public
  setHeader(event, 'content-type', 'text/markdown; charset=utf-8')
  return llmsIndex(siteUrl, version)
})
