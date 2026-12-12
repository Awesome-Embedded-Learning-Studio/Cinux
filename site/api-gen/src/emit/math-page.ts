import { anchorOf } from './links'
import { attr, functionCard, type GroupContext } from './sections'

// 人工维护的导读与用例；签名、参数、版本和调用关系始终来自源码。
const GUIDE: Record<string, { summary: string, category: string, example: string }> = {
  AlignDown: {
    summary: '向下对齐，找到当前地址所在单元的起点。', category: '内存对齐',
    example: 'constexpr auto page = AlignDown(4097, 4096);\n// page = 4096 · 所在页的起始地址\n\nstatic_assert(AlignDown(8192, 4096) == 8192);',
  },
  AlignUp: {
    summary: '向上对齐，为数据预留足够的整单元空间。', category: '内存对齐',
    example: 'constexpr auto bytes = AlignUp(4097, 4096);\n// bytes = 8192 · 需要两个完整页\n\nstatic_assert(AlignUp(8192, 4096) == 8192);',
  },
  Ceil: {
    summary: '向上取整，计算容纳数值需要多少个单元。', category: '计数与区间',
    example: 'constexpr auto pages = Ceil(4097, 4096);\n// pages = 2 · 返回单元数量\n\nstatic_assert(Ceil(8192, 4096) == 2);',
  },
  Clamp: {
    summary: '限制上下界，把数值收进一个闭区间。', category: '边界取值',
    example: 'constexpr auto bounded = Clamp(120, 0, 100);\n// bounded = 100 · 超过上界时返回上界\n\nstatic_assert(Clamp(42, 0, 100) == 42);',
  },
  Floor: {
    summary: '向下取整，计算数值包含多少个完整单元。', category: '计数与区间',
    example: 'constexpr auto pages = Floor(4097, 4096);\n// pages = 1 · 只计算完整单元\n\nstatic_assert(Floor(8192, 4096) == 2);',
  },
  Max: {
    summary: '取两者中的较大值。', category: '边界取值',
    example: 'constexpr auto capacity = Max(512, 4096);\n// capacity = 4096\n\nstatic_assert(Max(42, 42) == 42);',
  },
  Min: {
    summary: '取两者中的较小值。', category: '边界取值',
    example: 'constexpr auto readable = Min(4096, 512);\n// readable = 512\n\nstatic_assert(Min(42, 42) == 42);',
  },
  Span: {
    summary: '计算覆盖半开区间 [base, top) 的单元数。', category: '计数与区间',
    example: 'constexpr auto pages = Span(4095, 4097, 4096);\n// pages = 2 · 区间跨过了页边界\n\nstatic_assert(Span(4096, 4096, 4096) == 0);',
  },
}

export function mathGroupPage(context: GroupContext, documented: number): string {
  const { group, members } = context
  const items = members.map(s => ({
    name: s.name, anchor: anchorOf(s),
    summary: GUIDE[s.name]?.summary || s.brief,
    category: GUIDE[s.name]?.category || '其他',
  }))
  const lines = [
    '---', `title: ${group.title}`, 'pageClass: api-rich-page', 'outline: [2, 3]', '---', '',
    `<ApiModuleOverview namespace="cinux::base::math" :properties='["header-only", "constexpr"]' :count='${attr(members.length)}' :documented='${attr(documented)}'>`, '',
    '# 数学 <span class="api-module__english">Math</span>', '',
    '从一个数值，到恰好的边界。对齐地址、约束范围，或计算跨过的每一页。', '',
    '</ApiModuleOverview>', '',
    '## 函数速览 {#overview}', '',
    `<ApiFunctionIndex :items='${attr(items)}' />`, '',
    '## 对齐实验室 {#playground}', '',
    '<ApiMathPlayground />', '',
    '## 接口参考 {#reference}', '',
  ]

  for (const s of members) {
    const guide = GUIDE[s.name]
    lines.push(...functionCard(s, context, {
      namespace: s.qualifiedName.slice(0, s.qualifiedName.lastIndexOf('::')),
      heading: s.name,
      qualifier: 'constexpr',
      summary: guide?.summary || s.brief,
      example: guide && `#include <cinux/math.hpp>\nusing namespace cinux::base::math;\n\n${guide.example}`,
      showBrief: true,
      showEmptyDirection: true,
    }))
  }
  return lines.join('\n')
}
