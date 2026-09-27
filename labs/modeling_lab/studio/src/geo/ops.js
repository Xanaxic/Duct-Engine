// Mesh operations. Every op is pure: (mesh, selection, params) -> { mesh, sel } where sel is the new
// component selection { verts:Set, edges:Set, faces:Set } expressed on the returned mesh.
import {
  add, clean, clone, cross, dot, edgeKey, edgeVerts, faceCenter, faceEdges, faceNormal, lerp, mul,
  norm, sub, topology,
} from './mesh.js';

const emptySel = () => ({ verts: new Set(), edges: new Set(), faces: new Set() });

function finish(mesh, sel) {
  const { mesh: out, vmap, fmap } = clean(mesh);
  const next = emptySel();
  for (const v of sel.verts) if (vmap[v] >= 0) next.verts.add(vmap[v]);
  for (const key of sel.edges) {
    const [a, b] = edgeVerts(key).map(i => vmap[i]);
    if (a >= 0 && b >= 0 && a !== b) next.edges.add(edgeKey(a, b));
  }
  for (const f of sel.faces) if (fmap[f] >= 0) next.faces.add(fmap[f]);
  return { mesh: out, sel: next };
}

// ---------- Extrude faces (region) along the region's average normal ----------
export function extrudeFaces(mesh, faceIds, distance) {
  const m = clone(mesh);
  const region = new Set(faceIds);
  if (!region.size) return { mesh: m, sel: emptySel() };
  const topo = topology(m);
  // Boundary edges of the region: edges used by exactly one region face.
  const boundary = [];
  for (const fi of region) {
    const face = m.f[fi];
    face.v.forEach((a, i) => {
      const b = face.v[(i + 1) % face.v.length];
      const inRegion = (topo.edgeFaces.get(edgeKey(a, b)) || []).filter(x => region.has(x)).length;
      if (inRegion === 1) boundary.push([a, b, face.m]);
    });
  }
  let n = [0, 0, 0];
  for (const fi of region) n = add(n, faceNormal(m, m.f[fi]));
  n = norm(n);
  const offset = mul(n, distance);
  const copy = new Map();
  const dup = v => {
    if (!copy.has(v)) { copy.set(v, m.v.length); m.v.push(add(m.v[v], offset)); }
    return copy.get(v);
  };
  for (const fi of region) m.f[fi] = { ...m.f[fi], v: m.f[fi].v.map(dup) };
  // Side walls: for boundary edge a->b (region winding), wall is a, b, b', a'.
  for (const [a, b, mat] of boundary) m.f.push({ v: [a, b, dup(b), dup(a)], m: mat });
  const sel = emptySel();
  for (const fi of region) sel.faces.add(fi);
  return finish(m, sel);
}

// ---------- Inset faces (individual) ----------
export function insetFaces(mesh, faceIds, amount) {
  const m = clone(mesh);
  const sel = emptySel();
  for (const fi of faceIds) {
    const face = m.f[fi];
    const c = faceCenter(m, face);
    const n = faceNormal(m, face);
    const count = face.v.length;
    // Move each corner toward the inside along the angle bisector so the border has constant width.
    const inner = face.v.map((vi, i) => {
      const p = m.v[vi];
      const prev = m.v[face.v[(i + count - 1) % count]], next = m.v[face.v[(i + 1) % count]];
      const e1 = norm(sub(p, prev)), e2 = norm(sub(next, p));
      const in1 = norm(cross(n, e1)), in2 = norm(cross(n, e2));
      const bis = norm(add(in1, in2));
      const s = Math.max(0.2, dot(bis, in1));
      const cand = add(p, mul(bis, amount / s));
      // Never cross the center.
      return dot(sub(c, cand), sub(c, p)) > 0 ? cand : lerp(p, c, 0.98);
    });
    const ids = inner.map(p => { m.v.push(p); return m.v.length - 1; });
    for (let i = 0; i < count; i++) {
      const j = (i + 1) % count;
      m.f.push({ v: [face.v[i], face.v[j], ids[j], ids[i]], m: face.m });
    }
    m.f[fi] = { ...face, v: ids };
    sel.faces.add(fi);
  }
  return finish(m, sel);
}

