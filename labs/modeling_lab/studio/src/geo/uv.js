// Per-face UV mapping. A face may carry face.uv = { mode, scale:[u,v], offset:[u,v], rot (deg) }.
// Modes: 'world' (planar by dominant world axis, the default, Hammer-like), 'align' (face plane, keeps density),
// 'fit' (stretch once over the face bounds). UVs are computed from world positions at draw time.
import { cross, dot, faceNormal, norm, sub } from './mesh.js';
import { hotspotUV } from './hotspot.js';

export const DEFAULT_UV = { mode: 'world', scale: [1, 1], offset: [0, 0], rot: 0 };

function basis(n, mode) {
  if (mode === 'world') {
    const ax = Math.abs(n[0]), ay = Math.abs(n[1]), az = Math.abs(n[2]);
    if (az >= ax && az >= ay) return [[1, 0, 0], [0, 1, 0]];
    if (ax >= ay) return [[0, 1, 0], [0, 0, 1]];
    return [[1, 0, 0], [0, 0, 1]];
  }
  // Face plane: U along the horizontal edge direction when possible, V completes the frame.
  const up = Math.abs(n[2]) > 0.95 ? [0, 1, 0] : [0, 0, 1];
  const u = norm(cross(up, n)), v = norm(cross(n, u));
  return [u, v];
}

// UVs for the face's vertices (world points `W` optional; defaults to mesh local points).
export function uvFor(mesh, face, spec = DEFAULT_UV, W = mesh.v, baseScale = 1) {
  const s = { ...DEFAULT_UV, ...spec };
  if (s.mode === 'hotspot') return hotspotUV(W, face).uv;
  const n = faceNormal({ v: W }, face);
  const [bu, bv] = basis(n, s.mode);
  let uv = face.v.map(i => [dot(W[i], bu), dot(W[i], bv)]);
  if (s.mode === 'fit') {
    const us = uv.map(p => p[0]), vs = uv.map(p => p[1]);
    const u0 = Math.min(...us), v0 = Math.min(...vs), du = Math.max(...us) - u0 || 1, dv = Math.max(...vs) - v0 || 1;
    uv = uv.map(([u, v]) => [(u - u0) / du, (v - v0) / dv]);
  } else uv = uv.map(([u, v]) => [u * baseScale, v * baseScale]);
  const r = s.rot * Math.PI / 180, c = Math.cos(r), sn = Math.sin(r);
  return uv.map(([u, v]) => {
    const ru = u * c - v * sn, rv = u * sn + v * c;
    return [ru / s.scale[0] + s.offset[0], rv / s.scale[1] + s.offset[1]];
  });
}

// Set UV settings on faces (partial settings merge into the existing ones).
export function applyUV(mesh, faceIds, patch) {
  const m = { v: mesh.v, f: mesh.f.map(f => ({ ...f })) };
  for (const fi of faceIds) if (m.f[fi]) m.f[fi].uv = { ...DEFAULT_UV, ...(m.f[fi].uv || {}), ...patch };
  return m;
}

void sub;
