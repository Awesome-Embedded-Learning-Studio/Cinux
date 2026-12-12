// API 组页共享的组件属性、函数卡片与非函数符号小节。

import type { ApiGroup, ApiSymbol } from '../model/symbol'
import { anchorOf, githubLink, type ApiRepo } from './links'

export const KIND_ORDER = ['function', 'variable', 'enum', 'typedef']

export const KIND_TITLES: Record<string, string> = {
  function: '函数',
  variable: '变量',
  enum: '枚举',
  typedef: '类型别名',
  friend: '友元',
}

export function attr(value: unknown): string {
  return JSON.stringify(value).replace(/&/g, '&amp;').replace(/'/g, '&#39;')
    .replace(/</g, '&lt;').replace(/>/g, '&gt;')
}

export function text(value: string): string {
  return value.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;')
    .replace(/\{/g, '&#123;').replace(/\}/g, '&#125;').replace(/\|/g, '\\|')
}

function fence(code: string): string {
  return `\`\`\`cpp:no-line-numbers\n${code}\n\`\`\``
}

export interface GroupContext {
  group: ApiGroup
  members: ApiSymbol[]
  byId: ReadonlyMap<string, ApiSymbol>
  repo: ApiRepo
}

interface CardOptions {
  namespace: string
  heading: string
  summary: string
  qualifier?: string
  example?: string
  showBrief?: boolean
  showEmptyDirection?: boolean
}

/** 两种组页共享调用链接、转义与插槽格式，导读和标题由组页决定。 */
export function functionCard(s: ApiSymbol, context: GroupContext, options: CardOptions): string[] {
  const { group, byId, repo } = context
  const { namespace, heading, summary, qualifier = '', example, showBrief, showEmptyDirection } = options
  const lines: string[] = []
  const seen = new Set([s.id])
  const callers = s.referencedBy.filter(r => {
    if (seen.has(r.id)) return false
    seen.add(r.id)
    return true
  }).map(r => {
    const target = byId.get(r.id)
    const targetGroup = target?.groups.find(g => g === group.name) || target?.groups[0]
    return {
      name: r.name,
      href: target && targetGroup ? `/api/${targetGroup}/#${anchorOf(target)}` : '',
    }
  })
  const meta = {
    name: s.name,
    anchor: anchorOf(s),
    namespace,
    qualifier,
    since: s.since,
    source: githubLink(s, repo),
    sourceLabel: `${s.location.file}:${s.location.line}`,
    summary,
    callers,
  }

  lines.push(`<ApiFunctionCard v-bind='${attr(meta)}'>`, '',
    '<template #heading>', '',
    `### ${text(heading)} {#${anchorOf(s)}}`, '', '</template>', '',
    '<template #declaration>', '', fence(s.signature.replace(s.qualifiedName, s.name)), '', '</template>', '')

  if (example) {
    lines.push('<template #example>', '', fence(example), '', '</template>', '')
  }

  if (showBrief && s.brief) lines.push(text(s.brief), '')
  if (s.details) lines.push(text(s.details), '')

  if (s.params.length) {
    lines.push('<template #parameters>', '', '| 参数 | 类型 | 说明 |', '| --- | --- | --- |')
    for (const p of s.params) {
      const dir = p.direction || showEmptyDirection
        ? ` <span class="api-param-direction">${text(p.direction || '')}</span>` : ''
      lines.push(`| \`${text(p.name)}\`${dir} | \`${text(p.type)}\` | ${text(p.description)} |`)
    }
    lines.push('', '</template>', '')
  }
  if (s.returns && !/^(none|无)$/i.test(s.returns)) {
    lines.push('<template #returns>', '', text(s.returns), '', '</template>', '')
  }
  if (s.note && !/^(none|无)$/i.test(s.note)) {
    lines.push('<template #notes>', '', `> ${text(s.note)}`, '', '</template>', '')
  }
  if (s.warning && !/^(none|无)$/i.test(s.warning)) {
    lines.push('<template #warning>', '', text(s.warning), '', '</template>', '')
  }
  lines.push('</ApiFunctionCard>', '')
  return lines
}

/** md 表格与正文里的管道符转义 */
export function esc(text: string): string {
  return text.replace(/\|/g, '\\|')
}

function formatParams(s: ApiSymbol): string {
  if (s.params.length === 0) return ''
  const hasDesc = s.params.some(p => p.description)
  if (!hasDesc) return ''
  const dirMark = (d?: string) => (d ? `\`${d}\`` : '')
  const rows = s.params
    .map(p => `| \`${esc(p.name)}\` | ${dirMark(p.direction)} | ${esc(p.description)} |`)
    .join('\n')
  return `| 参数 | 方向 | 说明 |\n|---|---|---|\n${rows}\n`
}

export function symbolSection(s: ApiSymbol, repo: ApiRepo): string {
  const parts: string[] = []
  parts.push(`#### ${esc(s.qualifiedName)} {#${anchorOf(s)}}`)
  parts.push('')
  parts.push('```cpp')
  // 枚举的原始签名只有底层类型加名字,读不出这是枚举,补上 enum 与底层类型
  parts.push(esc(s.kind === 'enum' && s.returnType ? `enum ${s.name} : ${s.returnType}` : s.signature))
  parts.push('```')
  parts.push('')
  if (s.brief) {
    parts.push(esc(s.brief))
    parts.push('')
  }
  if (s.details) {
    parts.push(esc(s.details))
    parts.push('')
  }
  const table = formatParams(s)
  if (table) {
    parts.push(table)
    parts.push('')
  }
  if (s.kind === 'enum' && s.values.length > 0) {
    parts.push('| 取值 | 说明 |')
    parts.push('| --- | --- |')
    for (const v of s.values) {
      const value = v.value ? ` ${esc(v.value)}` : ''
      parts.push(`| \`${esc(v.name)}\`${value} | ${esc(v.brief) || '—'} |`)
    }
    parts.push('')
  }
  if (s.returns && !/^(none|无)$/i.test(s.returns)) {
    parts.push(`**返回** ${esc(s.returns)}`)
    parts.push('')
  }
  if (s.note) {
    parts.push(`> **注** ${esc(s.note)}`)
    parts.push('>')
    parts.push('')
  }
  if (s.warning && !/^(none|无)$/i.test(s.warning)) {
    parts.push(`> **警告** ${esc(s.warning)}`)
    parts.push('')
  }
  if (s.referencedBy.length > 0) {
    const MAX_SHOW = 8
    const shown = s.referencedBy.slice(0, MAX_SHOW).map(r => `\`${esc(r.name)}\``)
    const rest = s.referencedBy.length - MAX_SHOW
    const suffix = rest > 0 ? ` 等共 ${s.referencedBy.length} 处` : ''
    parts.push(`**被调用** ${shown.join(' ')}${suffix}`)
    parts.push('')
  }
  const meta: string[] = []
  if (s.since) meta.push(`自 \`${s.since}\``)
  const link = githubLink(s, repo)
  if (link) meta.push(`[源码 ${s.location.file}:${s.location.line}](${link})`)
  if (meta.length > 0) {
    parts.push(meta.join(' · '))
    parts.push('')
  }
  return parts.join('\n')
}

export function variablesTable(vars: ApiSymbol[], repo: ApiRepo): string {
  const rows = vars
    .map(v => {
      const link = githubLink(v, repo)
      const src = link ? `[\`${v.location.file}:${v.location.line}\`](${link})` : ''
      const since = v.since ? `\`${v.since}\`` : ''
      const brief = v.brief || '—'
      const anchor = `<span id="${anchorOf(v)}"></span>`
      return `| ${anchor}\`${esc(v.name)}\` | \`${esc(v.returnType)}\` | ${esc(brief)} | ${since || '—'} | ${src} |`
    })
    .join('\n')
  return `| 名称 | 类型 | 说明 | 自 | 源码 |\n|---|---|---|---|---|\n${rows}\n`
}
