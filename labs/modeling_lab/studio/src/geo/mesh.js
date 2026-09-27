// Polygon mesh kernel. A mesh is { v: [[x,y,z]...], f: [{ v:[i...], m:'material' }...] } in local space.
// Faces are CCW seen from outside. Everything here is pure: functions take a mesh and return a new one
// (or mutate a clone the caller owns). Edges are keyed "a:b" with a < b.

export const EPS = 1e-6;
export const clone = value => structuredClone(value);

export const add = (a, b) => [a[0] + b[0], a[1] + b[1], a[2] + b[2]];
export const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
export const mul = (a, k) => [a[0] * k, a[1] * k, a[2] * k];
export const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
export const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
export const len = a => Math.hypot(a[0], a[1], a[2]);
export const norm = a => { const l = len(a); return l > 1e-12 ? mul(a, 1 / l) : [0, 0, 0]; };
export const lerp = (a, b, t) => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t];
export const dist = (a, b) => len(sub(a, b));
export const round = p => p.map(x => Math.round(x * 1e6) / 1e6 + 0);

export const edgeKey = (a, b) => a < b ? `${a}:${b}` : `${b}:${a}`;
export const edgeVerts = key => key.split(':').map(Number);

export function emptyMesh() { return { v: [], f: [] }; }

export function faceNormal(mesh, face) {
  // Newell's method: robust for non-planar and concave polygons.
  const n = [0, 0, 0];
  const ids = face.v;
  for (let i = 0; i < ids.length; i++) {
    const a = mesh.v[ids[i]], b = mesh.v[ids[(i + 1) % ids.length]];
    n[0] += (a[1] - b[1]) * (a[2] + b[2]);
    n[1] += (a[2] - b[2]) * (a[0] + b[0]);
    n[2] += (a[0] - b[0]) * (a[1] + b[1]);
  }
  return norm(n);
}

export function faceCenter(mesh, face) {
  const c = [0, 0, 0];
  for (const i of face.v) { c[0] += mesh.v[i][0]; c[1] += mesh.v[i][1]; c[2] += mesh.v[i][2]; }
  return mul(c, 1 / face.v.length);
}

export function faceArea(mesh, face) {
  const n = faceNormal(mesh, face);
  let total = [0, 0, 0];
  for (let i = 0; i < face.v.length; i++) {
    total = add(total, cross(mesh.v[face.v[i]], mesh.v[face.v[(i + 1) % face.v.length]]));
  }
  return Math.abs(dot(n, total)) / 2;
}

export function faceEdges(face) {
  return face.v.map((a, i) => edgeKey(a, face.v[(i + 1) % face.v.length]));
}

export function allEdges(mesh) {
  const set = new Set();
  for (const face of mesh.f) for (const key of faceEdges(face)) set.add(key);
  return [...set];
}

// Adjacency cache: edge -> faces, vertex -> edges, vertex -> faces. Rebuilt on demand.
export function topology(mesh) {
  const edgeFaces = new Map(), vertEdges = new Map(), vertFaces = new Map();
  mesh.f.forEach((face, fi) => {
    for (const key of faceEdges(face)) {
      if (!edgeFaces.has(key)) edgeFaces.set(key, []);
      edgeFaces.get(key).push(fi);
      for (const vi of edgeVerts(key)) {
        if (!vertEdges.has(vi)) vertEdges.set(vi, new Set());
        vertEdges.get(vi).add(key);
      }
    }
    for (const vi of face.v) {
      if (!vertFaces.has(vi)) vertFaces.set(vi, []);
      vertFaces.get(vi).push(fi);
    }
  });
  return { edgeFaces, vertEdges, vertFaces };
}

export function bounds(points) {
  const lo = [Infinity, Infinity, Infinity], hi = [-Infinity, -Infinity, -Infinity];
  for (const p of points) for (let k = 0; k < 3; k++) { lo[k] = Math.min(lo[k], p[k]); hi[k] = Math.max(hi[k], p[k]); }
  return { lo, hi, center: mul(add(lo, hi), 0.5), size: sub(hi, lo) };
}

