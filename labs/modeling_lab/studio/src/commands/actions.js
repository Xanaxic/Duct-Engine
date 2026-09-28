// Actions: the implementation behind commands. Each takes the app (plus optional context) and changes state only
// through app.commit / app.commitSelection. No input handling lives here.
import { allEdges, bounds, clone, faceCenter } from '../geo/mesh.js';
import { deleteComponents, dissolveEdges } from '../geo/ops.js';
import { csel, editObjects, newObject, objectBounds, selectionPoints, toWorld } from '../doc.js';
import { clearEdit, convert, edgeLoop, edgeRingKeys, faceLoop, grow, linked, nearestFaceEdge } from '../tools/select.js';
import { toast } from '../ui/chrome.js';
import { OBJECT_ACTIONS, separateFaces, splitByMaterial, splitLoose } from '../tools/objectops.js';
import { dissolveFaces, dissolveVerts } from '../tools/verbs.js';

const FIELD = { vert: 'verts', edge: 'edges', face: 'faces' };
const selectedObjects = st => st.objects.filter(o => st.sel.includes(o.id));

export function toggleLevel(app) {
  const st = app.state;
  if (app.tools.modal) return;
  const before = clone(st), next = clone(st);
  if (st.level === 'object') {
    if (!selectedObjects(st).length) { app.flash('Select an object, then press Tab to edit it'); return; }
    next.level = 'edit';
  } else next.level = 'object';
  app.hover = null; app.hoverExtra = null;
  app.commit(before, next, next.level === 'edit' ? 'Edit Mode' : 'Object Mode');
}

export function setComp(app, comp) {
  const st = app.state;
  if (st.comp === comp || st.level !== 'edit') return;
  const before = clone(st), next = clone(st);
  for (const o of editObjects(next)) next.csel[o.id] = convert(o.mesh, csel(next, o.id), st.comp, comp);
  next.comp = comp;
  app.hover = null; app.hoverExtra = null;
  app.commitSelection(before, next);
}

export function frame(app) {
  const pts = selectionPoints(app.state);
  if (!pts.length) { frameAll(app); return; }
  app.rig.frame(bounds(pts));
}

export function frameAll(app) {
  const b = objectBounds(app.state.objects.filter(o => !o.hidden));
  app.rig.frame(b || { center: [0, 0, 1], size: [8, 8, 2] });
}

export function isolate(app) {
  const v = app.state.view;
  if (v.isolate) {
    v.isolate = null;
    if (v.savedCam) Object.assign(app.rig, { yaw: v.savedCam.yaw, pitch: v.savedCam.pitch, dist: v.savedCam.dist }), app.rig.target.copy(v.savedCam.target), app.rig.apply();
  } else {
    if (!app.state.sel.length) { app.flash('Select what to isolate'); return; }
    v.isolate = [...app.state.sel];
    v.savedCam = { target: app.rig.target.clone(), yaw: app.rig.yaw, pitch: app.rig.pitch, dist: app.rig.dist };
    frame(app);
  }
  app.changed();
}

export function duplicate(app, thenMove = true) {
  const st = app.state;
  if (!st.sel.length) { app.flash('Nothing selected'); return; }
  const before = clone(st), next = clone(st), ids = [];
  for (const o of selectedObjects(st)) {
    const copy = newObject(next, o.name.replace(/_\d+$/, ''), clone(o.mesh), o.pos);
    copy.rot = [...o.rot]; copy.scl = [...o.scl];
    ids.push(copy.id);
  }
  next.sel = ids;
  app.commit(before, next, 'Duplicate');
  if (thenMove) app.tools.transform.begin('move', app.mouse.x, app.mouse.y);
}

export function deleteObjects(app) {
  const st = app.state;
  if (!st.sel.length) { app.flash('Nothing selected'); return; }
  const before = clone(st), next = clone(st);
  next.objects = next.objects.filter(o => !next.sel.includes(o.id));
  for (const id of next.sel) delete next.csel[id];
  next.sel = [];
  if (next.view?.isolate) next.view.isolate = next.view.isolate.filter(id => next.objects.some(o => o.id === id));
  app.commit(before, next, 'Delete');
  toast(`<span class="k">Deleted</span> ${before.sel.length} object${before.sel.length > 1 ? 's' : ''}`);
}

export function hideSelected(app) {
  const st = app.state;
  if (!st.sel.length) { app.flash('Nothing selected'); return; }
  const before = clone(st), next = clone(st);
  for (const o of selectedObjects(next)) o.hidden = true;
  next.sel = [];
  app.commit(before, next, 'Hide');
}

