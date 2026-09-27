// Line-drawn tools (Clip, Knife) and the Sculpt brush. They share the tool lifecycle in controller.js:
// start -> live preview -> adjust -> confirm (click / Enter) or cancel (Esc / right-click).
import * as THREE from 'three';
import { clone, faceNormal } from '../geo/mesh.js';
import { planeCut } from '../geo/ops3.js';
import { dab, neighbours, terrainGrid, vertexNormals } from '../geo/sculpt.js';
import { csel, editObjects, newObject, toLocal, toWorld } from '../doc.js';

// Plane through the camera and a screen line: the plane you "see" as that line.
function screenLinePlane(app, a, b) {
  // rayAt returns a shared raycaster: copy each direction before the next call overwrites it.
  const da = app.pick.rayAt(a.x, a.y).ray.direction.clone();
  const db = app.pick.rayAt(b.x, b.y).ray.direction.clone();
  const eye = app.r.camera.position.clone();
  const n = new THREE.Vector3().crossVectors(da, db).normalize();
  if (n.lengthSq() < 1e-10) return null;
  return { point: eye.toArray(), normal: n.toArray() };
}

function toLocalPlane(o, plane) {
  const p0 = toLocal(o, plane.point);
  const p1 = toLocal(o, plane.point.map((x, k) => x + plane.normal[k]));
  const n = p1.map((x, k) => x - p0[k]);
  const l = Math.hypot(...n) || 1;
  return { p0, n: n.map(x => x / l) };
}

const lineTool = (id, name, icon, key, opts) => ({
  id, name, icon, key, level: opts.level, tip: opts.tip,
  params: opts.params || [],
  hint: phase => phase === 'draw' ? 'Release to set the line' : phase === 'adjust' ? opts.adjustHint : 'Drag a line across the geometry',
  reason: opts.reason,
  start(t) { t.phase = 'ready'; t.p = Object.fromEntries((opts.params || []).map(p => [p.key, p.def])); },
  down(t, e) {
    if (t.phase === 'ready') { t.a = { x: e.clientX, y: e.clientY }; t.b = { ...t.a }; t.phase = 'draw'; return true; }
    if (t.phase === 'adjust') return 'confirm';
  },
  move(t, e) {
    if (t.phase !== 'draw') return;
    t.b = { x: e.clientX, y: e.clientY };
    if (e.shiftKey) { // snap to 15 degree steps on screen
      const dx = t.b.x - t.a.x, dy = t.b.y - t.a.y, ang = Math.round(Math.atan2(dy, dx) / (Math.PI / 12)) * (Math.PI / 12), r = Math.hypot(dx, dy);
      t.b = { x: t.a.x + Math.cos(ang) * r, y: t.a.y + Math.sin(ang) * r };
    }
  },
  up(t) {
    if (t.phase !== 'draw') return;
    if (Math.hypot(t.b.x - t.a.x, t.b.y - t.a.y) < 6) { t.phase = 'ready'; return; }
    t.plane = screenLinePlane(t.app, t.a, t.b);
    t.phase = t.plane ? 'adjust' : 'ready';
    if (opts.instantAfterLine && t.phase === 'adjust') t.autoConfirm = true;
  },
  canConfirm: t => t.phase === 'adjust',
  build: (t, st) => (t.phase === 'adjust' ? opts.build(t, st) : null),
  line: t => (t.a && t.b && t.phase !== 'ready' ? [t.a, t.b] : null),
});

