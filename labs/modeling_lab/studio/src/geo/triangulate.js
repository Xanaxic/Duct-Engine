// Deterministic ear clipping (D52). Projects each polygon onto its dominant plane, clips ears in index
// order, and falls back to a fan when numerically stuck so a result is always produced.
import { faceNormal } from './mesh.js';

function project(points, normal) {
  const ax = Math.abs(normal[0]), ay = Math.abs(normal[1]), az = Math.abs(normal[2]);
  // Drop the dominant axis; flip to keep the 2D winding CCW.
  if (az >= ax && az >= ay) return points.map(p => normal[2] >= 0 ? [p[0], p[1]] : [p[1], p[0]]);
  if (ax >= ay) return points.map(p => normal[0] >= 0 ? [p[1], p[2]] : [p[2], p[1]]);
  return points.map(p => normal[1] >= 0 ? [p[2], p[0]] : [p[0], p[2]]);
}

const area2 = (a, b, c) => (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);

function inside(p, a, b, c) {
  const d1 = area2(p, a, b), d2 = area2(p, b, c), d3 = area2(p, c, a);
  const neg = d1 < -1e-12 || d2 < -1e-12 || d3 < -1e-12;
  const pos = d1 > 1e-12 || d2 > 1e-12 || d3 > 1e-12;
  return !(neg && pos);
}

// Returns triangles as triples of mesh vertex indices.
export function triangulateFace(mesh, face) {
  const ids = face.v;
  if (ids.length === 3) return [[...ids]];
  const pts = project(ids.map(i => mesh.v[i]), faceNormal(mesh, face));
  const ring = ids.map((_, i) => i);
  const tris = [];
  let guard = 0;
  while (ring.length > 3 && guard++ < 10000) {
    let clipped = false;
    for (let k = 0; k < ring.length; k++) {
      const i0 = ring[(k + ring.length - 1) % ring.length], i1 = ring[k], i2 = ring[(k + 1) % ring.length];
      const a = pts[i0], b = pts[i1], c = pts[i2];
      if (area2(a, b, c) <= 1e-12) continue; // reflex or collinear
      let blocked = false;
      for (const j of ring) {
        if (j === i0 || j === i1 || j === i2) continue;
        if (inside(pts[j], a, b, c)) { blocked = true; break; }
      }
      if (blocked) continue;
      tris.push([ids[i0], ids[i1], ids[i2]]);
      ring.splice(k, 1);
      clipped = true;
      break;
    }
    if (!clipped) break;
  }
  if (ring.length === 3) tris.push(ring.map(i => ids[i]));
  else if (ring.length > 3) for (let k = 1; k < ring.length - 1; k++) tris.push([ids[ring[0]], ids[ring[k]], ids[ring[k + 1]]]);
  return tris;
}

export function triangulate(mesh) {
  const out = [];
  mesh.f.forEach((face, fi) => { for (const t of triangulateFace(mesh, face)) out.push({ t, fi }); });
  return out;
}
