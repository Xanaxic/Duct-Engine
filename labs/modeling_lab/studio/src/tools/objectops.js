// Object-level actions: join / split, mirror, drop to floor, apply transform, origin.
// Each action: { name, icon, key, tip, reason(st) -> '' | why, run(st, opts) -> next | null }.
import { bounds, clean, clone } from '../geo/mesh.js';
import { looseParts } from '../geo/ops3.js';
import { csel, newObject, toLocal, toWorld, worldVerts } from '../doc.js';

const selected = st => st.objects.filter(o => st.sel.includes(o.id));
const need = (st, n = 1, msg = 'Select an object') => selected(st).length >= n ? '' : msg;

// Give a local mesh a new pivot: shift vertices so `pivotWorld` becomes the object origin.
export function setPivot(o, pivotWorld) {
  const lp = toLocal(o, pivotWorld);
  o.mesh.v = o.mesh.v.map(p => [p[0] - lp[0], p[1] - lp[1], p[2] - lp[2]]);
  o.pos = [...pivotWorld];
}

// Pivot presets as world points for an object.
export function pivotPoint(o, where) {
  const b = bounds(worldVerts(o));
  if (where === 'bottom') return [b.center[0], b.center[1], b.lo[2]];
  if (where === 'center') return b.center;
  if (where === 'world') return [0, 0, 0];
  return o.pos;
}

// A mesh + world transform -> new object positioned at its own bottom-center.
function objectFromWorldMesh(next, name, worldMesh) {
  const b = bounds(worldMesh.v), pivot = [b.center[0], b.center[1], b.lo[2]];
  const mesh = clean({ v: worldMesh.v.map(p => [p[0] - pivot[0], p[1] - pivot[1], p[2] - pivot[2]]), f: worldMesh.f }).mesh;
  return newObject(next, name, mesh, pivot);
}

export const OBJECT_ACTIONS = {
  join: {
    name: 'Join', icon: 'join', key: 'Ctrl+J', tip: 'Merge the selected objects into the active one (undo with Split)',
    reason: st => need(st, 2, 'Select 2 or more objects'),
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
    done: (st) => `${selected(st).length} objects into one`,
  },
  split: {
    name: 'Split', icon: 'split', key: 'Ctrl+Shift+J', tip: 'Break the selection into its loose parts (the opposite of Join)',
    reason: st => need(st),
    run: st => splitLoose(st),
    none: 'Already one piece: nothing to split',
    done: (st, next) => `into ${next.objects.length - st.objects.length + selected(st).length} parts`,
  },
  mirror: {
    name: 'Mirror', icon: 'mirror', key: 'Ctrl+M', tip: 'Flip the selection across an axis through its pivot',
    reason: st => need(st),
    params: [{ key: 'axis', label: 'Axis', options: ['x', 'y', 'z'], def: 'x' }, { key: 'mode', label: 'Mode', options: ['flip', 'copy'], def: 'flip' }],
    run(st, p = { axis: 'x', mode: 'flip' }) {
      const next = clone(st), k = { x: 0, y: 1, z: 2 }[p.axis];
      const made = [];
      for (const src of selected(next)) {
        const o = p.mode === 'copy' ? newObject(next, src.name.replace(/_\d+$/, ''), clone(src.mesh), src.pos) : src;
        if (p.mode === 'copy') { o.rot = [...src.rot]; o.scl = [...src.scl]; made.push(o.id); }
        // Mirror in world space about the pivot plane, then store back as local.
        const w = worldVerts(o).map(q => { const r = [...q]; r[k] = 2 * o.pos[k] - r[k]; return r; });
        o.rot = [0, 0, 0]; o.scl = [1, 1, 1];
        o.mesh.v = w.map(q => [q[0] - o.pos[0], q[1] - o.pos[1], q[2] - o.pos[2]]);
        o.mesh.f = o.mesh.f.map(f => ({ ...f, v: [...f.v].reverse() }));
        if (p.mode === 'copy') {
          // A mirrored copy sits on the far side of the source's bounding box, like mirroring a room module.
          const b = bounds(worldVerts(src));
          const off = (p.axis === 'z' ? b.hi[k] - b.lo[k] : 2 * (b.hi[k] - src.pos[k]));
          o.pos[k] += off;
        }
      }
      if (made.length) next.sel = made;
      return next;
    },
  },
  drop: {
    name: 'To Floor', icon: 'align', key: 'End', tip: 'Drop the selection straight down onto the grid or the object below it',
    reason: st => need(st),
    run(st) {
      const next = clone(st);
      const others = next.objects.filter(o => !next.sel.includes(o.id) && !o.hidden);
      for (const o of selected(next)) {
        const b = bounds(worldVerts(o));
        // Highest surface below the footprint: grid (0) or the top of an overlapping object.
        let floor = 0;
        for (const q of others) {
          const qb = bounds(worldVerts(q));
          const overlap = qb.lo[0] < b.hi[0] && qb.hi[0] > b.lo[0] && qb.lo[1] < b.hi[1] && qb.hi[1] > b.lo[1];
          if (overlap && qb.hi[2] <= b.lo[2] + 1e-6) floor = Math.max(floor, qb.hi[2]);
        }
        o.pos = [o.pos[0], o.pos[1], o.pos[2] + floor - b.lo[2]];
      }
      return next;
    },
  },
  apply: {
    name: 'Apply', icon: 'transform', key: 'Ctrl+A', tip: 'Bake rotation and scale into the mesh (resets them to 0 and 1)',
    reason: st => need(st),
    run(st) {
      const next = clone(st);
      for (const o of selected(next)) {
        const w = worldVerts(o);
        const flipped = o.scl[0] * o.scl[1] * o.scl[2] < 0;
        o.rot = [0, 0, 0]; o.scl = [1, 1, 1];
        o.mesh.v = w.map(p => [p[0] - o.pos[0], p[1] - o.pos[1], p[2] - o.pos[2]]);
        if (flipped) o.mesh.f = o.mesh.f.map(f => ({ ...f, v: [...f.v].reverse() }));
      }
      return next;
    },
  },
  origin: {
    name: 'Origin', icon: 'pivot', key: '', tip: 'Move the pivot: bottom, center, world origin or the 3D cursor',
    reason: st => need(st),
    params: [{ key: 'where', label: 'To', options: ['bottom', 'center', 'world', 'cursor'], def: 'bottom' }],
    run(st, p = { where: 'bottom' }, ctx = {}) {
      const next = clone(st);
      for (const o of selected(next)) {
        const target = p.where === 'cursor' ? (ctx.cursor || [0, 0, 0]) : pivotPoint(o, p.where);
        setPivot(o, target);
      }
      return next;
    },
  },
};

