// Level-building ops (the Hammer half): Hollow and Opening, on box-like blockouts.
import { add, boxMesh, clean, clone, dot, faceNormal, mul, sub, topology, bounds } from './mesh.js';

// Axis-aligned box test in local space.
export function isBox(mesh) {
  if (mesh.f.length !== 6 || mesh.v.length !== 8) return false;
  const { lo, hi } = bounds(mesh.v);
  return mesh.v.every(p => p.every((x, k) => Math.abs(x - lo[k]) < 1e-6 || Math.abs(x - hi[k]) < 1e-6)) &&
    hi.every((x, k) => x - lo[k] > 1e-6);
}

export function hollowLimit(mesh) {
  const { size } = bounds(mesh.v);
  return Math.max(0.01, Math.min(...size) / 2 - 0.02);
}

// Hollow a box into a room: outer shell + inward-facing inner shell. Optional open face (by outward axis).
export function hollow(mesh, thickness) {
  const { lo, size } = bounds(mesh.v);
  const t = Math.min(thickness, hollowLimit(mesh));
  const outer = boxMesh(lo, size, mesh.f[0]?.m);
  // Keep original face materials by matching normals.
  outer.f.forEach(face => {
    const n = faceNormal(outer, face);
    const src = mesh.f.find(g => dot(faceNormal(mesh, g), n) > 0.99);
    if (src) face.m = src.m;
  });
  const inner = boxMesh(add(lo, [t, t, t]), sub(size, [2 * t, 2 * t, 2 * t]), 'Blockout');
  const base = outer.v.length;
  const out = { v: [...outer.v, ...inner.v], f: [...outer.f] };
  for (const face of inner.f) out.f.push({ v: [...face.v].reverse().map(i => i + base), m: face.m });
  return { mesh: out, thickness: t };
}

// A wall is a vertical face with a parallel back face inside the same mesh.
export function wallFrame(mesh, faceIndex) {
  const face = mesh.f[faceIndex];
  if (!face) return null;
  const n = faceNormal(mesh, face);
  if (Math.abs(n[2]) > 1e-3) return null;
  const u = [-n[1], n[0], 0]; // along the wall, right-handed seen from outside
  const pts = face.v.map(i => mesh.v[i]);
  const uRange = [Math.min(...pts.map(p => dot(p, u))), Math.max(...pts.map(p => dot(p, u)))];
  const zRange = [Math.min(...pts.map(p => p[2])), Math.max(...pts.map(p => p[2]))];
  const plane = dot(pts[0], n);
  // Nearest opposite-facing face behind this one whose extent overlaps.
  let back = null;
  mesh.f.forEach((g, gi) => {
    if (gi === faceIndex) return;
    const gn = faceNormal(mesh, g);
    if (dot(gn, n) > -0.999) return;
    const depth = plane - dot(mesh.v[g.v[0]], n);
    if (depth <= 1e-4) return;
    const gp = g.v.map(i => mesh.v[i]);
    const gu = [Math.min(...gp.map(p => dot(p, u))), Math.max(...gp.map(p => dot(p, u)))];
    const gz = [Math.min(...gp.map(p => p[2])), Math.max(...gp.map(p => p[2]))];
    const ou = [Math.max(uRange[0], gu[0]), Math.min(uRange[1], gu[1])];
    const oz = [Math.max(zRange[0], gz[0]), Math.min(zRange[1], gz[1])];
    if (ou[1] - ou[0] < 0.2 || oz[1] - oz[0] < 0.2) return;
    if (!back || depth < back.depth) back = { index: gi, depth, u: ou, z: oz };
  });
  if (!back) return null;
  return { n, u, plane, depth: back.depth, uRange: back.u, zRange: back.z, back: back.index };
}

// Point on the wall plane from (u, z).
export function wallPoint(frame, uu, z) {
  const base = mul(frame.n, frame.plane);
  return [base[0] + frame.u[0] * uu, base[1] + frame.u[1] * uu, z];
}