export const Clip = lineTool('clip', 'Clip', 'clip', 'C', {
  tip: 'Slice objects with a line. Keep front, back or both.',
  adjustHint: 'Choose what to keep in the panel · click to apply',
  params: [{ key: 'keep', label: 'Keep', options: ['both', 'front', 'back'], def: 'both' }, { key: 'cap', label: 'Cap', options: ['on', 'off'], def: 'on' }],
  reason: st => st.sel.length ? '' : 'Select the objects to clip',
  build(t, st) {
    const next = clone(st);
    const targets = next.objects.filter(o => next.sel.includes(o.id));
    const made = [];
    for (const o of targets) {
      const { p0, n } = toLocalPlane(o, t.plane);
      if (t.p.keep === 'both') {
        const front = planeCut(o.mesh, p0, n, 'front', t.p.cap === 'on').mesh;
        const back = planeCut(o.mesh, p0, n, 'back', t.p.cap === 'on').mesh;
        if (!front.f.length || !back.f.length) continue;
        o.mesh = front;
        const copy = newObject(next, o.name.replace(/_\d+$/, ''), back, o.pos);
        copy.rot = [...o.rot]; copy.scl = [...o.scl];
        made.push(copy.id);
        if (t.preview) { // while adjusting, pull the halves apart a little so the cut is visible
          const gap = 0.06, nW = t.plane.normal;
          o.pos = o.pos.map((x, k) => x + nW[k] * gap);
          copy.pos = copy.pos.map((x, k) => x - nW[k] * gap);
        }
      } else {
        const r = planeCut(o.mesh, p0, n, t.p.keep, t.p.cap === 'on').mesh;
        if (r.f.length) o.mesh = r;
      }
    }
    next.sel = [...next.sel, ...made];
    return next;
  },
});

export const Knife = lineTool('knife', 'Knife', 'knife', 'K', {
  level: 'edit', tip: 'Cut new edges along a line.',
  adjustHint: 'Click to cut · only selected faces are cut if any',
  reason: st => editObjects(st).length ? '' : 'Enter Edit mode first',
  build(t, st) {
    const next = clone(st);
    for (const o of editObjects(next)) {
      const s = csel(next, o.id);
      const only = s.faces.length ? new Set(s.faces) : null;
      const { p0, n } = toLocalPlane(o, t.plane);
      const r = planeCut(o.mesh, p0, n, 'both', false, only);
      o.mesh = r.mesh;
      next.comp = 'edge';
      next.csel[o.id] = { verts: [], edges: r.cut.map(([a, b]) => (a < b ? `${a}:${b}` : `${b}:${a}`)), faces: [] };
    }
    return next;
  },
});

// ---------- Terrain primitive (drag-created like the other shapes, with a divisions parameter).
export const TerrainTool = {
  id: 'terrain', name: 'Terrain', icon: 'terrain', key: '', level: 'object',
  tip: 'Subdivided ground patch ready to sculpt.',
  params: [
    { key: 'w', label: 'Width', unit: 'm', step: 1, min: 1 }, { key: 'd', label: 'Depth', unit: 'm', step: 1, min: 1 },
    { key: 'div', label: 'Detail', step: 1, def: 32, min: 4, max: 96, int: true, wheel: true },
  ],
  hint: phase => phase === 'base' ? 'Drag the size · wheel for detail · click to finish' : 'Click and drag on the grid',
  start(t) { t.phase = 'ready'; t.p = { w: 0, d: 0, div: 32 }; },
  down(t, e) {
    if (t.phase === 'ready') {
      const g = t.app.pick.ground(e.clientX, e.clientY);
      if (!g) return;
      const step = t.app.state.view.grid, on = t.app.state.view.snap !== e.ctrlKey, sn = v => (on ? Math.round(v / step) * step : v);
      t.origin = [sn(g[0]), sn(g[1]), 0]; t.phase = 'base'; return true;
    }
    if (t.phase === 'size') return 'confirm';
  },
  move(t, e) {
    if (t.phase !== 'base') return;
    const g = t.app.pick.ground(e.clientX, e.clientY);
    if (!g) return;
    if (!('w' in t.typed)) t.p.w = g[0] - t.origin[0];
    if (!('d' in t.typed)) t.p.d = g[1] - t.origin[1];
  },
  up(t) { if (t.phase === 'base') t.phase = Math.abs(t.p.w) > 0.2 && Math.abs(t.p.d) > 0.2 ? 'size' : 'ready'; },
  canConfirm: t => t.phase === 'size' || (t.phase === 'base' && Math.abs(t.p.w) > 0.2),
  build(t, st) {
    if (!t.origin || t.phase === 'ready') return null;
    const w = Math.abs(t.p.w), d = Math.abs(t.p.d);
    if (w < 0.2 || d < 0.2) return null;
    const next = clone(st);
    const o = newObject(next, 'Terrain', terrainGrid(w, d, t.p.div), [t.origin[0] + t.p.w / 2, t.origin[1] + t.p.d / 2, 0]);
    next.sel = [o.id];
    return next;
  },
  dims(t) {
    if (!t.origin || t.phase === 'ready') return [];
    return [{ at: [t.origin[0] + t.p.w / 2, t.origin[1], 0], text: `${Math.abs(t.p.w).toFixed(1)} m` }, { at: [t.origin[0] + t.p.w, t.origin[1] + t.p.d / 2, 0], text: `${Math.abs(t.p.d).toFixed(1)} m` }];
  },
};

