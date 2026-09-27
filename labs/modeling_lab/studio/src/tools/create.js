// Object-level creation and shaping verbs (the Hammer half): Block, Cylinder, Hollow, Opening.
import { boxMesh, clone, cylinderMesh, planeMesh, faceNormal, dot } from '../geo/mesh.js';
import { hollow, hollowLimit, isBox, openWall, wallFrame } from '../geo/level.js';
import { newObject, toLocal, toWorld, worldVerts } from '../doc.js';

const snapTo = (v, step, on) => on ? Math.round(v / step) * step : v;

// Block: click-drag the base on the ground, release, move up for height, click. Numbers: W Tab D Tab H.
export const Block = {
  id: 'block', name: 'Block', key: 'B', icon: 'block', level: 'object',
  params: [
    { key: 'w', label: 'Width', unit: 'm', step: 0.16, def: 0, min: 0.01 },
    { key: 'd', label: 'Depth', unit: 'm', step: 0.16, def: 0, min: 0.01 },
    { key: 'h', label: 'Height', unit: 'm', step: 0.16, def: 0, min: 0 },
  ],
  hint: phase => phase === 'base' ? 'Drag the base on the grid' : phase === 'height' ? 'Move up for height · click to finish' : 'Click and drag on the grid',
  start(t) { t.phase = 'ready'; t.p = { w: 0, d: 0, h: 0, x: 0, y: 0, z: 0 }; },
  down(t, e) {
    if (t.phase === 'ready') {
      const g = t.app.pick.ground(e.clientX, e.clientY);
      if (!g) return;
      const step = t.app.state.view.grid, on = t.app.state.view.snap !== e.ctrlKey;
      t.origin = [snapTo(g[0], step, on), snapTo(g[1], step, on), 0];
      t.phase = 'base';
      t.field = 0;
      return true;
    }
    if (t.phase === 'height') return 'confirm';
  },
  move(t, e) {
    const step = t.app.state.view.grid, on = t.app.state.view.snap !== e.ctrlKey;
    if (t.phase === 'ready') {
      const g = t.app.pick.ground(e.clientX, e.clientY);
      t.cursor = g && [snapTo(g[0], step, on), snapTo(g[1], step, on), 0];
    }
    if (t.phase === 'base') {
      const g = t.app.pick.ground(e.clientX, e.clientY);
      if (!g) return;
      if (!('w' in t.typed)) t.p.w = snapTo(g[0], step, on) - t.origin[0];
      if (!('d' in t.typed)) t.p.d = snapTo(g[1], step, on) - t.origin[1];
    }
    if (t.phase === 'height') {
      const base = [t.origin[0] + t.p.w / 2, t.origin[1] + t.p.d / 2, 0];
      const k = t.app.pick.lineParam(e.clientX, e.clientY, base, [0, 0, 1]);
      if (k !== null && !('h' in t.typed)) t.p.h = Math.max(0, snapTo(k, step, on));
    }
  },
  up(t) {
    if (t.phase === 'base') {
      if (Math.abs(t.p.w) < 1e-6 || Math.abs(t.p.d) < 1e-6) { t.phase = 'ready'; return; }
      t.phase = 'height'; t.field = 2;
    }
  },
  canConfirm: t => t.phase === 'height' || (t.phase === 'base' && Math.abs(t.p.w) > 1e-6 && Math.abs(t.p.d) > 1e-6),
  build(t, st) {
    if (t.phase === 'ready' || !t.origin) return null;
    const next = clone(st);
    const w = Math.abs(t.p.w), d = Math.abs(t.p.d), h = Math.abs(t.p.h);
    if (w < 1e-6 || d < 1e-6) return null;
    const lo = [Math.min(t.origin[0], t.origin[0] + t.p.w), Math.min(t.origin[1], t.origin[1] + t.p.d), 0];
    const center = [lo[0] + w / 2, lo[1] + d / 2, 0];
    const mesh = h > 1e-6 ? boxMesh([-w / 2, -d / 2, 0], [w, d, h]) : planeMesh([-w / 2, -d / 2, 0], [w, d]);
    const o = newObject(next, h > 1e-6 ? 'Block' : 'Plane', mesh, center);
    next.sel = [o.id];
    return next;
  },
  guides(t) {
    if (t.phase === 'ready' && t.cursor) {
      const c = t.cursor, s = 0.25;
      return { lines: [[[c[0] - s, c[1], 0], [c[0] + s, c[1], 0]], [[c[0], c[1] - s, 0], [c[0], c[1] + s, 0]]], dots: [c] };
    }
    return null;
  },
  dims(t) {
    if (!t.origin || t.phase === 'ready') return [];
    const [x, y] = t.origin, { w, d, h } = t.p;
    const out = [
      { at: [x + w / 2, y, 0], text: `${Math.abs(w).toFixed(2)}` , hot: t.field === 0 },
      { at: [x + w, y + d / 2, 0], text: `${Math.abs(d).toFixed(2)}`, hot: t.field === 1 },
    ];
    if (t.phase === 'height') out.push({ at: [x + w, y + d, h / 2], text: `${Math.abs(h).toFixed(2)}`, hot: t.field === 2 });
    return out;
  },
};

