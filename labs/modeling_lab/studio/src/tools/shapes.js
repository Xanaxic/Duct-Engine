// Box-drawn primitives: one shared interaction for every shape (Hammer's block tool).
// Click-drag the footprint on the grid, release, raise the height, click. Type numbers, Tab between fields,
// wheel changes the shape's detail (segments / steps). After confirming, the op panel re-builds with new params.
import { clone } from '../geo/mesh.js';
import * as P from '../geo/prims.js';
import { newObject } from '../doc.js';

const snapTo = (v, step, on) => on ? Math.round(v / step) * step : v;

const SHAPES = {
  block: { name: 'Block', key: 'B', icon: 'block', flatOk: true, build: p => p.h > 1e-6 ? P.box(p.w, p.d, p.h) : P.plane(p.w, p.d) },
  wedge: { name: 'Ramp', key: '', icon: 'wedge', build: p => P.wedge(p.w, p.d, p.h), tip: 'Ramp rising toward the far side of the drag' },
  stairs: { name: 'Stairs', key: '', icon: 'stairs', detail: { key: 'n', label: 'Steps', def: 8, min: 2, max: 64 },
    build: p => P.stairs(p.w, p.d, p.h, p.n), tip: 'Solid staircase. Wheel for step count. Default rise ≈ 20 cm' },
  arch: { name: 'Arch', key: '', icon: 'arch', detail: { key: 'n', label: 'Segments', def: 12, min: 3, max: 48 },
    extra: { key: 'th', label: 'Frame', def: 0.4, min: 0.05, step: 0.04 },
    build: p => P.arch(p.w, p.d, p.h, p.th, p.n), tip: 'Wall with a round opening. Wheel for smoothness' },
  cylinder: { name: 'Cylinder', key: '', icon: 'cylinder', round: true, detail: { key: 'n', label: 'Segments', def: 16, min: 3, max: 96 },
    build: p => P.cylinder(Math.min(p.w, p.d) / 2, p.h, p.n), tip: 'Pillar or column. Wheel for smoothness' },
  pipe: { name: 'Pipe', key: '', icon: 'pipe', round: true, detail: { key: 'n', label: 'Segments', def: 16, min: 3, max: 96 },
    extra: { key: 'th', label: 'Wall', def: 0.08, min: 0.01, step: 0.02 },
    build: p => P.pipe(Math.min(p.w, p.d) / 2, p.h, p.th, p.n), tip: 'Hollow tube' },
  sphere: { name: 'Sphere', key: '', icon: 'sphere', round: true, noHeight: true, detail: { key: 'n', label: 'Segments', def: 16, min: 4, max: 64 },
    build: p => P.sphere(Math.min(p.w, p.d) / 2, p.n), tip: 'UV sphere, sits on the grid' },
};