export function unhideAll(app) {
  const st = app.state, before = clone(st), next = clone(st);
  const hidden = next.objects.filter(o => o.hidden);
  if (!hidden.length) { app.flash('Nothing is hidden'); return; }
  hidden.forEach(o => { o.hidden = false; });
  next.sel = hidden.map(o => o.id);
  app.commit(before, next, 'Unhide');
}

function editSelect(app, update) {
  const before = clone(app.state), next = clone(app.state);
  update(next);
  app.commitSelection(before, next);
}

const allOf = (o, comp) => comp === 'vert' ? o.mesh.v.map((_, i) => i) : comp === 'edge' ? allEdges(o.mesh) : o.mesh.f.map((_, i) => i);

export function selectAll(app) {
  const st = app.state;
  if (st.level === 'object') {
    const before = clone(st), next = clone(st), vis = next.objects.filter(o => !o.hidden).map(o => o.id);
    next.sel = next.sel.length === vis.length ? [] : vis;
    app.commitSelection(before, next);
    return;
  }
  editSelect(app, next => {
    const f = FIELD[next.comp];
    const everything = editObjects(next).every(o => csel(next, o.id)[f].length === allOf(o, next.comp).length);
    for (const o of editObjects(next)) next.csel[o.id] = { verts: [], edges: [], faces: [], ...(everything ? {} : { [f]: allOf(o, next.comp) }) };
  });
}

export function selectNone(app) {
  if (app.state.level === 'object') { const b = clone(app.state), n = clone(app.state); n.sel = []; app.commitSelection(b, n); return; }
  editSelect(app, next => clearEdit(next));
}

export function invert(app) {
  const st = app.state;
  if (st.level === 'object') {
    const b = clone(st), n = clone(st);
    n.sel = n.objects.filter(o => !o.hidden && !st.sel.includes(o.id)).map(o => o.id);
    app.commitSelection(b, n); return;
  }
  editSelect(app, next => {
    const f = FIELD[next.comp];
    for (const o of editObjects(next)) {
      const cur = new Set(csel(next, o.id)[f]);
      next.csel[o.id] = { verts: [], edges: [], faces: [], [f]: allOf(o, next.comp).filter(x => !cur.has(x)) };
    }
  });
}

export function linkedUnderCursor(app, add = false) {
  const h = app.pick.component(app.mouse.x, app.mouse.y);
  if (!h) { app.flash('Hover the part to select, then press L'); return; }
  editSelect(app, next => {
    if (!add) clearEdit(next);
    const o = next.objects.find(x => x.id === h.id), f = FIELD[next.comp], s = csel(next, o.id);
    s[f] = [...new Set([...s[f], ...linked(o.mesh, [h.kind === 'edge' ? h.key : h.index], next.comp)])];
  });
}

export function linkedFromSelection(app) {
  editSelect(app, next => {
    const f = FIELD[next.comp];
    for (const o of editObjects(next)) { const s = csel(next, o.id); if (s[f].length) s[f] = linked(o.mesh, s[f], next.comp); }
  });
}

export function growSel(app, shrink = false) {
  editSelect(app, next => {
    const f = FIELD[next.comp];
    for (const o of editObjects(next)) { const s = csel(next, o.id); if (s[f].length) s[f] = grow(o.mesh, s, next.comp, shrink); }
  });
}

export function loopFromSelection(app, ring = false) {
  editSelect(app, next => {
    for (const o of editObjects(next)) {
      const s = csel(next, o.id);
      if (next.comp === 'edge') {
        const seed = s.edges[s.edges.length - 1];
        if (seed) s.edges = [...new Set([...s.edges, ...(ring ? edgeRingKeys(o.mesh, seed) : edgeLoop(o.mesh, seed))])];
      }
      if (next.comp === 'face' && s.faces.length) {
        const fi = s.faces[s.faces.length - 1];
        const edge = o.mesh.f[fi] && nearestFaceEdge(o, fi, toWorld(o, faceCenter(o.mesh, o.mesh.f[fi])), toWorld);
        if (edge) s.faces = [...new Set([...s.faces, ...faceLoop(o.mesh, edge)])];
      }
    }
  });
}

export function runObjectAction(app, id) {
  const act = OBJECT_ACTIONS[id], st = app.state;
  const why = st.level !== 'object' ? 'Works in Object mode (Tab)' : act.reason(st);
  if (why) { app.flash(why); return; }
  const next = act.run(st);
  if (!next) { app.flash(act.none || `${act.name}: nothing to do`); return; }
  app.commit(clone(st), next, act.name);
  toast(`<span class="k">${act.name}</span>${act.done ? ` ${act.done(st, next)}` : ''}`);
}