export const Cylinder = {
  id: 'cylinder', name: 'Cylinder', key: '', icon: 'cylinder', level: 'object',
  params: [
    { key: 'r', label: 'Radius', unit: 'm', step: 0.08, def: 0, min: 0.02 },
    { key: 'h', label: 'Height', unit: 'm', step: 0.16, def: 0, min: 0 },
    { key: 'seg', label: 'Segments', step: 1, def: 16, min: 3, max: 64, int: true, wheel: true },
  ],
  hint: phase => phase === 'base' ? 'Drag the radius' : phase === 'height' ? 'Move up for height · wheel for segments' : 'Click and drag on the grid',
  start(t) { t.phase = 'ready'; t.p = { r: 0, h: 0, seg: 16 }; },
  down(t, e) {
    if (t.phase === 'ready') {
      const g = t.app.pick.ground(e.clientX, e.clientY); if (!g) return;
      const step = t.app.state.view.grid, on = t.app.state.view.snap !== e.ctrlKey;
      t.origin = [snapTo(g[0], step, on), snapTo(g[1], step, on), 0]; t.phase = 'base'; t.field = 0; return true;
    }
    if (t.phase === 'height') return 'confirm';
  },
  move(t, e) {
    const step = t.app.state.view.grid, on = t.app.state.view.snap !== e.ctrlKey;
    if (t.phase === 'base') {
      const g = t.app.pick.ground(e.clientX, e.clientY); if (!g) return;
      if (!('r' in t.typed)) t.p.r = snapTo(Math.hypot(g[0] - t.origin[0], g[1] - t.origin[1]), step / 2, on);
    }
    if (t.phase === 'height') {
      const k = t.app.pick.lineParam(e.clientX, e.clientY, t.origin, [0, 0, 1]);
      if (k !== null && !('h' in t.typed)) t.p.h = Math.max(0, snapTo(k, step, on));
    }
  },
  up(t) { if (t.phase === 'base' && t.p.r > 1e-3) { t.phase = 'height'; t.field = 1; } else if (t.phase === 'base') t.phase = 'ready'; },
  canConfirm: t => t.phase === 'height',
  build(t, st) {
    if (!t.origin || t.p.r < 1e-3) return null;
    const next = clone(st);
    const h = Math.max(0.01, t.p.h || 0.01);
    const o = newObject(next, 'Cylinder', cylinderMesh([0, 0, 0], t.p.r, h, t.p.seg), t.origin);
    next.sel = [o.id];
    return next;
  },
  dims(t) {
    if (!t.origin || t.phase === 'ready') return [];
    return [{ at: [t.origin[0] + t.p.r, t.origin[1], 0], text: `r ${t.p.r.toFixed(2)}`, hot: t.field === 0 },
      ...(t.phase === 'height' ? [{ at: [t.origin[0], t.origin[1], t.p.h / 2], text: `${t.p.h.toFixed(2)}`, hot: t.field === 1 }] : [])];
  },
};

// Hollow: the room maker. Thickness follows the mouse distance from the wall; type for exact.
export const Hollow = {
  id: 'hollow', name: 'Hollow', key: 'H', icon: 'hollow', level: 'object',
  params: [{ key: 't', label: 'Wall', unit: 'm', step: 0.04, def: 0.16, min: 0.01 }],
  hint: () => 'Move to set wall thickness · click to finish',
  reason: st => {
    const objs = st.objects.filter(o => st.sel.includes(o.id));
    if (!objs.length) return 'Select a block to hollow';
    const bad = objs.find(o => !isBox(o.mesh));
    return bad ? `${bad.name} is not a solid block` : '';
  },
  start(t) { t.phase = 'adjust'; t.p = { t: 0.16 }; t.anchor = null; },
  move(t, e) {
    if ('t' in t.typed) return;
    if (!t.anchor) { t.anchor = { x: e.clientX, t: t.p.t }; return; }
    const step = 0.04, on = t.app.state.view.snap !== e.ctrlKey;
    t.p.t = Math.max(0.02, snapTo(t.anchor.t + (e.clientX - t.anchor.x) * 0.006, step, on));
  },
  down: () => 'confirm',
  canConfirm: () => true,
  build(t, st) {
    const next = clone(st);
    let limit = Infinity;
    for (const o of next.objects.filter(o => next.sel.includes(o.id))) limit = Math.min(limit, hollowLimit(o.mesh));
    t.p.t = Math.min(t.p.t, limit);
    for (const o of next.objects.filter(o => next.sel.includes(o.id))) o.mesh = hollow(o.mesh, t.p.t).mesh;
    return next;
  },
  xray: true,
};