// Cut a rectangular hole through the wall. rect = { u0, u1, z0, z1 } in wall coordinates.
// Works on the front face and its back face; other geometry is untouched.
export function openWall(mesh, faceIndex, rect) {
  const frame = wallFrame(mesh, faceIndex);
  if (!frame) return null;
  const u0 = Math.max(rect.u0, frame.uRange[0] + 0.02), u1 = Math.min(rect.u1, frame.uRange[1] - 0.02);
  const z0 = Math.max(rect.z0, frame.zRange[0]), z1 = Math.min(rect.z1, frame.zRange[1] - 0.02);
  if (u1 - u0 < 0.1 || z1 - z0 < 0.1) return null;
  const m = clone(mesh);
  const frontMat = m.f[faceIndex].m, backMat = m.f[frame.back].m;
  const cut = (fi, plane, flip) => {
    const face = m.f[fi];
    const pts = face.v.map(i => m.v[i]);
    const fu = [Math.min(...pts.map(p => dot(p, frame.u))), Math.max(...pts.map(p => dot(p, frame.u)))];
    const fz = [Math.min(...pts.map(p => p[2])), Math.max(...pts.map(p => p[2]))];
    const us = [fu[0], u0, u1, fu[1]], zs = [fz[0], z0, z1, fz[1]];
    const at = (uu, z) => {
      const p = add(mul(frame.n, plane), [frame.u[0] * uu, frame.u[1] * uu, z]);
      m.v.push(p); return m.v.length - 1;
    };
    const grid = zs.map(z => us.map(uu => at(uu, z)));
    const faces = [];
    for (let r = 0; r < 3; r++) for (let c = 0; c < 3; c++) {
      if (r === 1 && c === 1) continue;
      if (us[c + 1] - us[c] < 1e-6 || zs[r + 1] - zs[r] < 1e-6) continue;
      let quad = [grid[r][c], grid[r][c + 1], grid[r + 1][c + 1], grid[r + 1][c]];
      if (flip) quad = quad.reverse();
      faces.push({ v: quad, m: face.m });
    }
    return { faces, grid };
  };
  const frontPlane = frame.plane, backPlane = frame.plane - frame.depth;
  const faceBottom = fi => Math.min(...m.f[fi].v.map(i => m.v[i][2]));
  // The hole reaches the ground when both wall faces end exactly at its bottom: then the cap face
  // under the wall gets the hole too and there is no threshold face.
  const toGround = z0 <= faceBottom(faceIndex) + 1e-6 && z0 <= faceBottom(frame.back) + 1e-6;
  const F = cut(faceIndex, frontPlane, false);
  const B = cut(frame.back, backPlane, true);
  const ring = g => [g[1][1], g[1][2], g[2][2], g[2][1]];
  const rf = ring(F.grid), rb = ring(B.grid);
  const tunnel = [];
  for (let i = 0; i < 4; i++) {
    const j = (i + 1) % 4;
    if (i === 0 && toGround) continue;
    tunnel.push({ v: [rf[j], rf[i], rb[i], rb[j]], m: frontMat });
  }
  let caps = [];
  const removed = new Set([faceIndex, frame.back]);
  if (toGround) {
    // Find the horizontal face at z0 spanning between the two wall planes and punch the door out of it.
    const capIndex = m.f.findIndex((g, gi) => !removed.has(gi) && Math.abs(faceNormal(m, g)[2]) > 0.999 &&
      g.v.every(i => Math.abs(m.v[i][2] - z0) < 1e-6) &&
      g.v.some(i => Math.abs(dot(m.v[i], frame.n) - frontPlane) < 1e-6) &&
      g.v.some(i => Math.abs(dot(m.v[i], frame.n) - backPlane) < 1e-6));
    if (capIndex < 0) return null;
    const cap = m.f[capIndex];
    const cu = cap.v.map(i => dot(m.v[i], frame.u));
    const [cu0, cu1] = [Math.min(...cu), Math.max(...cu)];
    const flip = faceNormal(m, cap)[2] < 0;
    const at = (uu, plane) => { m.v.push(add(mul(frame.n, plane), [frame.u[0] * uu, frame.u[1] * uu, z0])); return m.v.length - 1; };
    for (const [a, b2] of [[cu0, u0], [u1, cu1]]) {
      if (b2 - a < 1e-6) continue;
      let quad = [at(a, backPlane), at(b2, backPlane), at(b2, frontPlane), at(a, frontPlane)];
      const n = faceNormal(m, { v: quad });
      if ((n[2] < 0) !== flip) quad = quad.reverse();
      caps.push({ v: quad, m: cap.m });
    }
    removed.add(capIndex);
  }
  void backMat;
  m.f = m.f.filter((_, fi) => !removed.has(fi)).concat(F.faces, B.faces, tunnel, caps);
  const result = clean(m).mesh;
  return { mesh: tJunctions(result), door: z0 <= frame.zRange[0] + 1e-6 };
}

// Insert vertices that lie on the interior of an edge into that edge's faces.
export function tJunctions(mesh) {
  const m = clone(mesh);
  for (let pass = 0; pass < 3; pass++) {
    let changed = false;
    m.f = m.f.map(face => {
      const out = [];
      face.v.forEach((a, i) => {
        out.push(a);
        const b = face.v[(i + 1) % face.v.length];
        const pa = m.v[a], pb = m.v[b], d = sub(pb, pa);
        const l2 = dot(d, d);
        const onEdge = [];
        m.v.forEach((p, vi) => {
          if (vi === a || vi === b) return;
          const t = dot(sub(p, pa), d) / l2;
          if (t <= 1e-6 || t >= 1 - 1e-6) return;
          const q = add(pa, mul(d, t));
          if (Math.hypot(...sub(p, q)) < 1e-5) onEdge.push([t, vi]);
        });
        onEdge.sort((x, y) => x[0] - y[0]);
        for (const [, vi] of onEdge) if (!face.v.includes(vi)) { out.push(vi); changed = true; }
      });
      return { ...face, v: out };
    });
    if (!changed) break;
  }
  void topology;
  return m;
}
