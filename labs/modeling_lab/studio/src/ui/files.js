// File commands wired to the UI: Ctrl+S / Ctrl+O / Ctrl+N, drag-drop a scene onto the window, autosave restore.
import { clone } from '../geo/mesh.js';
import { autosaved, clearAutosave, exportFile, installAutosave, loadFile, openScene, saveScene, applyLoaded } from '../io.js';
import { escapeHtml, toast } from './chrome.js';

export function installFiles(app) {
  app.files = {
    save: async (as = false) => { if (await saveScene(app, as)) toast(`<span class="k">Saved</span> ${escapeHtml(app.docName)}.duct.json`); },
    open: () => { if (!app.isDirty() || confirm('Discard unsaved changes?')) openScene(app); },
    newScene: () => {
      if (app.isDirty() && !confirm('Discard unsaved changes?')) return;
      const b = clone(app.state), n = clone(app.state);
      n.objects = []; n.sel = []; n.csel = {}; n.level = 'object'; n.next = 1;
      app.commit(b, n, 'New Scene');
      app.docName = 'Untitled'; app.fileHandle = null; app.markSaved();
    },
    exportObj: () => { exportFile(app); toast('<span class="k">Exported</span> OBJ'); },
  };

  window.addEventListener('keydown', e => {
    const ctrl = e.ctrlKey || e.metaKey;
    if (!ctrl || e.target.matches?.('input, textarea')) return;
    if (e.code === 'KeyS') { e.preventDefault(); app.files.save(e.shiftKey); }
    else if (e.code === 'KeyO') { e.preventDefault(); app.files.open(); }
    else if (e.code === 'KeyN') { e.preventDefault(); app.files.newScene(); }
  }, true);

  // Drop a .duct.json anywhere on the window.
  window.addEventListener('dragover', e => { if ([...e.dataTransfer.items].some(i => i.kind === 'file')) { e.preventDefault(); document.body.classList.add('drop-target'); } });
  window.addEventListener('dragleave', e => { if (!e.relatedTarget) document.body.classList.remove('drop-target'); });
  window.addEventListener('drop', e => {
    document.body.classList.remove('drop-target');
    const f = [...e.dataTransfer.files][0];
    if (!f) return;
    e.preventDefault();
    loadFile(app, f).then(() => toast(`<span class="k">Opened</span> ${escapeHtml(f.name)}`));
  });

  window.addEventListener('beforeunload', e => { if (app.isDirty()) { e.preventDefault(); e.returnValue = ''; } });

  installAutosave(app);
  app.restoreAutosave = () => {
    const data = autosaved();
    if (!data || !data.scene.objects.length) return false;
    applyLoaded(app, data, 'Recovered');
    app.savedJson = ''; // recovered work is unsaved until the user saves it
    return true;
  };
  app.clearAutosave = clearAutosave;
}