// Opening: hover a wall, drag a rectangle; bottom within 32 cm of the floor snaps to a door.
export const Opening = {
  id: 'opening', name: 'Opening', key: 'O', icon: 'opening', level: 'object',
  params: [
    { key: 'w', label: 'Width', unit: 'm', step: 0.08, def: 1, min: 0.16 },
    { key: 'h', label: 'Height', unit: 'm', step: 0.08, def: 2.1, min: 0.16 },
    { key: 'sill', label: 'Sill', unit: 'm', step: 0.08, def: 0, min: 0 },
  ],
  hint: phase => phase === 'draw' ? 'Drag the opening · near the floor becomes a door' : phase === 'adjust' ? 'Click to cut · Esc cancel' : 'Hover a wall, then drag',
  reason: st => st.objects.length ? '' : 'Create a room first',
  start(t) { t.phase = 'hover'; t.p = { w: 1, h: 2.1, sill: 0, u: 0 }; },
  wallAt(t, x, y) {
    const hit = t.app.pick.face(x, y);
    if (!hit) return null;
    const o = t.before.objects.find(v => v.id === hit.id);
    const fr = wallFrame(o.mesh, hit.fi);
    return { o, fi: hit.fi, fr, hit };
  },
  move(t, e) {
    if (t.phase === 'hover') {
      const w = this.wallAt(t, e.clientX, e.clientY);
      t.app.hover = w ? { kind: 'wall', id: w.o.id, index: w.fi, invalid: !w.fr } : null;
      t.app.hint = w && !w.fr ? 'Not a wall: needs a vertical face with a back side' : null;
      return;
    }
    if (t.phase === 'draw') {
      const { o, fr } = t.wall;
      const local = [...Array(3)].map(() => 0);
      void local;
      const n = toWorldDir(o, fr.n);
      const origin = toWorld(o, [fr.n[0] * fr.plane, fr.n[1] * fr.plane, 0]);
      const p = t.app.pick.plane(e.clientX, e.clientY, n, origin);
      if (!p) return;
      const lp = toLocal(o, p);
      const u = dot(lp, fr.u), z = lp[2];
      const step = t.app.state.view.grid, on = t.app.state.view.snap !== e.ctrlKey;
      const u0 = snapTo(Math.min(t.start.u, u), step, on), u1 = snapTo(Math.max(t.start.u, u), step, on);
      let z0 = snapTo(Math.min(t.start.z, z), step, on);
      const z1 = snapTo(Math.max(t.start.z, z), step, on);
      if (!e.ctrlKey && z0 - fr.zRange[0] <= 0.32) z0 = fr.zRange[0];
      t.p = { w: Math.max(0, u1 - u0), h: Math.max(0, z1 - z0), sill: z0 - fr.zRange[0], u: u0 - fr.uRange[0] };
    }
  },
  down(t, e) {
    if (t.phase === 'hover') {
      const w = this.wallAt(t, e.clientX, e.clientY);
      if (!w || !w.fr) { t.app.flash('Opening needs a wall with thickness — hollow a block first'); return true; }
      const n = toWorldDir(w.o, w.fr.n);
      const origin = toWorld(w.o, [w.fr.n[0] * w.fr.plane, w.fr.n[1] * w.fr.plane, 0]);
      const p = t.app.pick.plane(e.clientX, e.clientY, n, origin);
      const lp = toLocal(w.o, p);
      t.wall = w; t.start = { u: dot(lp, w.fr.u), z: lp[2] };
      t.phase = 'draw';
      t.app.hover = null;
      return true;
    }
    if (t.phase === 'adjust') return 'confirm';
  },
  up(t) { if (t.phase === 'draw') t.phase = t.p.w >= 0.16 && t.p.h >= 0.16 ? 'adjust' : 'hover'; },
  canConfirm: t => t.phase === 'adjust',
  build(t, st) {
    if (!t.wall || t.phase === 'hover') return null;
    const next = clone(st);
    const o = next.objects.find(v => v.id === t.wall.o.id);
    const fr = t.wall.fr;
    const u0 = fr.uRange[0] + t.p.u, z0 = fr.zRange[0] + t.p.sill;
    const r = openWall(o.mesh, t.wall.fi, { u0, u1: u0 + t.p.w, z0, z1: z0 + t.p.h });
    if (!r) return null;
    o.mesh = r.mesh;
    t.door = r.door;
    return next;
  },
  label: t => t.phase === 'hover' ? '' : `${t.p.sill < 1e-6 ? 'Door' : 'Window'} ${t.p.w.toFixed(2)} × ${t.p.h.toFixed(2)}`,
};

function toWorldDir(o, d) {
  const a = toWorld(o, [0, 0, 0]), b = toWorld(o, d);
  const v = [b[0] - a[0], b[1] - a[1], b[2] - a[2]];
  const l = Math.hypot(...v) || 1;
  return v.map(x => x / l);
}

void faceNormal; void worldVerts;
