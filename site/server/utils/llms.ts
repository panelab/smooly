// Markdown versions of the site for AI assistants (the llms.txt convention): a short
// index at /llms.txt and everything at /llms-full.txt, built from the same content.
import { chapters, faq, matrix, modifiers, platforms, REPO, RELEASES, smoothness, summary, tagline, type OS } from '#shared/content'

const table = (head: readonly string[], rows: readonly (readonly string[])[]) =>
  [`| ${head.map((h) => h || 'Feature').join(' | ')} |`, `|${head.map(() => '---').join('|')}|`, ...rows.map((r) => `| ${r.map((v) => v || '—').join(' | ')} |`)].join('\n')

export function llmsIndex(site: string, version: string) {
  return `# smooly

> ${summary}

${tagline} Current version: ${version}. License: MIT. Price: free. Source: ${REPO}

## Pages
- [Home: every feature](${site}/): smooth scrolling, buttons and gestures, pointer and cursors, per-app profiles, platform comparison, install, FAQ
- [smooly for Mac](${site}/mac): ${platforms.macos.description}
- [smooly for Windows](${site}/windows): ${platforms.windows.description}
- [smooly for Linux](${site}/linux): ${platforms.linux.description}
- [Full details as Markdown](${site}/llms-full.txt)

## Downloads
- macOS (.dmg): ${site}/download/macos
- Windows (setup.exe): ${site}/download/windows
- Linux (AppImage): ${site}/download/linux
- All releases: ${RELEASES}

## Install with a command
${(Object.keys(platforms) as OS[]).map((o) => platforms[o].install.map((i) => `- ${platforms[o].name}, ${i.k}: \`${i.c}\``).join('\n')).join('\n')}

## Optional
- [Source code and README](${REPO})
- [Release notes](${REPO}/releases)
- [Report an issue](${REPO}/issues)
`
}

export function llmsFull(site: string, version: string) {
  const ch = chapters.map((c) => `## ${c.kicker}\n\n${c.lede}\n\n${c.points.map((p) => `- **${p.t}**: ${p.d}`).join('\n')}\n`).join('\n')
  const pl = (Object.keys(platforms) as OS[]).map((o) => {
    const p = platforms[o]
    return `## smooly for ${p.name}\n\n${p.intro}\n\nRequires: ${p.requires}. Page: ${site}/${p.slug}\n\n${p.highlights.map((h) => `- **${h.t}**: ${h.d}`).join('\n')}\n\nInstall:\n${p.install.map((i) => `- ${i.k}: \`${i.c}\``).join('\n')}\n\n${p.note}\n\n${p.faq.map((f) => `**${f.q}** ${f.a}`).join('\n\n')}\n`
  }).join('\n')
  return `# smooly: ${tagline}

> ${summary}

- Website: ${site}/
- Version: ${version}
- License: MIT (free and open source, no account, no telemetry)
- Platforms: macOS 12+ (Apple silicon and Intel), Windows 10 and 11, Linux (Wayland and X11)
- Source: ${REPO}
- Downloads: ${RELEASES}

${ch}
## Keyboard modifiers (macOS defaults)

${modifiers.map((m) => `- ${m.sym} ${m.key}: ${m.name} (${m.note})`).join('\n')}

## Smoothness levels (messages per wheel notch)

${table(smoothness.head, smoothness.rows)}

## Platform support

${table(matrix.head, matrix.rows)}

${pl}
## Frequently asked questions

${faq.map((f) => `### ${f.q}\n\n${f.a}`).join('\n\n')}
`
}
