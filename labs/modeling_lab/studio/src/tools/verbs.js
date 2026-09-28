// Verbs: interactive operations with one lifecycle (D21) — start -> live preview -> adjust (mouse / typed / wheel)
// -> confirm (click / Enter) or cancel (Esc / RMB-click). After confirm the op panel can re-run with new params
// against the same "before" state and amend the same history step.
import { clone, edgeKey, edgeVerts, faceNormal, faceCenter, dot, sub, add, mul, norm, len } from '../geo/mesh.js';
import { edgeRing, extrudeFaces, insetFaces, loopCut, mergeVerts } from '../geo/ops.js';
import { bevelEdges, bridgeFaces, connectVerts, dissolveFaces, dissolveVerts, duplicateFaces, fillEdges, flipFaces, openEdges, subdivideFaces, triangulateFaces, weldVerts } from '../geo/ops2.js';
import { csel, editObjects, toLocal, toWorld, worldVerts } from '../doc.js';
import { spin } from '../geo/ops3.js';
import { sewBorders } from '../geo/ops4.js';
import { applyUV, DEFAULT_UV } from '../geo/uv.js';

const selSet = s => ({ verts: new Set(s.verts), edges: new Set(s.edges), faces: new Set(s.faces) });
const selArr = s => ({ verts: [...s.verts], edges: [...s.edges], faces: [...s.faces] });

// Apply a per-object op to every edit object that has a relevant selection.
function perObject(before, fn) {
  const next = clone(before);
  let touched = 0;
  for (const o of editObjects(next)) {
    const s = csel(next, o.id);
    const r = fn(o, s);
    if (!r) continue;
    o.mesh = r.mesh;
    next.csel[o.id] = selArr(r.sel);
    touched++;
  }
  return touched ? next : null;
}

export const VERBS = {
  extrude: {
    name: 'Extrude', key: 'E', icon: 'extrude', comp: 'face',
    params: [{ key: 'distance', label: 'Distance', unit: 'm', step: 0.01, def: 0 }],
    reason: st => editObjects(st).some(o => csel(st, o.id).faces.length) ? '' : 'Select faces to extrude',
    drag: 'distance', axis: st => averageNormal(st),
    build: (st, p) => perObject(st, (o, s) => s.faces.length ? extrudeFaces(o.mesh, s.faces, p.distance / Math.max(1e-6, o.scl[2])) : null),
  },
  inset: {
    name: 'Inset', key: 'I', icon: 'inset', comp: 'face',
    params: [{ key: 'amount', label: 'Amount', unit: 'm', step: 0.01, def: 0.1, min: 0.001 }],
    reason: st => editObjects(st).some(o => csel(st, o.id).faces.length) ? '' : 'Select faces to inset',
    drag: 'amount', screen: true,
    build: (st, p) => perObject(st, (o, s) => s.faces.length ? insetFaces(o.mesh, s.faces, p.amount) : null),
  },
  bevel: {
    name: 'Bevel', key: 'Ctrl+B', icon: 'bevel', comp: 'edge',
    params: [
      { key: 'width', label: 'Width', unit: 'm', step: 0.01, def: 0.08, min: 0.001 },
      { key: 'segments', label: 'Segments', step: 1, def: 1, min: 1, max: 12, int: true, wheel: true },
    ],
    reason: st => editObjects(st).some(o => csel(st, o.id).edges.length) ? '' : 'Select edges to bevel',
    drag: 'width', screen: true,
    build: (st, p) => perObject(st, (o, s) => s.edges.length ? guard(bevelEdges(o.mesh, s.edges, p.width, p.segments)) : null),
  },
  loopcut: {
    name: 'Loop Cut', key: 'Ctrl+R', icon: 'loopcut', comp: 'edge', hoverStart: true,
    params: [
      { key: 'cuts', label: 'Cuts', step: 1, def: 1, min: 1, max: 32, int: true, wheel: true },
      { key: 'slide', label: 'Slide', step: 0.01, def: 0, min: -1, max: 1 },
    ],
    reason: st => editObjects(st).length ? '' : 'Enter Edit mode first',
    build: (st, p) => {
      if (!p.target) return null;
      const next = clone(st);
      const o = next.objects.find(x => x.id === p.target.id);
      if (!o) return null;
      const r = loopCut(o.mesh, p.target.key, p.cuts, p.slide);
      if (!r.preview.length) return null;
      o.mesh = r.mesh;
      next.comp = 'edge';
      next.csel[o.id] = selArr(r.sel);
      return next;
    },
  },
  merge: {
    name: 'Merge', key: 'M', icon: 'merge', comp: 'vert', instant: true,
    params: [{ key: 'mode', label: 'At', options: ['center', 'last'], def: 'center' }],
    reason: st => editObjects(st).some(o => csel(st, o.id).verts.length > 1) ? '' : 'Select 2 or more vertices',
    build: (st, p) => perObject(st, (o, s) => s.verts.length > 1 ? mergeVerts(o.mesh, s.verts, p.mode) : null),
  },
};

