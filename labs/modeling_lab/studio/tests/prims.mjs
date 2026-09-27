import assert from 'node:assert/strict';
import { validate, isClosed, faceNormal, faceCenter, dot, sub } from '../src/geo/mesh.js';
import * as P from '../src/geo/prims.js';
let failed = 0;
// Outward check via signed volume (divergence theorem): positive for a closed, outward-wound shell.
const volume = m => m.f.reduce((s, f) => {
  const [a, ...rest] = f.v.map(i => m.v[i]);
  let v = 0;
  for (let k = 0; k < rest.length - 1; k++) { const b = rest[k], c = rest[k + 1]; v += (a[0] * (b[1] * c[2] - b[2] * c[1]) - a[1] * (b[0] * c[2] - b[2] * c[0]) + a[2] * (b[0] * c[1] - b[1] * c[0])) / 6; }
  return s + v;
}, 0);
const cases = {
  box: () => P.box(2, 3, 1.5), wedge: () => P.wedge(2, 4, 1.2), stairs: () => P.stairs(1.2, 3.2, 1.6, 8),
  arch: () => P.arch(3, 0.4, 3, 0.4, 12), cylinder: () => P.cylinder(1, 2, 16), pipe: () => P.pipe(1, 2, 0.15, 16),
  sphere: () => P.sphere(1, 16),
};
for (const [name, make] of Object.entries(cases)) {
  try {
    const m = make();
    assert.equal(validate(m), '', validate(m));
    assert.ok(isClosed(m), 'open');
    const vol = volume(m);
    assert.ok(vol > 0, `inward (volume ${vol.toFixed(3)})`);
    console.log('PASS', name.padEnd(9), `${m.f.length} faces, volume ${vol.toFixed(3)}`);
  } catch (e) { failed++; console.log('FAIL', name, '-', e.message); }
}
process.exitCode = failed ? 1 : 0;
// Per-face outward check (ray parity), catches concave shapes the volume test misses.
import { triangulate } from '../src/geo/triangulate.js';
import { add, cross, dot as dt, mul, norm } from '../src/geo/mesh.js';
for (const [name, make] of Object.entries(cases)) {
  const m = make(), tri = triangulate(m).map(({ t }) => t.map(i => m.v[i]));
  const hit = (o, d) => { let k = 0; for (const [a, b, c] of tri) { const e1 = sub(b, a), e2 = sub(c, a), h = cross(d, e2), det = dt(e1, h); if (Math.abs(det) < 1e-12) continue; const s0 = sub(o, a), u = dt(s0, h) / det; if (u < 0 || u > 1) continue; const q = cross(s0, e1), v = dt(d, q) / det; if (v < 0 || u + v > 1) continue; if (dt(e2, q) / det > 1e-7) k++; } return k; };
  const d = norm([0.2137, 0.5311, 0.8197]);
  const bad = m.f.filter(f => hit(add(faceCenter(m, f), mul(faceNormal(m, f), 1e-4)), d) % 2 === 1).length;
  if (bad) { failed++; console.log('FAIL', name, 'inward faces', bad); } else console.log('PASS', name.padEnd(9), 'all faces outward');
}
process.exitCode = failed ? 1 : 0;
