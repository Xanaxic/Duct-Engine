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
// Remembered between sessions. radius = outer ring (m); hardness = inner ring as a fraction of the radius, so the
// brush keeps its shape when you resize it.
export const brushState = { mode: 'raise', radius: 2.2, hardness: 0.35, strength: 0.08 };
export const BRUSH_LIMITS = { radius: [0.2, 40], hardness: [0, 0.95], strength: [0.005, 1] };
const clampBrush = (key, v) => Math.min(BRUSH_LIMITS[key][1], Math.max(BRUSH_LIMITS[key][0], v));
export const BRUSH_LABEL = { radius: 'Radius', hardness: 'Inner', strength: 'Strength' };
// Brush settings survive a reload.
try {
  const saved = JSON.parse(localStorage.getItem('duct.studio.brush') || 'null');
  if (saved) {
    if (BRUSHES.includes(saved.mode)) brushState.mode = saved.mode;
    for (const k of ['radius', 'hardness', 'strength']) if (Number.isFinite(saved[k])) brushState[k] = clampBrush(k, saved[k]);
  }
} catch { /* no storage */ }
export function saveBrush() { try { localStorage.setItem('duct.studio.brush', JSON.stringify(brushState)); } catch { /* ignore */ } }
export function fmtBrush(key, v) {
  return key === 'radius' ? `${v.toFixed(2)} m` : key === 'hardness' ? `${Math.round(v * 100)}%` : v.toFixed(3);
}

// Camera right vector flattened onto the ground: rings live in the XY plane.
function rightH(app) {
  const r = new THREE.Vector3().setFromMatrixColumn(app.r.camera.matrixWorld, 0);
  r.z = 0;
  if (r.lengthSq() < 1e-8) r.set(1, 0, 0);
  return r.normalize().toArray();
}

