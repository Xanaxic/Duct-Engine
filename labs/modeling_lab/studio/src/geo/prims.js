// Parametric primitives for level blocking. All meshes are local, pivot at bottom-center, outward CCW faces.
import { add, clean, emptyMesh } from './mesh.js';

function pushFace(m, pts, mat = 'Blockout') {
  const ids = pts.map(p => { m.v.push(p); return m.v.length - 1; });
  m.f.push({ v: ids, m: mat });
}
const done = m => clean(m).mesh;

// Extrude a 2D polygon in XZ (profile, CCW seen from -Y) along Y by depth. Used by stairs, ramps, arches.
function extrudeProfile(profile, depth, y0 = -depth / 2) {
  const m = emptyMesh();
  const front = profile.map(([x, z]) => [x, y0, z]), back = profile.map(([x, z]) => [x, y0 + depth, z]);
  pushFace(m, front.slice().reverse().reverse()); // front (faces -Y): profile is CCW seen from -Y
  pushFace(m, back.slice().reverse());
  for (let i = 0; i < profile.length; i++) {
    const j = (i + 1) % profile.length;
    pushFace(m, [front[j], front[i], back[i], back[j]]);
  }
  return done(m);
}

export function box(w, d, h) {
  const m = emptyMesh();
  const x = w / 2, y = d / 2;
  const P = [[-x, -y, 0], [x, -y, 0], [x, y, 0], [-x, y, 0], [-x, -y, h], [x, -y, h], [x, y, h], [-x, y, h]];
  for (const f of [[3, 2, 1, 0], [4, 5, 6, 7], [0, 1, 5, 4], [1, 2, 6, 5], [2, 3, 7, 6], [3, 0, 4, 7]]) pushFace(m, f.map(i => P[i]));
  return done(m);
}

export function plane(w, d) {
  const m = emptyMesh();
  pushFace(m, [[-w / 2, -d / 2, 0], [w / 2, -d / 2, 0], [w / 2, d / 2, 0], [-w / 2, d / 2, 0]]);
  return m;
}

// Wedge / ramp: rises along +Y (the slope faces -Y... the high side is at +Y).
export function wedge(w, d, h) {
  // Profile in YZ, extruded along X.
  const m = emptyMesh();
  const x = w / 2, y = d / 2;
  const L = [[-x, -y, 0], [-x, y, 0], [-x, y, h]], R = L.map(p => [x, p[1], p[2]]);
  pushFace(m, [L[0], L[2], L[1]]);
  pushFace(m, [R[0], R[1], R[2]]);
  pushFace(m, [L[0], L[1], R[1], R[0]]); // bottom
  pushFace(m, [L[1], L[2], R[2], R[1]]); // back
  pushFace(m, [L[0], R[0], R[2], L[2]]); // slope
  return fixWinding(done(m));
}

// Stairs: solid staircase rising along +Y, `steps` treads.
export function stairs(w, d, h, steps = 8) {
  const run = d / steps, rise = h / steps;
  // Profile in (y, z), CCW seen from +X.
  const prof = [[-d / 2, 0]];
  for (let i = 0; i < steps; i++) {
    const y = -d / 2 + i * run;
    prof.push([y, (i + 1) * rise], [y + run, (i + 1) * rise]);
  }
  prof.push([d / 2, 0]);
  const m = emptyMesh();
  const L = prof.map(([y, z]) => [-w / 2, y, z]), R = prof.map(([y, z]) => [w / 2, y, z]);
  pushFace(m, L.slice().reverse()); // left side faces -X
  pushFace(m, R);
  for (let i = 0; i < prof.length; i++) {
    const j = (i + 1) % prof.length;
    pushFace(m, [L[i], L[j], R[j], R[i]]);
  }
  return fixWinding(done(m));
}

