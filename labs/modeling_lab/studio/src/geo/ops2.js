// Polygon-aware edit operations (v2): bevel, subdivide, bridge, fill, connect, triangulate, duplicate, weld,
// dissolve faces/verts, flip. All work on n-gons, keep the mesh manifold, and return { mesh, sel, error? }.
import {
  add, clean, clone, cross, dist, dot, edgeKey, edgeVerts, faceCenter, faceEdges, faceNormal, lerp, mul, norm, sub,
  topology, validate, isClosed,
} from './mesh.js';
import { tJunctions } from './level.js';
import { triangulateFace } from './triangulate.js';

const emptySel = () => ({ verts: new Set(), edges: new Set(), faces: new Set() });
const pk = p => p.map(x => Math.round(x * 1e4)).join(',');
const pairKey = (m, a, b) => [pk(m.v[a]), pk(m.v[b])].sort().join('|');

// Merge a connected set of faces into one polygon by chaining their outer boundary; null if not one simple loop.
export function mergeFaces(mesh, ids) {
  const count = new Map(), directed = [];
  for (const fi of ids) {
    const F = mesh.f[fi].v;
    F.forEach((a, i) => { const b = F[(i + 1) % F.length], k = edgeKey(a, b); count.set(k, (count.get(k) || 0) + 1); directed.push([a, b]); });
  }
  const next = new Map();
  for (const [a, b] of directed) if (count.get(edgeKey(a, b)) === 1) { if (next.has(a)) return null; next.set(a, b); }
  if (next.size < 3) return null;
  const start = next.keys().next().value, loop = [start];
  for (let cur = next.get(start); cur !== start; cur = next.get(cur)) {
    if (cur === undefined || loop.length > next.size) return null;
    loop.push(cur);
  }
  return loop.length === next.size ? loop : null;
}

const coplanar = (m, f, g) => {
  const a = faceNormal(m, f), b = faceNormal(m, g);
  return dot(a, b) > 1 - 1e-5 && Math.abs(dot(sub(m.v[g.v[0]], m.v[f.v[0]]), a)) < 1e-5;
};
// Same plane, either facing: a corner patch that overlaps a side face faces the other way and must be subtracted.
const samePlane = (m, f, g) => {
  const a = faceNormal(m, f), b = faceNormal(m, g);
  return Math.abs(dot(a, b)) > 1 - 1e-5 && Math.abs(dot(sub(m.v[g.v[0]], m.v[f.v[0]]), a)) < 1e-5;
};

// Fill every open loop of edges (except original open boundaries) with a face whose winding matches its neighbours.
function fillHoles(m, ignore) {
  const topo = topology(m), next = new Map();
  m.f.forEach(face => face.v.forEach((a, i) => {
    const b = face.v[(i + 1) % face.v.length];
    if (topo.edgeFaces.get(edgeKey(a, b)).length === 1 && !ignore.has(pairKey(m, a, b))) next.set(b, a);
  }));
  const seen = new Set(), made = [];
  for (const start of next.keys()) {
    if (seen.has(start)) continue;
    const loop = [];
    let cur = start;
    while (cur !== undefined && !seen.has(cur)) { seen.add(cur); loop.push(cur); cur = next.get(cur); }
    if (cur === start && loop.length >= 3) { m.f.push({ v: loop, m: m.f[topo.vertFaces.get(loop[0])?.[0] ?? 0]?.m || 'Blockout' }); made.push(m.f.length - 1); }
  }
  return made;
}

// Merge each filled patch with a neighbour in the same plane. Same facing = the patch extends the face (union);
// opposite facing = the patch overlaps the face's old sharp corner and trims it off (difference). Either way the
// shared edges cancel and mergeFaces returns the corrected outline. Returns false if an overlap could not be resolved.
function absorbPatches(m, patches) {
  let ok = true;
  for (const p of patches.sort((a, b) => b - a)) {
    const topo = topology(m);
    const face = m.f[p];
    if (!face) continue;
    const neigh = [...new Set(faceEdges(face).flatMap(k => topo.edgeFaces.get(k) || []))].filter(g => g !== p);
    const g = neigh.find(g => samePlane(m, m.f[g], face));
    if (g === undefined) continue;
    const loop = mergeFaces(m, [p, g]);
    if (!loop) { if (!coplanar(m, m.f[g], face)) ok = false; continue; }
    m.f[g] = { ...m.f[g], v: loop };
    m.f.splice(p, 1);
  }
  return ok;
}

