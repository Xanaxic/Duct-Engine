// Files: save / open .duct.json, autosave to localStorage, OBJ export, drag-drop import.
// Uses the File System Access API when available (real Save / Save As to disk), download / file input otherwise.
import { clone } from './geo/mesh.js';
import { triangulateFace } from './geo/triangulate.js';
import { toWorld } from './doc.js';

const FORMAT = 'duct-modeling-scene';
const VERSION = 1;
const AUTOSAVE = 'duct.studio.autosave';

export function serialize(app) {
  const st = app.state;
  return JSON.stringify({
    format: FORMAT, version: VERSION, saved: new Date().toISOString(),
    scene: { objects: st.objects, next: st.next },
    view: { grid: st.view.grid, snap: st.view.snap },
    camera: { target: app.rig.target.toArray(), yaw: app.rig.yaw, pitch: app.rig.pitch, dist: app.rig.dist },
  }, null, 1);
}

// Validate and turn a file into state. Throws with a readable message on bad input.
export function parse(text) {
  let data;
  try { data = JSON.parse(text); } catch { throw new Error('Not a valid scene file (JSON parse failed)'); }
  if (data.format !== FORMAT) throw new Error('Not a Duct modeling scene');
  if (!(data.version <= VERSION)) throw new Error(`Scene version ${data.version} is newer than this editor`);
  const objects = data.scene?.objects;
  if (!Array.isArray(objects)) throw new Error('Scene has no objects list');
  for (const o of objects) {
    const ok = typeof o.id === 'string' && Array.isArray(o.mesh?.v) && Array.isArray(o.mesh?.f) &&
      [o.pos, o.rot, o.scl].every(a => Array.isArray(a) && a.length === 3 && a.every(Number.isFinite)) &&
      o.mesh.v.every(p => Array.isArray(p) && p.length === 3 && p.every(Number.isFinite)) &&
      o.mesh.f.every(f => Array.isArray(f.v) && f.v.length >= 3 && f.v.every(i => Number.isInteger(i) && i >= 0 && i < o.mesh.v.length));
    if (!ok) throw new Error(`Object "${o.name || o.id}" is damaged`);
  }
  return data;
}

export function applyLoaded(app, data, name) {
  const before = clone(app.state), next = clone(app.state);
  next.objects = data.scene.objects.map(o => ({ hidden: false, ...o }));
  next.next = Math.max(data.scene.next || 1, ...next.objects.map(o => Number(String(o.id).replace(/\D/g, '')) + 1 || 1));
  next.sel = []; next.csel = {}; next.level = 'object';
  if (data.view) { next.view.grid = data.view.grid ?? next.view.grid; next.view.snap = data.view.snap ?? next.view.snap; }
  app.commit(before, next, 'Open');
  if (data.camera) { app.rig.target.set(...data.camera.target); Object.assign(app.rig, { yaw: data.camera.yaw, pitch: data.camera.pitch, dist: data.camera.dist }); app.rig.apply(); }
  app.docName = name || 'Untitled';
  app.markSaved();
}

export function exportOBJ(app) {
  const lines = ['# Duct modeling studio export', `# ${new Date().toISOString()}`];
  let base = 1;
  for (const o of app.state.objects.filter(x => !x.hidden)) {
    lines.push(`o ${o.name}`);
    const W = o.mesh.v.map(p => toWorld(o, p));
    // Duct is Z-up; OBJ consumers usually expect Y-up.
    for (const p of W) lines.push(`v ${p[0].toFixed(5)} ${p[2].toFixed(5)} ${(-p[1]).toFixed(5)}`);
    let mat = null;
    for (const f of o.mesh.f) {
      if (f.m !== mat) { mat = f.m; lines.push(`usemtl ${mat.replace(/\s+/g, '_')}`); }
      lines.push(`f ${f.v.map(i => i + base).join(' ')}`);
    }
    base += W.length;
  }
  void triangulateFace;
  return lines.join('\n') + '\n';
}

function download(name, text, type) {
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([text], { type }));
  a.download = name;
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 1000);
}

const pickerTypes = [{ description: 'Duct modeling scene', accept: { 'application/json': ['.duct.json', '.json'] } }];

export async function saveScene(app, as = false) {
  const text = serialize(app);
  try {
    if (window.showSaveFilePicker) {
      if (!app.fileHandle || as) app.fileHandle = await window.showSaveFilePicker({ suggestedName: `${app.docName || 'Level'}.duct.json`, types: pickerTypes });
      const w = await app.fileHandle.createWritable();
      await w.write(text); await w.close();
      app.docName = app.fileHandle.name.replace(/\.duct\.json$|\.json$/, '');
    } else download(`${app.docName || 'Level'}.duct.json`, text, 'application/json');
    app.markSaved();
    return true;
  } catch (e) {
    if (e.name !== 'AbortError') app.flash(`Save failed: ${e.message}`);
    return false;
  }
}

export async function openScene(app) {
  try {
    if (window.showOpenFilePicker) {
      const [h] = await window.showOpenFilePicker({ types: pickerTypes });
      const f = await h.getFile();
      applyLoaded(app, parse(await f.text()), f.name.replace(/\.duct\.json$|\.json$/, ''));
      app.fileHandle = h;
      return;
    }
    const input = Object.assign(document.createElement('input'), { type: 'file', accept: '.json' });
    input.onchange = async () => { const f = input.files[0]; if (f) loadFile(app, f); };
    input.click();
  } catch (e) {
    if (e.name !== 'AbortError') app.flash(e.message);
  }
}

export async function loadFile(app, file) {
  try { applyLoaded(app, parse(await file.text()), file.name.replace(/\.duct\.json$|\.json$/, '')); app.fileHandle = null; }
  catch (e) { app.flash(e.message); }
}

export function exportFile(app) { download(`${app.docName || 'Level'}.obj`, exportOBJ(app), 'text/plain'); }

// Autosave every change (debounced) and offer to restore on start.
export function installAutosave(app) {
  let timer = null;
  app.onCommit = () => { clearTimeout(timer); timer = setTimeout(() => { try { localStorage.setItem(AUTOSAVE, serialize(app)); } catch { /* quota */ } }, 600); };
}
export function autosaved() { try { const t = localStorage.getItem(AUTOSAVE); return t ? parse(t) : null; } catch { return null; } }
export function clearAutosave() { try { localStorage.removeItem(AUTOSAVE); } catch { /* ignore */ } }