// Arch: a wall with a round-top opening. Built from quads (legs + crown wedges) so every face is convex,
// then extruded along Y by thickness `d`.
export function arch(w, d, h, thick = 0.4, seg = 12) {
  const r = Math.max(0.1, (w - 2 * thick) / 2);
  const spring = Math.max(0.1, Math.min(h - thick - r, h - 0.2));
  const top = spring + r + Math.max(0.05, h - spring - r);
  // Inner curve from left springing point over the top to the right one; matching outer points on the frame.
  const inner = [], outer = [];
  for (let i = 0; i <= seg; i++) {
    const a = Math.PI - (i / seg) * Math.PI;
    const c = [Math.cos(a) * r, spring + Math.sin(a) * r];
    inner.push(c);
    // Ray from the arch centre through c, clipped to the outer frame [-w/2, w/2] x [spring, top].
    const dx = Math.cos(a), dz = Math.sin(a);
    const tx = Math.abs(dx) > 1e-9 ? (w / 2) / Math.abs(dx) : Infinity;
    const tz = dz > 1e-9 ? (top - spring) / dz : Infinity;
    const t = Math.min(tx, tz);
    outer.push([Math.max(-w / 2, Math.min(w / 2, dx * t)), Math.min(top, spring + dz * t)]);
  }
  const m = emptyMesh();
  const quads = [
    [[-w / 2, 0], [-r, 0], [-r, spring], [-w / 2, spring]],
    [[r, 0], [w / 2, 0], [w / 2, spring], [r, spring]],
  ];
  for (let i = 0; i < seg; i++) quads.push([inner[i], outer[i], outer[i + 1], inner[i + 1]]);
  // Corner fillers where the outer ray jumps from the side onto the top edge.
  for (let i = 0; i < seg; i++) {
    const o0 = outer[i], o1 = outer[i + 1];
    if (o0[0] === -w / 2 && o1[1] === top && o0[1] !== top) quads.push([o0, [-w / 2, top], o1]);
    if (o0[1] === top && o1[0] === w / 2 && o1[1] !== top) quads.push([o0, [w / 2, top], o1]);
  }
  const y0 = -d / 2, y1 = d / 2;
  for (const q of quads) {
    pushFace(m, q.map(([x, z]) => [x, y0, z]));
    pushFace(m, q.map(([x, z]) => [x, y1, z]).reverse());
  }
  // Side strips: walk the full outline (outer frame + inner opening) once and extrude each edge.
  const outline = [[-w / 2, 0], [-r, 0], ...inner.map(p => p), [r, 0], [w / 2, 0], [w / 2, top], [-w / 2, top]];
  // inner goes from (-r, spring) to (r, spring); legs connect (-r,0)->(-r,spring) and (r,spring)->(r,0).
  for (let i = 0; i < outline.length; i++) {
    const a = outline[i], b = outline[(i + 1) % outline.length];
    if (Math.hypot(a[0] - b[0], a[1] - b[1]) < 1e-9) continue;
    pushFace(m, [[a[0], y0, a[1]], [a[0], y1, a[1]], [b[0], y1, b[1]], [b[0], y0, b[1]]]);
  }
  return fixWinding(tJoin(done(m)));
}

// Weld collinear points into neighbouring edges so the frame faces meet the side strips without T-junctions.
function tJoin(m) {
  for (let pass = 0; pass < 2; pass++) {
    m.f = m.f.map(face => {
      const out = [];
      face.v.forEach((a, i) => {
        out.push(a);
        const b = face.v[(i + 1) % face.v.length], pa = m.v[a], pb = m.v[b];
        const d = [pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2]], l2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        const on = [];
        m.v.forEach((p, vi) => {
          if (vi === a || vi === b || face.v.includes(vi)) return;
          const t = ((p[0] - pa[0]) * d[0] + (p[1] - pa[1]) * d[1] + (p[2] - pa[2]) * d[2]) / l2;
          if (t <= 1e-6 || t >= 1 - 1e-6) return;
          const q = [pa[0] + d[0] * t, pa[1] + d[1] * t, pa[2] + d[2] * t];
          if (Math.hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]) < 1e-6) on.push([t, vi]);
        });
        on.sort((x, y) => x[0] - y[0]).forEach(([, vi]) => out.push(vi));
      });
      return { ...face, v: out };
    });
  }
  return m;
}

export function cylinder(r, h, seg = 16) {
  const m = emptyMesh();
  const bot = [], top = [];
  for (let i = 0; i < seg; i++) { const a = i / seg * Math.PI * 2; bot.push([Math.cos(a) * r, Math.sin(a) * r, 0]); top.push([Math.cos(a) * r, Math.sin(a) * r, h]); }
  pushFace(m, bot.slice().reverse()); pushFace(m, top);
  for (let i = 0; i < seg; i++) { const j = (i + 1) % seg; pushFace(m, [bot[i], bot[j], top[j], top[i]]); }
  return fixWinding(done(m));
}