// ---------- Edge ring (quad strip) used by loop cut ----------
export function edgeRing(mesh, startKey) {
  const topo = topology(mesh);
  const ring = [startKey];
  const faces = [];
  const seen = new Set([startKey]);
  for (const dir of [0, 1]) {
    let key = startKey;
    let from = -1;
    for (let guard = 0; guard < 4096; guard++) {
      const adj = (topo.edgeFaces.get(key) || []).filter(fi => fi !== from);
      const fi = adj[dir === 0 || from >= 0 ? 0 : 1] ?? adj[0];
      if (fi === undefined) break;
      const face = mesh.f[fi];
      if (face.v.length !== 4) break;
      const idx = faceEdges(face).indexOf(key);
      const opposite = faceEdges(face)[(idx + 2) % 4];
      if (!faces.includes(fi)) faces.push(fi);
      if (seen.has(opposite)) break;
      seen.add(opposite);
      if (dir === 0) ring.push(opposite); else ring.unshift(opposite);
      from = fi;
      key = opposite;
    }
    if (dir === 0 && (topo.edgeFaces.get(startKey) || []).length < 2) break;
  }
  return { edges: ring, faces };
}

// ---------- Loop cut: split every quad in the ring, cuts evenly spaced, slide in (-1, 1) ----------
export function loopCut(mesh, startKey, cuts = 1, slide = 0) {
  const m = clone(mesh);
  const { edges, faces } = edgeRing(m, startKey);
  if (!faces.length) return { mesh: m, sel: emptySel(), preview: [] };
  // Orient every ring edge consistently: walk faces and carry direction across opposite edges.
  const oriented = new Map();
  const [s0, s1] = edgeVerts(startKey);
  oriented.set(startKey, [s0, s1]);
  const topo = topology(m);
  const queue = [startKey];
  while (queue.length) {
    const key = queue.shift();
    const [a, b] = oriented.get(key);
    for (const fi of topo.edgeFaces.get(key) || []) {
      if (!faces.includes(fi)) continue;
      const v = m.f[fi].v;
      const ia = v.indexOf(a), ib = v.indexOf(b);
      // In the quad, a is adjacent to b; the opposite edge runs d->c where d is across from a.
      const forward = (ia + 1) % 4 === ib;
      const c = forward ? v[(ib + 1) % 4] : v[(ib + 3) % 4];
      const d = forward ? v[(ia + 3) % 4] : v[(ia + 1) % 4];
      const opp = edgeKey(c, d);
      if (!oriented.has(opp)) { oriented.set(opp, [d, c]); queue.push(opp); }
    }
  }
  // New points on every ring edge.
  const ts = [...Array(cuts).keys()].map(i => {
    const base = (i + 1) / (cuts + 1);
    const room = Math.min(base, 1 - base);
    return base + slide * (cuts === 1 ? 0.5 : room) * (cuts === 1 ? 1 : 0.9);
  }).map(t => Math.min(0.98, Math.max(0.02, t)));
  const splits = new Map();
  for (const key of edges) {
    if (!oriented.has(key)) continue;
    const [a, b] = oriented.get(key);
    splits.set(key, ts.map(t => { m.v.push(lerp(m.v[a], m.v[b], t)); return m.v.length - 1; }));
  }
  const preview = [];
  const newEdges = new Set();
  const replaced = new Set();
  for (const fi of faces) {
    const v = m.f[fi].v;
    const ek = faceEdges(m.f[fi]);
    // Find the two ring edges in this quad (opposite each other).
    const i0 = ek.findIndex(k => splits.has(k));
    const i1 = (i0 + 2) % 4;
    if (i0 < 0 || !splits.has(ek[i1])) continue;
    const [a0, b0] = oriented.get(ek[i0]);
    const [a1, b1] = oriented.get(ek[i1]);
    const s0 = splits.get(ek[i0]), s1 = splits.get(ek[i1]);
    // Columns from a-side to b-side.
    const colA = [a0, ...s0, b0], colB = [a1, ...s1, b1];
    const mat = m.f[fi].m;
    const wind = faceNormal(m, m.f[fi]);
    for (let k = 0; k < colA.length - 1; k++) {
      let quad = [colA[k], colA[k + 1], colB[k + 1], colB[k]];
      if (dot(faceNormal(m, { v: quad }), wind) < 0) quad = quad.reverse();
      m.f.push({ v: quad, m: mat });
    }
    s0.forEach((p, k) => { newEdges.add(edgeKey(p, s1[k])); preview.push([m.v[p], m.v[s1[k]]]); });
    replaced.add(fi);
  }
  // Neighbours of split edges that are not part of the ring (triangles, n-gons) get the new points inserted.
  m.f = m.f.map((face, fi) => {
    if (replaced.has(fi)) return null;
    const out = [];
    face.v.forEach((a, i) => {
      out.push(a);
      const b = face.v[(i + 1) % face.v.length];
      const key = edgeKey(a, b);
      if (!splits.has(key) || faces.includes(fi)) return;
      const pts = splits.get(key);
      const [oa] = oriented.get(key);
      out.push(...(oa === a ? pts : [...pts].reverse()));
    });
    return { ...face, v: out };
  }).filter(Boolean);
  const sel = emptySel();
  for (const key of newEdges) sel.edges.add(key);
  const result = finish(m, sel);
  return { ...result, preview };
}

