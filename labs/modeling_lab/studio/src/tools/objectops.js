// Object-level one-shot actions (Toolbox "Arrange" group and menus). Each returns the next state or null + reason.
import { bounds, clean, clone, edgeKey } from '../geo/mesh.js';
import { csel, newObject, objectBounds, toLocal, toWorld, worldVerts } from '../doc.js';

const selected = st => st.objects.filter(o => st.sel.includes(o.id));

export const OBJECT_ACTIONS = {
  join: {
    name: 'Join', icon: 'join', key: 'Ctrl+J', tip: 'Merge selected objects into the active one',
    reason: st => selected(st).length < 2 ? 'Select 2 or more objects' : '',
    run(st) {
      const next = clone(st), objs = selected(next), target = objs.find(o => o.id === next.sel[next.sel.length - 1]);
      for (const o of objs) {
        if (o === target) continue;
        const base = target.mesh.v.length;
        for (const p of o.mesh.v) target.mesh.v.push(toLocal(target, toWorld(o, p)));
        for (const f of o.mesh.f) target.mesh.f.push({ ...f, v: f.v.map(i => i + base) });
      }
      target.mesh = clean(target.mesh).mesh;
      next.objects = next.objects.filter(o => o === target || !objs.includes(o));
      next.sel = [target.id];
      return next;
    },
  },
  mirror: {
    name: 'Mirror X', icon: 'mirror', key: '', tip: 'Mirror selected objects across their own X axis',
    reason: st => selected(st).length ? '' : 'Select an object',
    run(st) {
      const next = clone(st);
      for (const o of selected(next)) {
        o.mesh.v = o.mesh.v.map(([x, y, z]) => [-x, y, z]);
        o.mesh.f = o.mesh.f.map(f => ({ ...f, v: [...f.v].reverse() }));
      }
      return next;
    },
  },
  drop: {
    name: 'To Floor', icon: 'align', key: '', tip: 'Drop selected objects so they sit on the grid (z = 0)',
    reason: st => selected(st).length ? '' : 'Select an object',
    run(st) {
      const next = clone(st);
      for (const o of selected(next)) { const b = bounds(worldVerts(o)); o.pos = [o.pos[0], o.pos[1], o.pos[2] - b.lo[2]]; }
      return next;
    },
  },
  apply: {
    name: 'Apply Xform', icon: 'transform', key: 'Ctrl+A', tip: 'Bake rotation and scale into the mesh (resets them to 0 / 1)',
    reason: st => selected(st).length ? '' : 'Select an object',
    run(st) {
      const next = clone(st);
      for (const o of selected(next)) {
        const w = worldVerts(o);
        const flipped = (o.scl[0] * o.scl[1] * o.scl[2]) < 0; // negative scale mirrors: keep faces outward
        o.rot = [0, 0, 0]; o.scl = [1, 1, 1];
        o.mesh.v = w.map(p => [p[0] - o.pos[0], p[1] - o.pos[1], p[2] - o.pos[2]]);
        if (flipped) o.mesh.f = o.mesh.f.map(f => ({ ...f, v: [...f.v].reverse() }));
      }
      return next;
    },
  },
  origin: {
    name: 'Origin', icon: 'pivot', key: '', tip: 'Move the pivot to the bottom-center of the geometry',
    reason: st => selected(st).length ? '' : 'Select an object',
    run(st) {
      const next = clone(st);
      for (const o of selected(next)) {
        const w = worldVerts(o), b = bounds(w), pivot = [b.center[0], b.center[1], b.lo[2]];
        const lp = toLocal(o, pivot);
        // Shift the geometry so the pivot is its local origin, then place the object at the pivot.
        o.mesh.v = o.mesh.v.map(p => [p[0] - lp[0], p[1] - lp[1], p[2] - lp[2]]);
        o.pos = pivot;
      }
      return next;
    },
  },
};

// Edit-level: split the selected faces off into their own object.
export function separateFaces(st) {
  const next = clone(st);
  let made = null;
  for (const o of next.objects.filter(x => next.sel.includes(x.id))) {
    const s = csel(next, o.id);
    if (!s.faces.length) continue;
    const take = new Set(s.faces), map = new Map(), mesh = { v: [], f: [] };
    for (const fi of take) {
      mesh.f.push({ ...o.mesh.f[fi], v: o.mesh.f[fi].v.map(i => { if (!map.has(i)) map.set(i, mesh.v.push(toWorld(o, o.mesh.v[i])) - 1); return map.get(i); }) });
    }
    o.mesh = clean({ v: o.mesh.v, f: o.mesh.f.filter((_, fi) => !take.has(fi)) }).mesh;
    next.csel[o.id] = { verts: [], edges: [], faces: [] };
    const b = bounds(mesh.v), pivot = [b.center[0], b.center[1], b.lo[2]];
    mesh.v = mesh.v.map(p => [p[0] - pivot[0], p[1] - pivot[1], p[2] - pivot[2]]);
    made = newObject(next, `${o.name.replace(/_\d+$/, '')}_part`, clean(mesh).mesh, pivot);
  }
  if (!made) return null;
  next.objects = next.objects.filter(o => o.mesh.f.length);
  next.sel = next.sel.filter(id => next.objects.some(o => o.id === id));
  return next;
}

void edgeKey; void objectBounds;