export const Sculpt = {
  id: 'sculpt', name: 'Sculpt', icon: 'sculpt', key: 'Shift+S', any: true, sticky: true,
  tip: 'Paint the surface: raise, lower, smooth, flatten, noise. F sizes the brush, Ctrl+F the inner ring, Shift+F the strength.',
  // Sliders in the op panel and the right-click menu. Radius and strength are logarithmic (small brushes need
  // fine control), hardness is linear.
  params: [
    { key: 'mode', label: 'Brush', options: BRUSHES, def: 'raise' },
    { key: 'radius', label: 'Radius', min: 0.2, max: 40, slider: 'log', fmt: v => fmtBrush('radius', v) },
    { key: 'hardness', label: 'Inner', min: 0, max: 0.95, slider: 'lin', fmt: v => fmtBrush('hardness', v) },
    { key: 'strength', label: 'Strength', min: 0.005, max: 1, slider: 'log', fmt: v => fmtBrush('strength', v) },
  ],
  hint: () => 'Drag to paint · F radius · Ctrl+F inner ring · Shift+F strength · right-click for the brush menu · Enter to finish',
  reason: st => st.objects.some(o => st.sel.includes(o.id)) ? '' : 'Select the mesh to sculpt (make a Terrain first)',
  start(t) { t.phase = 'adjust'; t.p = { ...brushState }; t.cur = clone(t.before); t.strokes = 0; t.undo = []; t.redo = []; },
  down(t, e) {
    if (t.adjust) { this.endAdjust(t, true); return true; } // a click sets the value being adjusted
    t.painting = true; t.lastDab = null; t.strokeId = (t.strokeId || 0) + 1; t.stroke = new Map();
    this.paint(t, e);
    return true;
  },
  move(t, e) {
    if (t.adjust) { this.adjustMove(t, e); return; }
    if (!t.painting && e.target && e.target !== t.app.r.canvas) { t.brushAt = null; return; } // over a panel
    const hit = t.app.pick.face(e.clientX, e.clientY, t.cur.sel);
    t.brushAt = hit && { point: hit.point, id: hit.id };
    if (t.painting) this.paint(t, e);
  },
  up(t) {
    if (t.painting && t.stroke?.size) { t.undo.push(t.stroke); t.redo = []; }
    t.painting = false; t.stroke = null;
  },
  paint(t, e) {
    const hit = t.app.pick.face(e.clientX, e.clientY, t.cur.sel);
    if (!hit) return;
    const { radius, hardness, strength } = t.p;
    // Space dabs along the stroke so mouse speed does not change the result.
    if (t.lastDab && Math.hypot(...hit.point.map((x, k) => x - t.lastDab[k])) < radius * 0.18) return;
    t.lastDab = hit.point;
    const mode = e.shiftKey ? 'smooth' : e.ctrlKey && t.p.mode === 'raise' ? 'lower' : e.ctrlKey && t.p.mode === 'lower' ? 'raise' : t.p.mode;
    const o = t.cur.objects.find(x => x.id === hit.id);
    if (t.stroke && !t.stroke.has(o.id)) t.stroke.set(o.id, o.mesh.v);
    const center = toLocal(o, hit.point);
    const up = toLocal(o, [hit.point[0], hit.point[1], hit.point[2] + 1]).map((x, k) => x - center[k]);
    const s = o.scl, avg = (Math.abs(s[0]) + Math.abs(s[1])) / 2;
    // Topology never changes while sculpting: adjacency once per object, normals once per stroke.
    t.cache ||= {};
    const cache = t.cache[o.id] ||= { neighbours: neighbours(o.mesh) };
    if (!cache.normals || cache.stroke !== t.strokeId) { cache.normals = vertexNormals(o.mesh); cache.stroke = t.strokeId; }
    const r = dab(o.mesh, center, { mode, inner: radius * hardness / avg, outer: radius / avg, strength: strength / Math.abs(s[2] || 1), up }, cache);
    if (r.touched) { o.mesh = { ...o.mesh, v: r.v }; t.strokes++; t.app.sculptUpdate(t.cur, o.id); }
  },
  // F / Ctrl+F / Shift+F: size the brush directly in the viewport (Blender-style). The ring pins in place with its
  // edge under the cursor, so nothing jumps; moving the mouse drags that edge.
  beginAdjust(t, kind) {
    const app = t.app, m = app.mouse;
    const P = t.brushAt?.point || app.pick.ground(m.x, m.y);
    if (!P) { app.flash('Point at the surface to size the brush'); return; }
    const R = rightH(app);
    const off = kind === 'radius' ? t.p.radius : kind === 'hardness' ? t.p.radius * t.p.hardness : 0;
    const center = P.map((x, k) => x - R[k] * off);
    t.adjust = { kind, center, start: { ...t.p }, x0: m.x };
  },
  adjustMove(t, e) {
    const a = t.adjust;
    if (a.kind === 'strength') { t.p.strength = clampBrush('strength', a.start.strength * Math.exp((e.clientX - a.x0) / 160)); return; }
    const hit = t.app.pick.plane(e.clientX, e.clientY, [0, 0, 1], a.center);
    if (!hit) return;
    const d = Math.hypot(hit[0] - a.center[0], hit[1] - a.center[1]);
    if (a.kind === 'radius') t.p.radius = clampBrush('radius', d);
    else t.p.hardness = clampBrush('hardness', d / t.p.radius);
  },
  endAdjust(t, keep) {
    if (!t.adjust) return;
    if (!keep) Object.assign(t.p, t.adjust.start);
    t.adjust = null;
    Object.assign(brushState, t.p); // brush settings are remembered even if the strokes are discarded
    saveBrush();
  },
  // Stroke-level undo inside the session (the session as a whole is one scene undo step).
  undoStroke(t) { this.swapStroke(t, t.undo, t.redo, 'No stroke to undo'); },
  redoStroke(t) { this.swapStroke(t, t.redo, t.undo, 'No stroke to redo'); },
  swapStroke(t, from, to, empty) {
    const rec = from.pop();
    if (!rec) { t.app.flash(empty); return; }
    const back = new Map();
    for (const [id, v] of rec) {
      const o = t.cur.objects.find(x => x.id === id);
      if (!o) continue;
      back.set(id, o.mesh.v);
      o.mesh = { ...o.mesh, v };
    }
    to.push(back);
    t.cache = {};
  },
  changed(t) { Object.assign(brushState, t.p); saveBrush(); },
  // Right-click while sculpting: the brush menu (under the cursor, so a flick picks a brush or drags a slider).
  menu(t) {
    const app = t.app, set = (k, v) => { t.p[k] = v; Object.assign(brushState, t.p); saveBrush(); app.changedOverlay(); };
    return { title: 'Brush', items: [
      ...BRUSHES.map((b, i) => ({ label: b[0].toUpperCase() + b.slice(1), key: String(i + 1), check: true, on: t.p.mode === b, run: () => set('mode', b) })),
      '-',
      ...this.params.filter(p => p.slider).map(p => ({ slider: p.slider, label: p.label, min: p.min, max: p.max, value: t.p[p.key], fmt: p.fmt, set: v => set(p.key, v) })),
    ] };
  },
  canConfirm: () => true,
  build: t => (t.strokes ? t.cur : null),
  ring(t) {
    const at = t.adjust ? t.adjust.center : t.brushAt?.point;
    if (!at) return null;
    return { center: at, inner: t.p.radius * t.p.hardness, outer: t.p.radius, mode: t.p.mode, hot: t.adjust?.kind || null };
  },
};

void faceNormal; void toWorld;