// ---------- Bevel (edges). Offsets each face boundary inward along bevelled edges, builds strips and corner patches.
export function bevelEdges(mesh, keys, width, segments = 1) {
  const m = clone(mesh);
  const topo = topology(m);
  const bev = new Set(keys.filter(k => (topo.edgeFaces.get(k) || []).length === 2));
  if (!bev.size) return { mesh, sel: emptySel(), width: 0, error: 'Bevel needs edges shared by two faces' };
  let maxW = Infinity;
  for (const k of bev) for (const v of edgeVerts(k)) for (const e of topo.vertEdges.get(v)) {
    const [p, q] = edgeVerts(e);
    maxW = Math.min(maxW, dist(m.v[p], m.v[q]) * (bev.has(e) ? 0.49 : 0.95));
  }
  const w = Math.max(1e-4, Math.min(width, maxW));
  const ignore = new Set([...topo.edgeFaces].filter(([, fs]) => fs.length === 1).map(([k]) => pairKey(m, ...edgeVerts(k))));
  const wasClosed = ignore.size === 0;
  const P = p => { m.v.push(p); return m.v.length - 1; };
  const moved = new Map(); // `${face}:${vertex}` -> index of the offset corner
  const faces = m.f.map((face, fi) => {
    const n = faceNormal(m, face), F = face.v, N = F.length, out = [];
    F.forEach((v, i) => {
      const prev = F[(i + N - 1) % N], next = F[(i + 1) % N];
      const bIn = bev.has(edgeKey(prev, v)), bOut = bev.has(edgeKey(v, next));
      // A side face touching a bevelled vertex keeps it here; its corner is trimmed later by absorbPatches.
      if (!bIn && !bOut) { out.push(v); return; }
      const V = m.v[v];
      const dIn = norm(sub(V, m.v[prev])), dOut = norm(sub(m.v[next], V));
      const A = add(V, mul(norm(cross(n, dIn)), bIn ? w : 0)), B = add(V, mul(norm(cross(n, dOut)), bOut ? w : 0));
      const c = cross(dIn, dOut), c2 = dot(c, c);
      if (c2 < 1e-10) { // straight run through v
        const q = P(bIn ? A : B);
        moved.set(`${fi}:${v}`, q);
        if (bIn && bOut) out.push(q); else if (bIn) out.push(q, v); else out.push(v, q);
        return;
      }
      let s = dot(cross(sub(B, A), dOut), c) / c2;
      if (!bIn) s = Math.max(-0.95 * dist(V, m.v[prev]), Math.min(0, s)); // slide along the unbevelled incoming edge
      let X = add(A, mul(dIn, s));
      if (!bOut) { // slide along the unbevelled outgoing edge
        const t = Math.max(0, Math.min(0.95 * dist(V, m.v[next]), dot(sub(X, V), dOut)));
        X = add(V, mul(dOut, t));
      }
      const q = P(X);
      moved.set(`${fi}:${v}`, q);
      out.push(q);
    });
    return { ...face, v: out };
  });
  const strips = [], stripCenters = [];
  for (const k of bev) {
    const [a, b] = edgeVerts(k);
    const [f1, f2] = topo.edgeFaces.get(k);
    const F1 = m.f[f1].v, ia = F1.indexOf(a);
    const aThenB = F1[(ia + 1) % F1.length] === b;
    const profile = v => {
      const p0 = m.v[moved.get(`${f1}:${v}`)], p1 = m.v[moved.get(`${f2}:${v}`)], C = m.v[v], row = [];
      for (let s = 0; s <= segments; s++) {
        const t = s / segments;
        row.push(P(add(add(mul(p0, (1 - t) * (1 - t)), mul(C, 2 * t * (1 - t))), mul(p1, t * t))));
      }
      return row;
    };
    const Ra = profile(a), Rb = profile(b);
    for (let s = 0; s < segments; s++) {
      const quad = aThenB ? [Rb[s], Ra[s], Ra[s + 1], Rb[s + 1]] : [Ra[s], Rb[s], Rb[s + 1], Ra[s + 1]];
      strips.push({ v: quad, m: m.f[f1].m });
      stripCenters.push(pk(faceCenter(m, { v: quad })));
    }
  }
  m.f = faces.concat(strips);
  let out = tJunctions(clean(m).mesh);
  const patches = fillHoles(out, ignore);
  const resolved = absorbPatches(out, patches);
  out = clean(out).mesh;
  const problem = validate(out) || (wasClosed && !isClosed(out) ? 'left a hole' : '') || (resolved ? '' : 'corner overlap');
  if (problem) return { mesh, sel: emptySel(), width: w, error: `Bevel failed here (${problem})` };
  const sel = emptySel();
  const centers = new Set(stripCenters);
  out.f.forEach(f => { if (centers.has(pk(faceCenter(out, f)))) for (const k of faceEdges(f)) sel.edges.add(k); });
  return { mesh: out, sel, width: w };
}

