// Terrain / soft-selection sculpting (Hammer displacement style): raise, lower, smooth, flatten, noise.
// Falloff: full strength inside the inner radius, smooth fade to zero at the outer radius.
import { add, dot, faceNormal, mul, norm, sub, topology } from './mesh.js';

export function falloff(d, inner, outer) {
  if (d <= inner) return 1;
  if (d >= outer) return 0;
  const t = (d - inner) / Math.max(1e-9, outer - inner);
  return 1 - t * t * (3 - 2 * t); // smoothstep
}

export function vertexNormals(mesh) {
  const n = mesh.v.map(() => [0, 0, 0]);
  for (const f of mesh.f) { const fn = faceNormal(mesh, f); for (const i of f.v) n[i] = add(n[i], fn); }
  return n.map(v => { const l = Math.hypot(...v); return l > 1e-9 ? mul(v, 1 / l) : [0, 0, 1]; });
}

function neighbours(mesh) {
  const t = topology(mesh);
  return mesh.v.map((_, i) => [...(t.vertEdges.get(i) || [])].map(k => k.split(':').map(Number).find(x => x !== i)));
}

// Deterministic value noise so repeated dabs are stable.
function hash(x, y, z) { const s = Math.sin(x * 127.1 + y * 311.7 + z * 74.7) * 43758.5453; return s - Math.floor(s); }
function noise3(p) {
  const i = p.map(Math.floor), f = p.map((x, k) => x - i[k]), u = f.map(x => x * x * (3 - 2 * x));
  let v = 0;
  for (let dx = 0; dx < 2; dx++) for (let dy = 0; dy < 2; dy++) for (let dz = 0; dz < 2; dz++) {
    const w = (dx ? u[0] : 1 - u[0]) * (dy ? u[1] : 1 - u[1]) * (dz ? u[2] : 1 - u[2]);
    v += w * hash(i[0] + dx, i[1] + dy, i[2] + dz);
  }
  return v * 2 - 1;
}

// One brush dab in LOCAL space. center: local point, brush: { mode, inner, outer, strength, up, lock }
// lock: optional Set of vertex indices that must not move (edges of an open terrain stay pinned if requested).
// Returns a new vertex array (faces unchanged), so it is cheap to apply per mouse move.
export function dab(mesh, center, brush, ctx = {}) {
  const { mode, inner, outer, strength } = brush;
  const up = norm(brush.up || [0, 0, 1]);
  const V = mesh.v, out = V.map(p => [...p]);
  const hits = [];
  for (let i = 0; i < V.length; i++) {
    if (brush.lock?.has(i)) continue;
    // Terrain brushes measure distance across the ground (ignore height), so a tall spike stays inside its own dab.
    const planar = brush.planar ?? true;
    const d = Math.hypot(...sub(V[i], center).map((x, k) => planar && k === 2 ? 0 : x));
    const w = falloff(d, inner, outer);
    if (w > 0) hits.push([i, w]);
  }
  if (!hits.length) return { v: out, touched: 0 };
  const normals = mode === 'raise' || mode === 'lower' || mode === 'noise' ? (ctx.normals || vertexNormals(mesh)) : null;
  if (mode === 'raise' || mode === 'lower') {
    const s = mode === 'raise' ? 1 : -1;
    for (const [i, w] of hits) {
      const dir = brush.alongNormal ? normals[i] : up;
      out[i] = add(V[i], mul(dir, s * strength * w));
    }
  } else if (mode === 'smooth') {
    const nb = ctx.neighbours || neighbours(mesh);
    for (const [i, w] of hits) {
      const ns = nb[i];
      if (!ns.length) continue;
      const avg = mul(ns.reduce((acc, j) => add(acc, V[j]), [0, 0, 0]), 1 / ns.length);
      out[i] = add(V[i], mul(sub(avg, V[i]), Math.min(1, strength * 4) * w));
    }
  } else if (mode === 'flatten') {
    // Plane through the weighted average of the brushed vertices, facing `up`.
    let wsum = 0, h = 0;
    for (const [i, w] of hits) { h += dot(V[i], up) * w; wsum += w; }
    h /= wsum;
    const target = brush.height ?? h;
    for (const [i, w] of hits) {
      const cur = dot(V[i], up);
      out[i] = add(V[i], mul(up, (target - cur) * Math.min(1, strength * 4) * w));
    }
  } else if (mode === 'noise') {
    const sc = brush.scale || 1.2;
    for (const [i, w] of hits) {
      const n = noise3(mul(V[i], 1 / sc));
      out[i] = add(V[i], mul(up, n * strength * w));
    }
  }
  return { v: out, touched: hits.length };
}

// Build a terrain patch: a subdivided plane, divisions per side.
export function terrainGrid(w, d, div, m = 'Blockout') {
  const mesh = { v: [], f: [] };
  for (let j = 0; j <= div; j++) for (let i = 0; i <= div; i++) mesh.v.push([-w / 2 + (w * i) / div, -d / 2 + (d * j) / div, 0]);
  const at = (i, j) => j * (div + 1) + i;
  for (let j = 0; j < div; j++) for (let i = 0; i < div; i++) mesh.f.push({ v: [at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)], m });
  return mesh;
}

export { neighbours };