// Split every selected object into its loose parts.
export function splitLoose(st) {
  const next = clone(st), made = [];
  let changed = false;
  for (const o of selected(next)) {
    const parts = looseParts(o.mesh);
    if (parts.length < 2) { made.push(o.id); continue; }
    changed = true;
    next.objects = next.objects.filter(x => x !== o);
    delete next.csel[o.id];
    parts.forEach((part, i) => {
      const world = { v: part.v.map(p => toWorld(o, p)), f: part.f };
      made.push(objectFromWorldMesh(next, `${o.name.replace(/_\d+$/, '')}_${i + 1}`, world).id);
    });
  }
  if (!changed) return null;
  next.sel = made;
  next.level = 'object';
  return next;
}

// Split each selected object into one object per material.
export function splitByMaterial(st) {
  const next = clone(st), made = [];
  let changed = false;
  for (const o of selected(next)) {
    const mats = [...new Set(o.mesh.f.map(f => f.m))];
    if (mats.length < 2) { made.push(o.id); continue; }
    changed = true;
    next.objects = next.objects.filter(x => x !== o);
    delete next.csel[o.id];
    for (const m of mats) {
      const map = new Map(), world = { v: [], f: [] };
      for (const f of o.mesh.f.filter(f => f.m === m)) {
        world.f.push({ ...f, v: f.v.map(i => { if (!map.has(i)) map.set(i, world.v.push(toWorld(o, o.mesh.v[i])) - 1); return map.get(i); }) });
      }
      made.push(objectFromWorldMesh(next, `${o.name.replace(/_\d+$/, '')}_${m.replace(/\s+/g, '')}`, world).id);
    }
  }
  if (!changed) return null;
  next.sel = made;
  next.level = 'object';
  return next;
}

// Edit level: move the selected faces into their own object.
export function separateFaces(st) {
  const next = clone(st);
  let made = null;
  for (const o of next.objects.filter(x => next.sel.includes(x.id))) {
    const s = csel(next, o.id);
    if (!s.faces.length) continue;
    const take = new Set(s.faces), map = new Map(), world = { v: [], f: [] };
    for (const fi of take) {
      world.f.push({ ...o.mesh.f[fi], v: o.mesh.f[fi].v.map(i => { if (!map.has(i)) map.set(i, world.v.push(toWorld(o, o.mesh.v[i])) - 1); return map.get(i); }) });
    }
    o.mesh = clean({ v: o.mesh.v, f: o.mesh.f.filter((_, fi) => !take.has(fi)) }).mesh;
    next.csel[o.id] = { verts: [], edges: [], faces: [] };
    made = objectFromWorldMesh(next, `${o.name.replace(/_\d+$/, '')}_part`, world);
  }
  if (!made) return null;
  next.objects = next.objects.filter(o => o.mesh.f.length);
  next.sel = next.sel.filter(id => next.objects.some(o => o.id === id));
  return next;
}