// ---------- Subdivide selected faces (quads -> 4, tris -> 4, n-gons -> n quads). Neighbours get the midpoints.
export function subdivideFaces(mesh, faceIds) {
  const m = clone(mesh), set = new Set(faceIds), mid = new Map(), out = [], mark = [];
  const midOf = (a, b) => { const k = edgeKey(a, b); if (!mid.has(k)) mid.set(k, m.v.push(lerp(m.v[a], m.v[b], 0.5)) - 1); return mid.get(k); };
  m.f.forEach((face, fi) => {
    if (!set.has(fi)) { out.push(face); return; }
    const F = face.v, N = F.length;
    if (N === 3) {
      const [a, b, c] = F, ab = midOf(a, b), bc = midOf(b, c), ca = midOf(c, a);
      for (const t of [[a, ab, ca], [ab, b, bc], [ca, bc, c], [ab, bc, ca]]) { mark.push(out.length); out.push({ v: t, m: face.m }); }
      return;
    }
    const c = m.v.push(faceCenter(m, face)) - 1;
    F.forEach((a, i) => { mark.push(out.length); out.push({ v: [a, midOf(a, F[(i + 1) % N]), c, midOf(F[(i + N - 1) % N], a)], m: face.m }); });
  });
  m.f = out;
  const r = clean(m);
  return { mesh: tJunctions(r.mesh), sel: { verts: new Set(), edges: new Set(), faces: new Set(mark.map(i => r.fmap[i]).filter(i => i >= 0)) } };
}

export function flipFaces(mesh, faceIds) {
  const m = clone(mesh);
  for (const fi of faceIds) if (m.f[fi]) m.f[fi] = { ...m.f[fi], v: [...m.f[fi].v].reverse() };
  return { mesh: m, sel: { ...emptySel(), faces: new Set(faceIds) } };
}

// ---------- Bridge two faces with the same number of corners: remove both and connect them with a tube.
export function bridgeFaces(mesh, fa, fb) {
  const m = clone(mesh), A = m.f[fa].v, B = m.f[fb].v, n = A.length;
  if (B.length !== n) return { mesh, sel: emptySel(), error: `Bridge needs faces with equal corners (${n} vs ${B.length})` };
  let best = 0, bestCost = Infinity;
  for (let k = 0; k < n; k++) {
    let cost = 0;
    for (let i = 0; i < n; i++) cost += dist(m.v[A[i]], m.v[B[(k - i + n * 2) % n]]);
    if (cost < bestCost) { bestCost = cost; best = k; }
  }
  const c = i => B[(best - i + n * 2) % n];
  const mat = m.f[fa].m, tube = [];
  for (let i = 0; i < n; i++) tube.push({ v: [A[i], A[(i + 1) % n], c(i + 1), c(i)], m: mat });
  m.f = m.f.filter((_, i) => i !== fa && i !== fb);
  const first = m.f.length;
  m.f.push(...tube);
  const r = clean(m);
  const sel = emptySel();
  for (let i = first; i < first + n; i++) if (r.fmap[i] >= 0) sel.faces.add(r.fmap[i]);
  return { mesh: r.mesh, sel };
}

// ---------- Fill: close an open loop of boundary edges with a face.
export function fillEdges(mesh, keys) {
  const m = clone(mesh), topo = topology(m), want = new Set(keys), next = new Map();
  m.f.forEach(face => face.v.forEach((a, i) => {
    const b = face.v[(i + 1) % face.v.length], k = edgeKey(a, b);
    if (want.has(k) && topo.edgeFaces.get(k).length === 1) next.set(b, a);
  }));
  if (next.size < 3) return { mesh, sel: emptySel(), error: 'Fill needs a closed loop of open edges' };
  const start = next.keys().next().value, loop = [start];
  for (let cur = next.get(start); cur !== start; cur = next.get(cur)) {
    if (cur === undefined || loop.length > next.size) return { mesh, sel: emptySel(), error: 'Selected edges do not form one closed loop' };
    loop.push(cur);
  }
  m.f.push({ v: loop, m: m.f[0]?.m || 'Blockout' });
  return { mesh: m, sel: { ...emptySel(), faces: new Set([m.f.length - 1]) } };
}

export function openEdges(mesh) {
  return [...topology(mesh).edgeFaces].filter(([, f]) => f.length === 1).map(([k]) => k);
}

