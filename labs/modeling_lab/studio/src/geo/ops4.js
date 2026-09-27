// Sew: close the gap between two open borders by moving one border's vertices onto the other's and welding.
import { clean, clone, dist, edgeKey, edgeVerts, topology } from './mesh.js';

// Ordered loops of open (boundary) edges.
export function openLoops(mesh) {
  const topo = topology(mesh), next = new Map();
  mesh.f.forEach(face => face.v.forEach((a, i) => {
    const b = face.v[(i + 1) % face.v.length];
    if (topo.edgeFaces.get(edgeKey(a, b)).length === 1) next.set(b, a);
  }));
  const seen = new Set(), loops = [];
  for (const start of next.keys()) {
    if (seen.has(start)) continue;
    const loop = [];
    let cur = start;
    while (cur !== undefined && !seen.has(cur)) { seen.add(cur); loop.push(cur); cur = next.get(cur); }
    if (loop.length >= 2) loops.push(loop);
  }
  return loops;
}

const centroid = (m, loop) => loop.reduce((s, i) => s.map((x, k) => x + m.v[i][k] / loop.length), [0, 0, 0]);

// Sew two borders. If `edgeKeys` given, use the loops those edges belong to; otherwise the two closest loops.
export function sewBorders(mesh, edgeKeys) {
  const m = clone(mesh);
  let loops = openLoops(m);
  if (loops.length < 2) return { mesh, sel: none(), error: 'Sew needs two open borders' };
  if (edgeKeys?.length) {
    const vs = new Set(edgeKeys.flatMap(edgeVerts));
    const picked = loops.filter(l => l.some(v => vs.has(v)));
    if (picked.length >= 2) loops = picked;
  }
  // Closest pair of loops by centroid distance.
  let best = null;
  for (let i = 0; i < loops.length; i++) for (let j = i + 1; j < loops.length; j++) {
    const d = dist(centroid(m, loops[i]), centroid(m, loops[j]));
    if (!best || d < best.d) best = { d, a: loops[i], b: loops[j] };
  }
  let { a, b } = best;
  if (a.length !== b.length) return { mesh, sel: none(), error: `Borders have different vertex counts (${a.length} vs ${b.length})` };
  // Borders face each other, so one must be walked in reverse. Pick the rotation + direction with least travel.
  const n = a.length;
  let pick = null;
  for (const dir of [1, -1]) for (let k = 0; k < n; k++) {
    let cost = 0;
    for (let i = 0; i < n; i++) cost += dist(m.v[a[i]], m.v[b[(k + dir * i + n * 2) % n]]);
    if (!pick || cost < pick.cost) pick = { cost, dir, k };
  }
  for (let i = 0; i < n; i++) {
    const va = a[i], vb = b[(pick.k + pick.dir * i + n * 2) % n];
    const mid = m.v[va].map((x, t) => (x + m.v[vb][t]) / 2);
    m.v[va] = [...mid]; m.v[vb] = [...mid];
  }
  const r = clean(m, 1e-5);
  return { mesh: r.mesh, sel: none(), moved: pick.cost };
}

const none = () => ({ verts: new Set(), edges: new Set(), faces: new Set() });