// ---------- Bevel edges (1..n segments). Works on edges shared by two faces. ----------
export function bevelEdges(mesh, keys, width, segments = 1) {
  let m = clone(mesh);
  const sel = emptySel();
  for (const key of keys) {
    const topo = topology(m);
    const [a, b] = edgeVerts(key);
    const adj = topo.edgeFaces.get(key) || [];
    if (adj.length !== 2 || !m.v[a] || !m.v[b]) continue;
    const [f1, f2] = adj;
    const n1 = faceNormal(m, m.f[f1]), n2 = faceNormal(m, m.f[f2]);
    const along = norm(sub(m.v[b], m.v[a]));
    // Inward directions on each face, perpendicular to the edge.
    const inward = fi => {
      const c = faceCenter(m, m.f[fi]);
      let d = sub(c, m.v[a]);
      d = sub(d, mul(along, dot(d, along)));
      return norm(d);
    };
    const d1 = inward(f1), d2 = inward(f2);
    const pts = side => {
      const out = [];
      for (let s = 0; s <= segments; s++) {
        const t = s / segments;
        // Arc from face 1 offset to face 2 offset, bulging toward the original edge.
        const o1 = mul(d1, width * (1 - t)), o2 = mul(d2, width * t);
        const straight = add(o1, o2);
        const bulge = mul(norm(add(mul(n1, 1 - t), mul(n2, t))), width * 0.29 * Math.sin(Math.PI * t) * (segments > 1 ? 1 : 0));
        out.push(add(add(side, straight), bulge));
      }
      return out;
    };
    const ra = pts(m.v[a]).map(p => { m.v.push(p); return m.v.length - 1; });
    const rb = pts(m.v[b]).map(p => { m.v.push(p); return m.v.length - 1; });
    const replace = (fi, oldV, newV) => { m.f[fi] = { ...m.f[fi], v: m.f[fi].v.map(x => x === oldV ? newV : x) }; };
    replace(f1, a, ra[0]); replace(f1, b, rb[0]);
    replace(f2, a, ra[segments]); replace(f2, b, rb[segments]);
    // Strip faces.
    const faceMat = m.f[f1].m;
    for (let s = 0; s < segments; s++) {
      let quad = [ra[s], rb[s], rb[s + 1], ra[s + 1]];
      const expect = norm(add(n1, n2));
      if (dot(faceNormal(m, { v: quad }), expect) < 0) quad = quad.reverse();
      m.f.push({ v: quad, m: faceMat });
      sel.faces.add(m.f.length - 1);
    }
    // Corner caps: every other face touching a or b gets the fan of new points instead of the old vertex.
    for (const [old, row] of [[a, ra], [b, rb]]) {
      for (let fi = 0; fi < m.f.length; fi++) {
        const face = m.f[fi];
        const idx = face.v.indexOf(old);
        if (idx < 0) continue;
        const prev = m.v[face.v[(idx + face.v.length - 1) % face.v.length]];
        // Order the fan so it continues the polygon: start with the point nearer the previous vertex.
        const first = row[0], last = row[row.length - 1];
        const fan = sub(m.v[first], prev).length === 0 ? row : (Math.hypot(...sub(m.v[first], prev)) <
          Math.hypot(...sub(m.v[last], prev)) ? row : [...row].reverse());
        m.f[fi] = { ...face, v: [...face.v.slice(0, idx), ...fan, ...face.v.slice(idx + 1)] };
      }
    }
    const cleaned = clean(m);
    m = cleaned.mesh;
    const remapped = new Set();
    for (const f of sel.faces) if (cleaned.fmap[f] >= 0) remapped.add(cleaned.fmap[f]);
    sel.faces = remapped;
  }
  return finish(m, sel);
}