const count = (st, f) => editObjects(st).reduce((n, o) => n + csel(st, o.id)[f].length, 0);
const need = (st, f, n, msg) => count(st, f) >= n ? '' : msg;

Object.assign(VERBS, {
  subdivide: {
    name: 'Subdivide', key: '', icon: 'subdivide', comp: 'face', instant: true, params: [],
    reason: st => need(st, 'faces', 1, 'Select faces to subdivide'),
    build: st => perObject(st, (o, s) => s.faces.length ? subdivideFaces(o.mesh, s.faces) : null),
  },
  bridge: {
    name: 'Bridge', key: '', icon: 'bridge', comp: 'face', instant: true, params: [],
    reason: st => {
      const objs = editObjects(st).filter(o => csel(st, o.id).faces.length);
      if (count(st, 'faces') !== 2) return 'Select exactly 2 faces';
      if (objs.length !== 1) return 'Both faces must be on the same object (Join first)';
      return '';
    },
    build: st => perObject(st, (o, s) => s.faces.length === 2 ? guard(bridgeFaces(o.mesh, s.faces[0], s.faces[1])) : null),
  },
  fill: {
    name: 'Fill', key: 'F', icon: 'fill', comp: 'edge', instant: true, params: [],
    reason: st => editObjects(st).some(o => openEdges(o.mesh).length) ? '' : 'No open edges to fill',
    build: st => perObject(st, (o, s) => {
      const open = new Set(openEdges(o.mesh));
      const pick = s.edges.filter(k => open.has(k));
      return guard(fillEdges(o.mesh, pick.length >= 3 ? pick : [...open]));
    }),
  },
  flip: {
    name: 'Flip', key: '', icon: 'flip', comp: 'face', instant: true, params: [],
    reason: st => need(st, 'faces', 1, 'Select faces to flip'),
    build: st => perObject(st, (o, s) => s.faces.length ? flipFaces(o.mesh, s.faces) : null),
  },
  connect: {
    name: 'Connect', key: 'J', icon: 'connect', comp: 'vert', instant: true, params: [],
    reason: st => need(st, 'verts', 2, 'Select 2 vertices on one face'),
    build: st => perObject(st, (o, s) => s.verts.length >= 2 ? guard(connectVerts(o.mesh, s.verts[s.verts.length - 2], s.verts[s.verts.length - 1])) : null),
  },
  triangulate: {
    name: 'Triangulate', key: 'Ctrl+T', icon: 'triangulate', comp: 'face', instant: true, params: [],
    reason: st => need(st, 'faces', 1, 'Select faces to triangulate'),
    build: st => perObject(st, (o, s) => s.faces.length ? triangulateFaces(o.mesh, s.faces) : null),
  },
  weld: {
    name: 'Weld', key: '', icon: 'weld', comp: 'vert',
    params: [{ key: 'distance', label: 'Distance', unit: 'm', step: 0.001, def: 0.001, min: 0 }],
    reason: st => editObjects(st).length ? '' : 'Enter Edit mode first',
    drag: 'distance', screen: true,
    build: (st, p) => perObject(st, (o, s) => weldVerts(o.mesh, s.verts.length > 1 ? s.verts : null, p.distance)),
  },
  dupfaces: {
    name: 'Duplicate', key: 'Shift+D', icon: 'duplicate', comp: 'face', instant: true, params: [],
    reason: st => need(st, 'faces', 1, 'Select faces to duplicate'),
    build: st => perObject(st, (o, s) => s.faces.length ? duplicateFaces(o.mesh, s.faces) : null),
  },
});