// Weld vertices closer than tol, drop collapsed/degenerate faces and unused vertices.
// Returns { mesh, vmap } where vmap[old] = new index (or -1).
export function clean(mesh, tol = 1e-5) {
  const out = { v: [], f: [] };
  const vmap = new Array(mesh.v.length).fill(-1);
  const buckets = new Map();
  const cell = p => p.map(x => Math.floor(x / tol / 4)).join(',');
  mesh.v.forEach((p, i) => {
    const [cx, cy, cz] = p.map(x => Math.floor(x / tol / 4));
    let found = -1;
    for (let dx = -1; dx <= 1 && found < 0; dx++) for (let dy = -1; dy <= 1 && found < 0; dy++) {
      for (let dz = -1; dz <= 1 && found < 0; dz++) {
        for (const j of buckets.get(`${cx + dx},${cy + dy},${cz + dz}`) || []) {
          if (dist(out.v[j], p) < tol) { found = j; break; }
        }
      }
    }
    if (found < 0) {
      found = out.v.length;
      out.v.push(round(p));
      const k = cell(p);
      if (!buckets.has(k)) buckets.set(k, []);
      buckets.get(k).push(found);
    }
    vmap[i] = found;
  });
  const fmap = new Array(mesh.f.length).fill(-1);
  mesh.f.forEach((face, fi) => {
    const ids = [];
    for (const i of face.v) { const j = vmap[i]; if (ids[ids.length - 1] !== j) ids.push(j); }
    while (ids.length > 1 && ids[0] === ids[ids.length - 1]) ids.pop();
    if (new Set(ids).size !== ids.length || ids.length < 3) return;
    const candidate = { ...face, v: ids };
    if (faceArea(out, candidate) < 1e-9) return;
    fmap[fi] = out.f.length;
    out.f.push(candidate);
  });
  // Drop unused vertices.
  const used = new Array(out.v.length).fill(false);
  for (const face of out.f) for (const i of face.v) used[i] = true;
  const compact = [], remap = new Array(out.v.length).fill(-1);
  out.v.forEach((p, i) => { if (used[i]) { remap[i] = compact.length; compact.push(p); } });
  out.v = compact;
  out.f = out.f.map(face => ({ ...face, v: face.v.map(i => remap[i]) }));
  return { mesh: out, vmap: vmap.map(i => i < 0 ? -1 : remap[i]), fmap };
}

// Box from min corner and size. Returns a clean 6-quad mesh with outward CCW faces.
export function boxMesh(lo, size, m = 'Blockout') {
  const [x0, y0, z0] = lo, [x1, y1, z1] = add(lo, size);
  const P = [[x0, y0, z0], [x1, y0, z0], [x1, y1, z0], [x0, y1, z0], [x0, y0, z1], [x1, y0, z1], [x1, y1, z1], [x0, y1, z1]];
  const F = [[3, 2, 1, 0], [4, 5, 6, 7], [0, 1, 5, 4], [1, 2, 6, 5], [2, 3, 7, 6], [3, 0, 4, 7]];
  return { v: P, f: F.map(v => ({ v, m })) };
}

export function planeMesh(lo, size, m = 'Blockout') {
  const [x0, y0, z] = lo, x1 = x0 + size[0], y1 = y0 + size[1];
  return { v: [[x0, y0, z], [x1, y0, z], [x1, y1, z], [x0, y1, z]], f: [{ v: [0, 1, 2, 3], m }] };
}

// Cylinder along +Z, centered at (cx, cy), base at z0.
export function cylinderMesh(center, radius, height, segments = 16, m = 'Blockout') {
  const mesh = emptyMesh();
  for (let ring = 0; ring < 2; ring++) {
    for (let i = 0; i < segments; i++) {
      const a = i / segments * Math.PI * 2;
      mesh.v.push([center[0] + Math.cos(a) * radius, center[1] + Math.sin(a) * radius, center[2] + ring * height]);
    }
  }
  for (let i = 0; i < segments; i++) {
    const j = (i + 1) % segments;
    mesh.f.push({ v: [i, j, segments + j, segments + i], m });
  }
  mesh.f.push({ v: [...Array(segments).keys()].reverse(), m });
  mesh.f.push({ v: [...Array(segments).keys()].map(i => segments + i), m });
  return mesh;
}

// Validity: the invariants every operation must keep (D51). Returns '' or a reason.
export function validate(mesh) {
  const topo = topology(mesh);
  for (const [key, faces] of topo.edgeFaces) {
    if (faces.length > 2) return `Non-manifold edge ${key}`;
    const [a, b] = edgeVerts(key);
    if (dist(mesh.v[a], mesh.v[b]) < 1e-6) return 'Zero-length edge';
  }
  for (const face of mesh.f) {
    if (face.v.length < 3 || new Set(face.v).size !== face.v.length) return 'Degenerate face';
    if (faceArea(mesh, face) < 1e-9) return 'Zero-area face';
  }
  return '';
}

export function isClosed(mesh) {
  for (const faces of topology(mesh).edgeFaces.values()) if (faces.length !== 2) return false;
  return true;
}
