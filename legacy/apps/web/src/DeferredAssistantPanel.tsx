import { useState, type ComponentProps } from 'react'
import type { AssistantPanel } from './AssistantPanel'
import './assistant.css'

/** Once opened, keep the panel mounted so hiding it preserves the draft and session. */
export function DeferredAssistantPanel(props: ComponentProps<typeof AssistantPanel>) {
  const [Panel, setPanel] = useState<typeof AssistantPanel | null>(null)
  const [state, setState] = useState<'idle' | 'loading' | 'error'>('idle')
  if (Panel) return <Panel {...props} initiallyOpen />
  return <button className="btn ai-launch" aria-expanded={false} disabled={state === 'loading'}
    onClick={async () => {
      setState('loading')
      try {
        const { AssistantPanel } = await import('./AssistantPanel')
        setPanel(() => AssistantPanel)
      } catch { setState('error') }
    }}>{state === 'error' ? '重新加载 AI 助手' : state === 'loading' ? '正在加载…' : '✦ AI 助手'}</button>
}