// ---------- Merge vertices at their center ----------
export function mergeVerts(mesh, verts, mode = 'center') {
  const m = clone(mesh);
  const ids = [...verts];
  if (ids.length < 2) return finish(m, emptySel());
  const target = mode === 'last' ? m.v[ids[ids.length - 1]] : mul(ids.reduce((s, i) => add(s, m.v[i]), [0, 0, 0]), 1 / ids.length);
  for (const i of ids) m.v[i] = [...target];
  const sel = emptySel();
  sel.verts.add(ids[0]);
  return finish(m, sel);
}

// ---------- Delete ----------
export function deleteComponents(mesh, sel, mode) {
  const m = clone(mesh);
  const kill = new Set();
  if (mode === 'face') for (const f of sel.faces) kill.add(f);
  if (mode === 'edge') m.f.forEach((face, fi) => { if (faceEdges(face).some(k => sel.edges.has(k))) kill.add(fi); });
  if (mode === 'vert') m.f.forEach((face, fi) => { if (face.v.some(v => sel.verts.has(v))) kill.add(fi); });
  m.f = m.f.filter((_, fi) => !kill.has(fi));
  return finish(m, emptySel());
}

// ---------- Dissolve edges: merge the two faces on each side into one polygon ----------
export function dissolveEdges(mesh, keys) {
  let m = clone(mesh);
  for (const key of keys) {
    const topo = topology(m);
    const adj = topo.edgeFaces.get(key);
    if (!adj || adj.length !== 2) continue;
    const [f1, f2] = adj;
    const [a, b] = edgeVerts(key);
    const A = m.f[f1].v, B = m.f[f2].v;
    // Walk A starting after the shared edge, then B, skipping the shared edge.
    const rot = (arr, start) => [...arr.slice(start), ...arr.slice(0, start)];
    const ia = A.findIndex((v, i) => edgeKey(v, A[(i + 1) % A.length]) === key);
    const ib = B.findIndex((v, i) => edgeKey(v, B[(i + 1) % B.length]) === key);
    const pa = rot(A, (ia + 1) % A.length); // starts at the second shared vertex, ends at the first
    const pb = rot(B, (ib + 1) % B.length);
    const merged = [...pa.slice(0, -1), ...pb.slice(0, -1)];
    if (new Set(merged).size !== merged.length) continue;
    const next = { ...m.f[f1], v: merged };
    m.f = m.f.filter((_, fi) => fi !== f2).map((face, fi) => fi === (f1 < f2 ? f1 : f1 - 1) ? next : face);
    void a; void b;
  }
  return finish(stripCollinear(m), emptySel());
}

// Remove vertices that sit on a straight run and belong to no other edge (left behind by dissolve).
export function stripCollinear(mesh) {
  const m = clone(mesh);
  const topo = topology(m);
  const removable = new Set();
  for (const [vi, keys] of topo.vertEdges) {
    if (keys.size !== 2) continue;
    const [k1, k2] = [...keys];
    const o1 = edgeVerts(k1).find(x => x !== vi), o2 = edgeVerts(k2).find(x => x !== vi);
    const d1 = norm(sub(m.v[o1], m.v[vi])), d2 = norm(sub(m.v[o2], m.v[vi]));
    if (dot(d1, d2) < -1 + 1e-6) removable.add(vi);
  }
  m.f = m.f.map(face => ({ ...face, v: face.v.filter(v => !removable.has(v)) }));
  return m;
}
