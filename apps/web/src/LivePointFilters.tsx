import React from 'react'
import { LIVE_POINT_FILTERS, type LivePointFilter } from './live-point-filter'

export function LivePointFilters({ search, source, sources, mode, counts, rulesReady, ruleError, extraFiltered = false, readingRules = false, onRetryRules, onSearch, onSource, onMode, onClear, english = false }: {
  search: string; source: string; sources: readonly string[]; mode: LivePointFilter; counts: Record<LivePointFilter, number>; rulesReady: boolean; ruleError: boolean
  onSearch: (value: string) => void; onSource: (value: string) => void; onMode: (value: LivePointFilter) => void; onClear: () => void; english?: boolean
  extraFiltered?: boolean; readingRules?: boolean; onRetryRules?: () => void
}) {
  const text = (zh: string, en: string) => english ? en : zh
  const names = { all: text('全部', 'All'), attention: text('需关注', 'Attention'), alarm: text('已触发告警', 'Triggered alarms'), data: text('数据异常/过期', 'Invalid / stale'), unknown: text('规则待定', 'Unknown rules') }
  const filtered = !!search.trim() || !!source || mode !== 'all' || extraFiltered
  return <section className="live-point-filters" aria-label={text('实时点位筛选', 'Live point filters')}>
    <div className="live-filter-row">
      <label className="live-point-search">
        <span className="sr-only">{text('搜索点位', 'Find points')}</span>
        <input className="hist-input" value={search} placeholder={text('搜索名称、分组、0x地址、id:编号…', 'Search name, group, 0x addr, id:number…')} onChange={e => onSearch(e.target.value)} />
      </label>
      {(sources.length > 1 || !!source) && <label className="live-source-select">
        <span className="sr-only">{text('配置从站', 'Configured slave')}</span>
        <select className="hist-input" aria-label={text('配置从站', 'Configured slave')} value={source} onChange={e => onSource(e.target.value)}><option value="">{text('全部从站', 'All slaves')}</option>{sources.map(value => <option key={value} value={value}>{value === '?' ? text('来源未知', 'Unknown source') : text('从站 ', 'Slave ') + value}</option>)}</select>
      </label>}
      <div className="live-point-status-filters" role="group" aria-label={text('按状态筛选', 'Filter by status')}>{LIVE_POINT_FILTERS.map(value => <button key={value} type="button" className={'filter-pill' + (mode === value ? ' selected' : '') + (value !== 'all' && counts[value] === 0 ? ' is-zero' : '') + (value === 'alarm' && counts.alarm > 0 ? ' has-alert' : '') + (value === 'attention' && counts.attention > 0 ? ' has-warn' : '')} aria-pressed={mode === value} onClick={() => onMode(value)}>{names[value]} <strong>{counts[value]}</strong></button>)}</div>
      <button type="button" className="btn btn-sm btn-ghost live-clear-btn" disabled={!filtered} onClick={onClear}>{text('清除全部筛选', 'Clear all filters')}</button>
    </div>
    <p className="sr-only" role="status">{text('数量按当前搜索和从站统计，分组摘要仍代表完整分组。需关注包含行内已触发告警、数据异常和已知规则的待定结果；被多字点覆盖的行只列入全部，相关规则请核对顶部摘要和点表配置。', 'Counts use the current search and slave scope; group summaries cover full groups. Attention includes triggered row alarms, data issues and unknown results for loaded rules. Rows covered by multiword points appear only in All; check their rules in the top summary and point definitions.')}</p>
    {(!rulesReady || ruleError) && <div className="inline-alert warn" role="status"><span>{text(ruleError ? '规则读取失败，告警筛选可能不完整，当前保留已载入规则；数量为0不代表无告警。' : '规则尚未核实，告警筛选暂不完整；数量为0不代表无告警。', ruleError ? 'Rule loading failed; alarm filters may be incomplete and retain loaded rules. Zero does not prove no alarms.' : 'Rules are unverified. Alarm filters are incomplete; zero does not prove no alarms.')}</span>{onRetryRules && <button type="button" className="btn btn-sm" disabled={readingRules} onClick={onRetryRules}>{text(readingRules ? '正在读取规则…' : '重新读取规则', readingRules ? 'Reading rules…' : 'Read rules again')}</button>}</div>}
    {rulesReady && !ruleError && readingRules && <p className="alarm-rule-refresh" role="status">{text('正在刷新规则，筛选按上次读取结果。', 'Refreshing rules; filters use the last read.')}</p>}
    {filtered && <p className="sr-only">{text('筛选期间临时展开匹配分组；清除全部筛选后恢复原折叠状态。只改变页面显示，不改变采集或规则。', 'Matching groups expand while filtering; clearing filters restores previous folds. Display only; sampling and rules are unchanged.')}</p>}
  </section>
}