Object.assign(VERBS, {
  spin: {
    name: 'Spin', key: '', icon: 'spin', comp: 'edge',
    params: [
      { key: 'angle', label: 'Angle', unit: '°', step: 15, def: 360 },
      { key: 'steps', label: 'Steps', step: 1, def: 12, min: 2, max: 128, int: true, wheel: true },
      { key: 'axis', label: 'Axis', options: ['z', 'x', 'y'], def: 'z' },
    ],
    reason: st => editObjects(st).some(o => csel(st, o.id).edges.length) ? '' : 'Select the edges of a profile to spin (2)',
    build: (st, p) => perObject(st, (o, s) => {
      if (!s.edges.length) return null;
      const axisWorld = { x: [1, 0, 0], y: [0, 1, 0], z: [0, 0, 1] }[p.axis];
      const c0 = toLocal(o, o.pos), c1 = toLocal(o, o.pos.map((x, k) => x + axisWorld[k]));
      return guard(spin(o.mesh, s.edges, c0, c1.map((x, k) => x - c0[k]), p.angle, p.steps));
    }),
  },
  sew: {
    name: 'Sew', key: '', icon: 'sew', comp: 'edge', instant: true, params: [],
    reason: st => editObjects(st).length ? '' : 'Enter Edit mode first',
    build: st => perObject(st, (o, s) => guard(sewBorders(o.mesh, s.edges))),
  },
  uvWorld: uvVerb('uvWorld', 'World UV', 'uvworld', { mode: 'world', scale: [1, 1], offset: [0, 0], rot: 0 }),
  uvFit: uvVerb('uvFit', 'Fit UV', 'uvfit', { mode: 'fit', scale: [1, 1], offset: [0, 0], rot: 0 }),
  hotspot: {
    name: 'Hotspot', key: 'Shift+U', icon: 'hotspot', comp: 'face', instant: true, params: [],
    reason: st => editObjects(st).some(o => csel(st, o.id).faces.length) ? '' : 'Select faces first (3)',
    build: st => perObject(st, (o, s) => {
      if (!s.faces.length) return null;
      const mesh = applyUV(o.mesh, s.faces, { mode: 'hotspot' });
      for (const fi of s.faces) mesh.f[fi].m = 'Trim Sheet';
      return { mesh, sel: { verts: new Set(), edges: new Set(), faces: new Set(s.faces) } };
    }),
  },
  uvAlign: uvVerb('uvAlign', 'Align UV', 'uvalign', { mode: 'align' }),
  uvEdit: {
    name: 'UV Transform', key: 'U', icon: 'uvedit', comp: 'face',
    params: [
      { key: 'su', label: 'Scale U', step: 0.05, def: 1, min: 0.01 }, { key: 'sv', label: 'Scale V', step: 0.05, def: 1, min: 0.01 },
      { key: 'ou', label: 'Offset U', step: 0.05, def: 0 }, { key: 'ov', label: 'Offset V', step: 0.05, def: 0 },
      { key: 'rot', label: 'Rotate', unit: '°', step: 15, def: 0 },
    ],
    reason: st => editObjects(st).some(o => csel(st, o.id).faces.length) ? '' : 'Select faces to adjust their texture (3)',
    start(t) {
      // Start from the active face's current settings so the panel shows real values.
      const st = t.before, o = editObjects(st).find(x => csel(st, x.id).faces.length);
      const f = o && o.mesh.f[csel(st, o.id).faces.at(-1)];
      const u = { ...DEFAULT_UV, ...(f?.uv || {}) };
      t.phase = 'adjust';
      t.p = { su: u.scale[0], sv: u.scale[1], ou: u.offset[0], ov: u.offset[1], rot: u.rot };
    },
    build: (st, p) => perObject(st, (o, s) => s.faces.length
      ? { mesh: applyUV(o.mesh, s.faces, { scale: [p.su, p.sv], offset: [p.ou, p.ov], rot: p.rot }), sel: { verts: new Set(), edges: new Set(), faces: new Set(s.faces) } } : null),
  },
});

function uvVerb(id, name, icon, patch) {
  return {
    name, key: '', icon, comp: 'face', instant: true, params: [],
    reason: st => editObjects(st).some(o => csel(st, o.id).faces.length) ? '' : 'Select faces first (3)',
    build: st => perObject(st, (o, s) => s.faces.length
      ? { mesh: applyUV(o.mesh, s.faces, patch), sel: { verts: new Set(), edges: new Set(), faces: new Set(s.faces) } } : null),
  };
}

function guard(r) {
  if (r.error) { guard.last = r.error; return null; }
  return r;
}

export { dissolveFaces, dissolveVerts };

export const lastVerbError = () => { const e = guard.last; guard.last = null; return e; };

export function averageNormal(st) {
  let n = [0, 0, 0];
  for (const o of editObjects(st)) {
    const W = worldVerts(o);
    for (const fi of csel(st, o.id).faces) n = add(n, faceNormal({ v: W }, o.mesh.f[fi]));
  }
  return len(n) > 1e-9 ? norm(n) : [0, 0, 1];
}

// Loop-cut hover target: nearest edge that has a quad ring; returns preview lines in world space.
export function loopCutPreview(app, x, y, cuts, slide) {
  const st = app.state;
  const hit = app.pick.componentOfKind(x, y, 'edge');
  if (!hit) return null;
  const o = st.objects.find(v => v.id === hit.id);
  const ring = edgeRing(o.mesh, hit.key);
  if (!ring.faces.length) return null;
  const r = loopCut(o.mesh, hit.key, cuts, slide);
  if (!r.preview.length) return null;
  const lines = r.preview.map(([a, b]) => [toWorld(o, a), toWorld(o, b)]);
  return { target: { id: o.id, key: hit.key }, lines };
}

void edgeKey; void edgeVerts; void faceCenter; void dot; void sub; void mul; void selSet;
