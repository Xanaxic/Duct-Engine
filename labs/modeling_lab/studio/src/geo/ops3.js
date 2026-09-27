// Loose parts (undo a Join), plane cut (Clip / Knife) and Spin (lathe).
import { add, clean, clone, cross, dot, edgeKey, edgeVerts, faceCenter, faceNormal, mul, norm, sub, topology } from './mesh.js';
import { tJunctions } from './level.js';

// Split a mesh into islands of faces connected through shared vertices.
export function looseParts(mesh) {
  const parent = mesh.f.map((_, i) => i);
  const find = i => (parent[i] === i ? i : (parent[i] = find(parent[i])));
  const firstFace = new Map();
  mesh.f.forEach((f, fi) => f.v.forEach(v => {
    if (firstFace.has(v)) parent[find(fi)] = find(firstFace.get(v)); else firstFace.set(v, fi);
  }));
  const groups = new Map();
  mesh.f.forEach((_, fi) => { const r = find(fi); if (!groups.has(r)) groups.set(r, []); groups.get(r).push(fi); });
  return [...groups.values()].map(ids => {
    const map = new Map(), out = { v: [], f: [] };
    for (const fi of ids) {
      out.f.push({ ...mesh.f[fi], v: mesh.f[fi].v.map(i => { if (!map.has(i)) map.set(i, out.v.push([...mesh.v[i]]) - 1); return map.get(i); }) });
    }
    return out;
  });
}

// Cut with the plane (p0, n). keep: 'both' splits faces only; 'front' keeps dot(p - p0, n) >= 0; 'back' the rest.
// fill caps the opening when a side is removed. only (Set of face indices) limits which faces are cut (Knife).
// Returns { mesh, cut: [[a, b]...] } with cut = new edges lying on the plane, indices valid in the result.
export function planeCut(mesh, p0, n, keep = 'both', fill = true, only = null) {
  const m = clone(mesh);
  const d = m.v.map(p => { const x = dot(sub(p, p0), n); return Math.abs(x) < 1e-6 ? 0 : x; });
  const cross0 = new Map();
  const crossing = (a, b) => {
    const k = edgeKey(a, b);
    if (!cross0.has(k)) {
      const t = d[a] / (d[a] - d[b]);
      cross0.set(k, m.v.push(add(m.v[a], mul(sub(m.v[b], m.v[a]), t))) - 1);
      d.push(0);
    }
    return cross0.get(k);
  };
  const faces = [], segments = [];
  m.f.forEach((face, fi) => {
    const V = face.v;
    const onlyHere = !only || only.has(fi);
    const all0 = V.every(i => d[i] === 0);
    const hasFront = V.some(i => d[i] > 0), hasBack = V.some(i => d[i] < 0);
    if (!onlyHere || all0 || !(hasFront && hasBack)) {
      const side = all0 ? (dot(faceNormal(m, face), n) < 0 ? 'front' : 'back') : hasFront ? 'front' : hasBack ? 'back' : 'front';
      if (!onlyHere || keep === 'both' || keep === side) faces.push(face);
      if (onlyHere && !all0) {
        const on = V.filter(i => d[i] === 0);
        if (on.length === 2) segments.push(on);
      }
      return;
    }
    const front = [], back = [], on = [];
    V.forEach((a, i) => {
      const b = V[(i + 1) % V.length];
      if (d[a] >= 0) front.push(a);
      if (d[a] <= 0) back.push(a);
      if (d[a] === 0) on.push(a);
      if ((d[a] > 0 && d[b] < 0) || (d[a] < 0 && d[b] > 0)) { const c = crossing(a, b); front.push(c); back.push(c); on.push(c); }
    });
    if (keep !== 'back' && front.length >= 3) faces.push({ ...face, v: front });
    if (keep !== 'front' && back.length >= 3) faces.push({ ...face, v: back });
    if (on.length === 2) segments.push(on);
  });
  m.f = faces;
  if (keep !== 'both' && fill) {
    const next = new Map();
    const seen = new Set();
    for (const [a, b] of segments) {
      const k = edgeKey(a, b);
      if (seen.has(k)) continue;
      seen.add(k);
      if (!next.has(a)) next.set(a, []);
      if (!next.has(b)) next.set(b, []);
      next.get(a).push(b); next.get(b).push(a);
    }
    const used = new Set();
    for (const start of next.keys()) {
      if (used.has(start) || next.get(start).length !== 2) continue;
      const loop = [start];
      used.add(start);
      let prev = start, cur = next.get(start)[0];
      while (cur !== start && !used.has(cur) && next.get(cur)?.length === 2) {
        loop.push(cur); used.add(cur);
        const [x, y] = next.get(cur);
        const nxt = x === prev ? y : x;
        prev = cur; cur = nxt;
      }
      if (cur !== start || loop.length < 3) continue;
      const cap = { v: loop, m: m.f[0]?.m || 'Blockout' };
      const want = keep === 'front' ? mul(n, -1) : n;
      if (dot(faceNormal(m, cap), want) < 0) cap.v.reverse();
      m.f.push(cap);
    }
  }
  const r = clean(m);
  const out = only ? tJunctions(r.mesh) : r.mesh;
  const cut = segments.map(([a, b]) => [r.vmap[a], r.vmap[b]]).filter(([a, b]) => a >= 0 && b >= 0 && a !== b);
  return { mesh: out, cut };
}

function rotateAround(p, c, k, angle) {
  const v = sub(p, c), cs = Math.cos(angle), sn = Math.sin(angle);
  return add(c, add(add(mul(v, cs), mul(cross(k, v), sn)), mul(k, dot(k, v) * (1 - cs))));
}

// Spin the profile made of `edgeKeys` around the axis (center, axis). 360 degrees closes the surface.
export function spin(mesh, edgeKeys, center, axis, angleDeg = 360, steps = 12) {
  const m = clone(mesh), k = norm(axis);
  const verts = [...new Set(edgeKeys.flatMap(edgeVerts))];
  if (!verts.length || steps < 1) return { mesh, sel: { verts: new Set(), edges: new Set(), faces: new Set() }, error: 'Select a profile of edges to spin' };
  const full = Math.abs(Math.abs(angleDeg) - 360) < 1e-6;
  const rings = full ? steps : steps + 1;
  const index = new Map(verts.map((v, i) => [v, i]));
  const ring = [verts];
  for (let s = 1; s < rings; s++) {
    const a = angleDeg * Math.PI / 180 * s / steps;
    ring.push(verts.map(v => m.v.push(rotateAround(m.v[v], center, k, a)) - 1));
  }
  const topo = topology(m);
  const mat = m.f[(topo.vertFaces.get(verts[0]) || [])[0]]?.m || 'Blockout';
  const first = m.f.length;
  for (let s = 0; s < steps; s++) {
    const r0 = ring[s], r1 = ring[(s + 1) % rings];
    for (const key of edgeKeys) {
      const [a, b] = edgeVerts(key).map(v => index.get(v));
      const quad = { v: [r0[a], r0[b], r1[b], r1[a]], m: mat };
      const c = faceCenter(m, quad), rel = sub(c, center);
      const radial = sub(rel, mul(k, dot(k, rel)));
      if (dot(faceNormal(m, quad), radial) < 0) quad.v.reverse();
      m.f.push(quad);
    }
  }
  const r = clean(m);
  const sel = { verts: new Set(), edges: new Set(), faces: new Set() };
  for (let i = first; i < m.f.length; i++) if (r.fmap[i] >= 0) sel.faces.add(r.fmap[i]);
  return { mesh: r.mesh, sel };
}
