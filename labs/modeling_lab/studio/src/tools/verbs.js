// Verbs: interactive operations with one lifecycle (D21) — start -> live preview -> adjust (mouse / typed / wheel)
// -> confirm (click / Enter) or cancel (Esc / RMB-click). After confirm the op panel can re-run with new params
// against the same "before" state and amend the same history step.
import { clone, edgeKey, edgeVerts, faceNormal, faceCenter, dot, sub, add, mul, norm, len } from '../geo/mesh.js';
import { bevelEdges, edgeRing, extrudeFaces, insetFaces, loopCut, mergeVerts } from '../geo/ops.js';
import { csel, editObjects, toWorld, worldVerts } from '../doc.js';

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
    build: (st, p) => perObject(st, (o, s) => s.edges.length ? bevelEdges(o.mesh, s.edges, p.width, p.segments) : null),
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