// Pipe / tube: cylinder with a hole.
export function pipe(r, h, wall = 0.1, seg = 16) {
  const m = emptyMesh();
  const ri = Math.max(0.01, r - wall);
  const ring = (rad, z) => [...Array(seg)].map((_, i) => { const a = i / seg * Math.PI * 2; return [Math.cos(a) * rad, Math.sin(a) * rad, z]; });
  const ob = ring(r, 0), ot = ring(r, h), ib = ring(ri, 0), it = ring(ri, h);
  for (let i = 0; i < seg; i++) {
    const j = (i + 1) % seg;
    pushFace(m, [ob[i], ob[j], ot[j], ot[i]]);
    pushFace(m, [ib[j], ib[i], it[i], it[j]]);
    pushFace(m, [ot[i], ot[j], it[j], it[i]]);
    pushFace(m, [ob[j], ob[i], ib[i], ib[j]]);
  }
  return fixWinding(done(m));
}

export function sphere(r, seg = 16) {
  const m = emptyMesh(), rings = Math.max(4, Math.round(seg / 2));
  const P = (i, j) => { const t = i / rings * Math.PI, p = j / seg * Math.PI * 2; return [Math.sin(t) * Math.cos(p) * r, Math.sin(t) * Math.sin(p) * r, r - Math.cos(t) * r]; };
  for (let i = 0; i < rings; i++) for (let j = 0; j < seg; j++) {
    const a = P(i, j), b = P(i, j + 1), c = P(i + 1, j + 1), d = P(i + 1, j);
    if (i === 0) pushFace(m, [a, d, c]); else if (i === rings - 1) pushFace(m, [a, d, b]); else pushFace(m, [a, d, c, b]);
  }
  return fixWinding(done(m));
}

// Make every face wind outward using ray parity: a point just in front of a correctly wound face is outside the
// solid, so a ray from it crosses the surface an even number of times. Works for concave shapes (stairs, arches),
// unlike the centroid test.
import { triangulateFace } from './triangulate.js';
function fixWinding(m) {
  const tris = [];
  m.f.forEach(f => { for (const t of triangulateFace(m, f)) tris.push(t.map(i => m.v[i])); });
  const dirs = [[0.1234, 0.4567, 0.8813], [-0.6712, 0.2231, 0.7069], [0.3317, -0.8894, 0.3144]].map(d => { const l = Math.hypot(...d); return d.map(x => x / l); });
  const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
  const crs = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
  const dt = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
  const hits = (o, d) => {
    let k = 0;
    for (const [a, b, c] of tris) {
      const e1 = sub(b, a), e2 = sub(c, a), h = crs(d, e2), det = dt(e1, h);
      if (Math.abs(det) < 1e-12) continue;
      const s0 = sub(o, a), u = dt(s0, h) / det; if (u < 0 || u > 1) continue;
      const q = crs(s0, e1), v = dt(d, q) / det; if (v < 0 || u + v > 1) continue;
      if (dt(e2, q) / det > 1e-7) k++;
    }
    return k;
  };
  for (const f of m.f) {
    const pts = f.v.map(i => m.v[i]);
    const c = pts.reduce((s0, p) => add(s0, p), [0, 0, 0]).map(x => x / pts.length);
    let n = [0, 0, 0];
    for (let i = 0; i < pts.length; i++) {
      const a = pts[i], b = pts[(i + 1) % pts.length];
      n = [n[0] + (a[1] - b[1]) * (a[2] + b[2]), n[1] + (a[2] - b[2]) * (a[0] + b[0]), n[2] + (a[0] - b[0]) * (a[1] + b[1])];
    }
    const l = Math.hypot(...n) || 1; n = n.map(x => x / l);
    const probe = add(c, n.map(x => x * 1e-4));
    // Majority vote over three directions guards against grazing hits.
    const odd = dirs.filter(d => hits(probe, d) % 2 === 1).length;
    if (odd >= 2) f.v.reverse();
  }
  return m;
}

export { extrudeProfile };