export function separate(app, mode = 'selection') {
  const st = app.state;
  const fn = { selection: separateFaces, loose: splitLoose, material: splitByMaterial }[mode];
  const next = fn(st);
  if (!next) { app.flash(mode === 'selection' ? 'Select faces to separate' : 'Nothing to split'); return; }
  const made = next.objects.length - st.objects.length;
  app.commit(clone(st), next, 'Separate');
  toast(`<span class="k">Separated</span> into ${made + 1} objects`);
}

export function dupFacesThenMove(app) {
  if (!app.tools.start('dupfaces')) return;
  if (app.mouse.inView) app.tools.transform.begin('move', app.mouse.x, app.mouse.y);
}

// Delete / dissolve components with the choice made explicitly (menu items call this).
export function deleteComponentsAs(app, act) {
  const before = clone(app.state), next = clone(app.state);
  for (const o of editObjects(next)) {
    const s = csel(next, o.id);
    const target = ['dissolve', 'dissolveF', 'dissolveV'].includes(act) ? next.comp : act;
    const conv = convert(o.mesh, s, next.comp, target);
    const use = { verts: new Set(conv.verts), edges: new Set(conv.edges), faces: new Set(conv.faces) };
    const r = act === 'dissolve' ? dissolveEdges(o.mesh, [...convert(o.mesh, s, next.comp, 'edge').edges])
      : act === 'dissolveF' ? dissolveFaces(o.mesh, s.faces)
      : act === 'dissolveV' ? dissolveVerts(o.mesh, s.verts)
      : deleteComponents(o.mesh, use, act);
    o.mesh = r.mesh;
    next.csel[o.id] = { verts: [], edges: [], faces: [] };
  }
  next.objects = next.objects.filter(o => o.mesh.f.length);
  next.sel = next.sel.filter(id => next.objects.some(o => o.id === id));
  if (!next.sel.length) next.level = 'object';
  app.commit(before, next, act.startsWith('dissolve') ? 'Dissolve' : 'Delete');
}

export function hasComponentSelection(st) {
  return editObjects(st).some(o => { const s = csel(st, o.id); return s.verts.length || s.edges.length || s.faces.length; });
}

// Menu item lists shared by the X menu, the right-click menu and the main menu.
export function deleteItems(app) {
  const st = app.state;
  const items = [
    { label: 'Vertices', icon: 'vertex', act: 'vert' },
    { label: 'Edges', icon: 'edge', act: 'edge' },
    { label: 'Faces', icon: 'face', act: 'face' },
    '-',
    { label: 'Dissolve Edges', icon: 'dissolve', act: 'dissolve', disabled: st.comp === 'vert' },
    { label: 'Dissolve Faces', icon: 'dissolve', act: 'dissolveF', disabled: st.comp !== 'face' },
    { label: 'Dissolve Vertices', icon: 'dissolve', act: 'dissolveV', disabled: st.comp !== 'vert' },
  ];
  const first = items.splice({ vert: 0, edge: 1, face: 2 }[st.comp], 1)[0];
  items.unshift(first); // the current mode first: one click confirms the obvious choice
  let n = 0;
  for (const it of items) if (it !== '-') { it.key = String(++n); it.run = () => deleteComponentsAs(app, it.act); }
  return items;
}

export function mergeItems(app) {
  const run = mode => { app.tools.start('merge'); if (app.tools.t) { app.tools.t.p.mode = mode; app.tools.confirm(); } };
  return [
    { label: 'At Center', icon: 'merge', key: '1', run: () => run('center') },
    { label: 'At Last Selected', icon: 'vertex', key: '2', run: () => run('last') },
  ];
}

export function separateItems(app) {
  return [
    { label: 'Selection', icon: 'separate', key: '1', run: () => separate(app, 'selection') },
    { label: 'By Loose Parts', icon: 'split', key: '2', run: () => separate(app, 'loose') },
    { label: 'By Material', icon: 'materials', key: '3', run: () => separate(app, 'material') },
  ];
}

export function hotspotObjects(app) {
  const st = app.state, before = clone(st), next = clone(st);
  let faces = 0;
  for (const o of next.objects.filter(x => next.sel.includes(x.id))) {
    for (const f of o.mesh.f) { f.m = 'Trim Sheet'; f.uv = { mode: 'hotspot', scale: [1, 1], offset: [0, 0], rot: 0 }; faces++; }
  }
  app.commit(before, next, 'Hotspot');
  toast(`<span class="k">Hotspot</span> ${faces} faces matched to the trim sheet`);
}