// ---------- Connect two vertices of the same face (split the face).
export function connectVerts(mesh, a, b) {
  const m = clone(mesh);
  const fi = m.f.findIndex(f => f.v.includes(a) && f.v.includes(b));
  if (fi < 0) return { mesh, sel: emptySel(), error: 'Connect needs two vertices on the same face' };
  const F = m.f[fi].v, i = F.indexOf(a), j = F.indexOf(b), N = F.length;
  if ((i + 1) % N === j || (j + 1) % N === i) return { mesh, sel: emptySel(), error: 'These vertices are already connected' };
  const walk = (s, e) => { const out = [F[s]]; for (let k = s; k !== e; k = (k + 1) % N) out.push(F[(k + 1) % N]); return out; };
  m.f.splice(fi, 1, { ...m.f[fi], v: walk(i, j) }, { ...m.f[fi], v: walk(j, i) });
  return { mesh: m, sel: { ...emptySel(), edges: new Set([edgeKey(a, b)]) } };
}

export function triangulateFaces(mesh, faceIds) {
  const m = clone(mesh), set = new Set(faceIds), out = [], mark = [];
  m.f.forEach((face, fi) => {
    if (!set.has(fi)) { out.push(face); return; }
    for (const t of triangulateFace(m, face)) { mark.push(out.length); out.push({ v: t, m: face.m }); }
  });
  m.f = out;
  return { mesh: m, sel: { ...emptySel(), faces: new Set(mark) } };
}

// ---------- Duplicate selected faces as a separate island (then the caller moves them).
export function duplicateFaces(mesh, faceIds) {
  const m = clone(mesh), map = new Map(), sel = emptySel();
  for (const fi of faceIds) {
    const face = m.f[fi];
    const v = face.v.map(i => { if (!map.has(i)) map.set(i, m.v.push([...m.v[i]]) - 1); return map.get(i); });
    sel.faces.add(m.f.push({ ...face, v }) - 1);
  }
  return { mesh: m, sel };
}

// ---------- Merge vertices closer than `distance` (all, or only the given ones).
export function weldVerts(mesh, verts, distance) {
  const m = clone(mesh), ids = verts?.length ? verts : m.v.map((_, i) => i), used = new Set();
  let merged = 0;
  for (const i of ids) {
    if (used.has(i)) continue;
    const group = ids.filter(j => !used.has(j) && dist(m.v[i], m.v[j]) <= distance);
    if (group.length < 2) continue;
    const c = mul(group.reduce((s, j) => add(s, m.v[j]), [0, 0, 0]), 1 / group.length);
    for (const j of group) { m.v[j] = [...c]; used.add(j); }
    merged += group.length - 1;
  }
  const r = clean(m, 1e-6);
  return { mesh: r.mesh, sel: emptySel(), merged };
}

// ---------- Dissolve connected coplanar selected faces into single polygons.
export function dissolveFaces(mesh, faceIds) {
  const m = clone(mesh), topo = topology(m), left = new Set(faceIds);
  const groups = [];
  while (left.size) {
    const seed = left.values().next().value, group = [seed];
    left.delete(seed);
    for (let at = 0; at < group.length; at++) for (const k of faceEdges(m.f[group[at]])) for (const g of topo.edgeFaces.get(k) || []) {
      if (left.has(g) && coplanar(m, m.f[group[at]], m.f[g])) { left.delete(g); group.push(g); }
    }
    groups.push(group);
  }
  const drop = new Set(), add2 = [];
  let skipped = 0;
  for (const g of groups) {
    if (g.length < 2) continue;
    const loop = mergeFaces(m, g);
    if (!loop) { skipped += g.length; continue; }
    g.forEach(i => drop.add(i));
    add2.push({ v: loop, m: m.f[g[0]].m });
  }
  m.f = m.f.filter((_, i) => !drop.has(i)).concat(add2);
  return { mesh: clean(m).mesh, sel: emptySel(), skipped };
}

// ---------- Dissolve vertices: remove each vertex by merging the faces around it.
export function dissolveVerts(mesh, verts) {
  let m = clone(mesh), skipped = 0;
  const targets = verts.map(i => m.v[i]);
  for (const p of targets) {
    const v = m.v.findIndex(q => dist(p, q) < 1e-6);
    if (v < 0) continue;
    const around = topology(m).vertFaces.get(v) || [];
    if (around.length === 1) { m.f[around[0]] = { ...m.f[around[0]], v: m.f[around[0]].v.filter(x => x !== v) }; continue; }
    if (around.length === 2 && (topology(m).vertEdges.get(v)?.size === 2)) {
      for (const fi of around) m.f[fi] = { ...m.f[fi], v: m.f[fi].v.filter(x => x !== v) };
      continue;
    }
    const loop = mergeFaces(m, around);
    if (!loop) { skipped++; continue; }
    m.f = m.f.filter((_, i) => !around.includes(i)).concat([{ v: loop.filter(x => x !== v), m: m.f[around[0]].m }]);
    m = clean(m).mesh;
  }
  const r = clean(m);
  return { mesh: r.mesh, sel: emptySel(), skipped, error: validate(r.mesh) ? 'Dissolve would break the mesh' : '' };
}