function makeTool(id, spec) {
  const params = [
    { key: 'w', label: 'Width', unit: 'm', step: 0.16, min: 0.02 },
    { key: 'd', label: 'Depth', unit: 'm', step: 0.16, min: 0.02 },
  ];
  if (!spec.noHeight) params.push({ key: 'h', label: 'Height', unit: 'm', step: 0.16, min: spec.flatOk ? 0 : 0.02 });
  if (spec.detail) params.push({ ...spec.detail, step: 1, int: true, wheel: true });
  if (spec.extra) params.push({ ...spec.extra, unit: 'm' });
  return {
    id, name: spec.name, key: spec.key, icon: spec.icon, level: 'object', params, tip: spec.tip,
    hint: phase => phase === 'base' ? `Drag the ${spec.round ? 'size' : 'footprint'} · type to be exact`
      : phase === 'height' ? 'Move up for height · click to finish' : 'Click and drag on the grid',
    start(t) {
      t.phase = 'ready';
      t.p = { w: 0, d: 0, h: 0 };
      if (spec.detail) t.p[spec.detail.key] = spec.detail.def;
      if (spec.extra) t.p[spec.extra.key] = spec.extra.def;
    },
    down(t, e) {
      if (t.phase === 'ready') {
        const g = t.app.pick.ground(e.clientX, e.clientY);
        if (!g) return;
        const step = t.app.state.view.grid, on = t.app.state.view.snap !== e.ctrlKey;
        t.origin = [snapTo(g[0], step, on), snapTo(g[1], step, on), 0];
        t.phase = 'base'; t.field = 0;
        return true;
      }
      if (t.phase === 'height') return 'confirm';
    },
    move(t, e) {
      const step = t.app.state.view.grid, on = t.app.state.view.snap !== e.ctrlKey;
      const g = t.app.pick.ground(e.clientX, e.clientY);
      if (t.phase === 'ready') { t.cursor = g && [snapTo(g[0], step, on), snapTo(g[1], step, on), 0]; return; }
      if (t.phase === 'base' && g) {
        let w = snapTo(g[0], step, on) - t.origin[0], d = snapTo(g[1], step, on) - t.origin[1];
        if (spec.round || e.shiftKey) { const s = Math.max(Math.abs(w), Math.abs(d)); w = Math.sign(w || 1) * s; d = Math.sign(d || 1) * s; }
        if (!('w' in t.typed)) t.p.w = w;
        if (!('d' in t.typed)) t.p.d = d;
      }
      if (t.phase === 'height' && !spec.noHeight) {
        const base = [t.origin[0] + t.p.w / 2, t.origin[1] + t.p.d / 2, 0];
        const k = t.app.pick.lineParam(e.clientX, e.clientY, base, [0, 0, 1]);
        if (k !== null && !('h' in t.typed)) t.p.h = Math.max(0, snapTo(k, step, on));
      }
    },
    up(t) {
      if (t.phase !== 'base') return;
      if (Math.abs(t.p.w) < 1e-6 || Math.abs(t.p.d) < 1e-6) { t.phase = 'ready'; return; }
      if (spec.noHeight) { t.phase = 'height'; return; }
      t.phase = 'height'; t.field = 2;
      if (id === 'stairs' && !('h' in t.typed)) t.p.h = Math.max(0.2, Math.abs(t.p.d) * 0.6);
    },
    canConfirm: t => t.phase === 'height' || (t.phase === 'base' && Math.abs(t.p.w) > 1e-6 && Math.abs(t.p.d) > 1e-6),
    build(t, st) {
      if (!t.origin || t.phase === 'ready') return null;
      const p = { ...t.p, w: Math.abs(t.p.w), d: Math.abs(t.p.d), h: Math.abs(t.p.h ?? 0) };
      if (p.w < 1e-6 || p.d < 1e-6) return null;
      if (!spec.flatOk && !spec.noHeight && p.h < 0.02) p.h = t.phase === 'height' ? 0.02 : Math.max(0.02, Math.min(p.w, p.d));
      const center = [t.origin[0] + t.p.w / 2, t.origin[1] + t.p.d / 2, 0];
      const next = clone(st);
      const mesh = spec.build(p);
      const o = newObject(next, p.h < 1e-6 && spec.flatOk ? 'Plane' : spec.name, mesh, center);
      // Faces point the way the user dragged: flip the ramp / stairs when the drag went toward -Y.
      if ((id === 'wedge' || id === 'stairs') && t.p.d < 0) o.rot = [0, 0, 180];
      next.sel = [o.id];
      return next;
    },
    guides(t) {
      if (t.phase === 'ready' && t.cursor) {
        const c = t.cursor, s = 0.3;
        return { lines: [[[c[0] - s, c[1], 0], [c[0] + s, c[1], 0]], [[c[0], c[1] - s, 0], [c[0], c[1] + s, 0]]], dots: [c] };
      }
      return null;
    },
    dims(t) {
      if (!t.origin || t.phase === 'ready') return [];
      const [x, y] = t.origin, { w, d } = t.p;
      const out = [
        { at: [x + w / 2, y, 0], text: Math.abs(w).toFixed(2), hot: t.field === 0 },
        { at: [x + w, y + d / 2, 0], text: Math.abs(d).toFixed(2), hot: t.field === 1 },
      ];
      if (t.phase === 'height' && !spec.noHeight) out.push({ at: [x + w, y + d, (t.p.h || 0) / 2], text: Math.abs(t.p.h || 0).toFixed(2), hot: t.field === 2 });
      return out;
    },
  };
}

export const SHAPE_TOOLS = Object.fromEntries(Object.entries(SHAPES).map(([id, spec]) => [id, makeTool(id, spec)]));
