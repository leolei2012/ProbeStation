import { createContext, useContext, type ReactNode } from 'react'
import { showOperationNotice } from './OperationNotifications'
import { useExportJobs } from './database-export-jobs'

const ExportContext = createContext<ReturnType<typeof useExportJobs> | null>(null)

/** Keep watching server jobs when the operator returns to live device readings. */
export function DatabaseExportQueue({ english, children }: { english: boolean; children: ReactNode }) {
  const tasks = useExportJobs(english, (message, ok) =>
    showOperationNotice({ text: message, error: !ok }, english ? 'Dismiss' : '关闭'))
  return <ExportContext.Provider value={tasks}>{children}</ExportContext.Provider>
}

export function useExportQueue() {
  const tasks = useContext(ExportContext)
  if (!tasks) throw new Error('DatabaseExport needs a DatabaseExportQueue')
  return tasks
}
