// Document: objects + selection + edit state, with snapshot undo. The whole editable state lives here so
// undo restores exactly what the user saw (level, selection, geometry) and nothing can drift between modes.
import { add, bounds, clone, edgeVerts, mul, sub } from './geo/mesh.js';

export const MATERIALS = {
  Blockout: { base: '#8f969c', line: '#a6adb2', scale: 1 },
  Concrete: { base: '#7c7d78', line: '#8b8c86', scale: 0.5 },
  'Floor Tile': { base: '#5f6b70', line: '#7d8a90', scale: 0.5 },
  Brick: { base: '#8a4e3c', line: '#a4634f', scale: 0.25 },
  Metal: { base: '#5d646b', line: '#737b83', scale: 1 },
  Trim: { base: '#b8702d', line: '#d08842', scale: 1 },
  Dev: { base: '#d58a2b', line: '#e9a24b', scale: 1 },
  'Trim Sheet': { base: '#5c646a', line: '#7c848a', scale: 1, hotspot: true },
};

export function emptyState() {
  return {
    objects: [],            // { id, name, mesh, pos:[x,y,z], rot:[rx,ry,rz] deg, scl:[x,y,z], hidden }
    sel: [],                // object ids, last = active
    level: 'object',        // 'object' | 'edit'
    comp: 'face',           // 'vert' | 'edge' | 'face'
    csel: {},               // edit selection by object id: { verts:[], edges:[], faces:[] }
    next: 1,
  };
}

const rad = d => d * Math.PI / 180;

// Local -> world for an object (scale, then rotate XYZ, then translate). Matches three.js Euler 'XYZ'.
export function toWorld(o, p) {
  let [x, y, z] = [p[0] * o.scl[0], p[1] * o.scl[1], p[2] * o.scl[2]];
  const [a, b, c] = o.rot.map(rad);
  // Rotation matrix R = Rx * Ry * Rz applied as three.js does for 'XYZ' (intrinsic).
  const ca = Math.cos(a), sa = Math.sin(a), cb = Math.cos(b), sb = Math.sin(b), cc = Math.cos(c), sc = Math.sin(c);
  const m = [
    [cb * cc, -cb * sc, sb],
    [ca * sc + sa * sb * cc, ca * cc - sa * sb * sc, -sa * cb],
    [sa * sc - ca * sb * cc, sa * cc + ca * sb * sc, ca * cb],
  ];
  const r = [m[0][0] * x + m[0][1] * y + m[0][2] * z, m[1][0] * x + m[1][1] * y + m[1][2] * z, m[2][0] * x + m[2][1] * y + m[2][2] * z];
  return add(r, o.pos);
}

export function toLocal(o, p) {
  const d = sub(p, o.pos);
  const [a, b, c] = o.rot.map(rad);
  const ca = Math.cos(a), sa = Math.sin(a), cb = Math.cos(b), sb = Math.sin(b), cc = Math.cos(c), sc = Math.sin(c);
  const m = [
    [cb * cc, -cb * sc, sb],
    [ca * sc + sa * sb * cc, ca * cc - sa * sb * sc, -sa * cb],
    [sa * sc - ca * sb * cc, sa * cc + ca * sb * sc, ca * cb],
  ];
  // Inverse rotation = transpose.
  const r = [m[0][0] * d[0] + m[1][0] * d[1] + m[2][0] * d[2], m[0][1] * d[0] + m[1][1] * d[1] + m[2][1] * d[2], m[0][2] * d[0] + m[1][2] * d[1] + m[2][2] * d[2]];
  return [r[0] / o.scl[0], r[1] / o.scl[1], r[2] / o.scl[2]];
}

export const worldVerts = o => o.mesh.v.map(p => toWorld(o, p));

export function objectBounds(objects) {
  const pts = objects.flatMap(worldVerts);
  return pts.length ? bounds(pts) : null;
}

export function csel(state, id) {
  return state.csel[id] ||= { verts: [], edges: [], faces: [] };
}

export const editObjects = state => state.level === 'edit'
  ? state.objects.filter(o => state.sel.includes(o.id) && !o.hidden) : [];

// All vertex indices touched by the current edit selection, per object.
export function selectedVertexGroups(state) {
  return editObjects(state).map(o => {
    const s = csel(state, o.id);
    let ids = [];
    if (state.comp === 'vert') ids = s.verts;
    if (state.comp === 'edge') ids = s.edges.flatMap(edgeVerts);
    if (state.comp === 'face') ids = s.faces.flatMap(fi => o.mesh.f[fi]?.v || []);
    return { o, ids: [...new Set(ids)] };
  }).filter(g => g.ids.length);
}

export function selectionPoints(state) {
  if (state.level === 'edit') return selectedVertexGroups(state).flatMap(({ o, ids }) => ids.map(i => toWorld(o, o.mesh.v[i])));
  return state.objects.filter(o => state.sel.includes(o.id)).flatMap(worldVerts);
}

// Transform pivot. Object mode: Median = mean of object origins (what users expect from a gizmo), Active = active
// object's origin, Cursor = the 3D cursor. Edit mode: centre of the selected components (or active element / cursor).
export function selectionCenter(state, cursor = null) {
  const pivot = state.view?.pivot || 'median';
  if (pivot === 'cursor' && cursor) return [...cursor];
  if (state.level === 'object') {
    const objs = state.objects.filter(o => state.sel.includes(o.id));
    if (!objs.length) return null;
    if (pivot === 'active') return [...objs.find(o => o.id === state.sel[state.sel.length - 1]).pos];
    return mul(objs.reduce((s, o) => add(s, o.pos), [0, 0, 0]), 1 / objs.length);
  }
  const pts = selectionPoints(state);
  if (!pts.length) return null;
  if (pivot === 'active') {
    const groups = selectedVertexGroups(state), last = groups[groups.length - 1];
    if (last) return toWorld(last.o, last.o.mesh.v[last.ids[last.ids.length - 1]]);
  }
  return bounds(pts).center;
}

export class History {
  constructor(limit = 200) { this.stack = []; this.at = 0; this.limit = limit; }
  push(before, after, name) {
    if (JSON.stringify(before) === JSON.stringify(after)) return false;
    this.stack = this.stack.slice(0, this.at);
    this.stack.push({ before: clone(before), after: clone(after), name });
    if (this.stack.length > this.limit) this.stack.shift();
    this.at = this.stack.length;
    return true;
  }
  amend(after) { if (this.at) this.stack[this.at - 1].after = clone(after); }
  undo() { if (!this.at) return null; const e = this.stack[--this.at]; return { state: clone(e.before), name: e.name }; }
  redo() { if (this.at >= this.stack.length) return null; const e = this.stack[this.at++]; return { state: clone(e.after), name: e.name }; }
  get top() { return this.stack[this.at - 1] || null; }
}

export function nameFor(state, base) {
  const n = state.next++;
  return { id: `o${n}`, name: `${base}_${String(n).padStart(2, '0')}` };
}

export function newObject(state, base, mesh, pos = [0, 0, 0]) {
  const { id, name } = nameFor(state, base);
  const o = { id, name, mesh, pos: [...pos], rot: [0, 0, 0], scl: [1, 1, 1], hidden: false };
  state.objects.push(o);
  return o;
}

// Move mesh origin to its bottom-center so transforms feel right (pivot on the floor).
export function recenter(o) {
  const b = bounds(o.mesh.v);
  const pivot = [b.center[0], b.center[1], b.lo[2]];
  const world = toWorld(o, pivot);
  o.mesh.v = o.mesh.v.map(p => sub(p, pivot));
  o.pos = world;
  void mul;
}