// ---------- Sculpt: paint on the selected meshes. Stays active until Esc / Enter so you can keep stroking.
export const BRUSHES = ['raise', 'lower', 'smooth', 'flatten', 'noise'];
export const brushState = { mode: 'raise', inner: 0.8, outer: 2.2, strength: 0.08 };

export const Sculpt = {
  id: 'sculpt', name: 'Sculpt', icon: 'sculpt', key: 'Shift+S', any: true, sticky: true,
  tip: 'Raise, lower, smooth, flatten, noise. Inner / outer radius and strength in the panel.',
  params: [
    { key: 'mode', label: 'Brush', options: BRUSHES, def: 'raise' },
    { key: 'inner', label: 'Inner', unit: 'm', step: 0.1, min: 0 },
    { key: 'outer', label: 'Outer', unit: 'm', step: 0.1, min: 0.1, wheel: true },
    { key: 'strength', label: 'Strength', step: 0.01, min: 0.005 },
  ],
  hint: () => 'Drag to paint · Ctrl inverts · Shift smooths · [ ] radius · wheel = outer radius · Enter to finish',
  reason: st => st.objects.some(o => st.sel.includes(o.id)) ? '' : 'Select the mesh to sculpt (make a Terrain first)',
  start(t) { t.phase = 'adjust'; t.p = { ...brushState }; t.cur = clone(t.before); t.strokes = 0; },
  down(t, e) { t.painting = true; t.lastDab = null; t.strokeId = (t.strokeId || 0) + 1; this.paint(t, e); return true; },
  move(t, e) {
    const hit = t.app.pick.face(e.clientX, e.clientY, t.cur.sel);
    t.brushAt = hit && { point: hit.point, id: hit.id, normal: hit.normal };
    if (t.painting) this.paint(t, e);
  },
  up(t) { t.painting = false; },
  paint(t, e) {
    const hit = t.app.pick.face(e.clientX, e.clientY, t.cur.sel);
    if (!hit) return;
    // Space dabs along the stroke so speed of the mouse does not change the result.
    if (t.lastDab && Math.hypot(...hit.point.map((x, k) => x - t.lastDab[k])) < t.p.outer * 0.18) return;
    t.lastDab = hit.point;
    const mode = e.shiftKey ? 'smooth' : e.ctrlKey && t.p.mode === 'raise' ? 'lower' : e.ctrlKey && t.p.mode === 'lower' ? 'raise' : t.p.mode;
    const o = t.cur.objects.find(x => x.id === hit.id);
    const center = toLocal(o, hit.point);
    const up = toLocal(o, [hit.point[0], hit.point[1], hit.point[2] + 1]).map((x, k) => x - center[k]);
    const s = o.scl, avg = (Math.abs(s[0]) + Math.abs(s[1])) / 2;
    // Topology never changes while sculpting: build adjacency once per object, normals once per stroke.
    t.cache ||= {};
    const cache = t.cache[o.id] ||= { neighbours: neighbours(o.mesh) };
    if (!cache.normals || cache.stroke !== t.strokeId) { cache.normals = vertexNormals(o.mesh); cache.stroke = t.strokeId; }
    const r = dab(o.mesh, center, { mode, inner: t.p.inner / avg, outer: t.p.outer / avg, strength: t.p.strength / Math.abs(s[2] || 1), up }, cache);
    if (r.touched) { o.mesh = { ...o.mesh, v: r.v }; t.strokes++; t.app.sculptUpdate(t.cur, o.id); }
  },
  canConfirm: () => true,
  build: t => (t.strokes ? t.cur : null),
  ring(t) {
    if (!t.brushAt) return null;
    return { center: t.brushAt.point, inner: t.p.inner, outer: t.p.outer };
  },
};

void faceNormal; void toWorld;
