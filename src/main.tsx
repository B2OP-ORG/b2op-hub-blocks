import { StrictMode } from 'react'
import { createRoot } from 'react-dom/client'
import './index.css'
import { initI18n } from './i18n'
import { loadEditorSettings } from './settings/storage'

// The UI language is fixed for the page's lifetime (changing it reloads).
// The app is imported only after it is loaded, so code that runs when the
// app's modules load (default names, menus built up front) is translated too.
void initI18n(loadEditorSettings().language)
  .then(() => import('./App.tsx'))
  .then(({ default: App }) => {
    createRoot(document.getElementById('root')!).render(
      <StrictMode>
        <App />
      </StrictMode>,
    )
  })
