// Picking. Objects/faces by raycast; vertices/edges in screen space with occlusion (unless X-ray).
import * as THREE from 'three';
import { edgeVerts, allEdges, faceCenter, topology } from '../geo/mesh.js';
import { editObjects, toWorld, worldVerts } from '../doc.js';

const ray = new THREE.Raycaster();
const ndc = new THREE.Vector2();

export class Picker {
  constructor(app) { this.app = app; }

  get cam() { return this.app.r.camera; }
  get rect() { return this.app.r.canvas.getBoundingClientRect(); }

  rayAt(x, y) {
    const r = this.rect;
    ndc.set((x - r.left) / r.width * 2 - 1, -(y - r.top) / r.height * 2 + 1);
    ray.setFromCamera(ndc, this.cam);
    return ray;
  }

  // Screen position (client px) of a world point, plus camera depth.
  screen(p) {
    const v = new THREE.Vector3(...p).project(this.cam);
    const r = this.rect;
    return { x: r.left + (v.x + 1) / 2 * r.width, y: r.top + (1 - v.y) / 2 * r.height, z: v.z, front: v.z < 1 && v.z > -1 };
  }

  solids() { return this.app.draw.solids.filter(m => m.visible && !m.userData.ghost); }

  // First face hit: { id, fi, point, dist }
  face(x, y, objectsOnly = null) {
    const hits = this.rayAt(x, y).intersectObjects(this.solids(), false)
      .filter(h => !objectsOnly || objectsOnly.includes(h.object.userData.id));
    const h = hits[0];
    if (!h) return null;
    return { id: h.object.userData.id, fi: h.object.userData.faceOf[h.faceIndex / 1 | 0] ?? h.object.userData.faceOf[Math.floor(h.faceIndex)],
      point: h.point.toArray(), dist: h.distance };
  }

  object(x, y) { const h = this.face(x, y); return h ? h.id : null; }

  visible(p) {
    if (this.app.state.view.xray) return true;
    const eye = this.cam.position;
    const target = new THREE.Vector3(...p);
    const dir = target.clone().sub(eye);
    const len = dir.length();
    ray.set(eye, dir.normalize());
    ray.far = len - 1e-3 * Math.max(1, len);
    const hit = ray.intersectObjects(this.solids(), false)[0];
    ray.far = Infinity;
    return !hit;
  }

  // Nearest component of the current mode under the cursor.
  component(x, y) {
    const st = this.app.state;
    const objs = editObjects(st);
    if (!objs.length) return null;
    if (st.comp === 'face') {
      const h = this.face(x, y, st.view.xray ? null : null);
      if (!h || !objs.some(o => o.id === h.id)) return null;
      return { kind: 'face', id: h.id, index: h.fi };
    }
    let best = null;
    for (const o of objs) {
      const W = worldVerts(o);
      if (st.comp === 'vert') {
        W.forEach((p, i) => {
          const s = this.screen(p);
          if (!s.front) return;
          const d = Math.hypot(s.x - x, s.y - y);
          if (d < 14 && (!best || d < best.d) && this.visible(p)) best = { kind: 'vert', id: o.id, index: i, d };
        });
      } else {
        for (const key of allEdges(o.mesh)) {
          const [a, b] = edgeVerts(key);
          const sa = this.screen(W[a]), sb = this.screen(W[b]);
          if (!sa.front || !sb.front) continue;
          const dx = sb.x - sa.x, dy = sb.y - sa.y;
          const t = Math.max(0, Math.min(1, ((x - sa.x) * dx + (y - sa.y) * dy) / (dx * dx + dy * dy || 1)));
          const d = Math.hypot(sa.x + t * dx - x, sa.y + t * dy - y);
          if (d >= 11 || (best && d >= best.d)) continue;
          const p = W[a].map((c, k) => c + (W[b][k] - c) * t);
          if (this.visible(p)) best = { kind: 'edge', id: o.id, key, d };
        }
      }
    }
    return best;
  }

  // Pick a specific component kind regardless of the current mode (loop cut always wants edges).
  componentOfKind(x, y, kind) {
    const st = this.app.state;
    const saved = st.comp;
    st.comp = kind;
    try { return this.component(x, y); } finally { st.comp = saved; }
  }

  // Box select: components (or objects) whose screen positions fall inside the rectangle.
  box(x0, y0, x1, y1) {
    const st = this.app.state;
    const lo = [Math.min(x0, x1), Math.min(y0, y1)], hi = [Math.max(x0, x1), Math.max(y0, y1)];
    const inside = p => { const s = this.screen(p); return s.front && s.x >= lo[0] && s.x <= hi[0] && s.y >= lo[1] && s.y <= hi[1]; };
    if (st.level === 'object') {
      return st.objects.filter(o => !o.hidden && this.app.draw.isVisible(o) && worldVerts(o).some(inside)).map(o => o.id);
    }
    const out = [];
    for (const o of editObjects(st)) {
      const W = worldVerts(o);
      const vis = W.map(p => inside(p) && this.visible(p));
      if (st.comp === 'vert') vis.forEach((ok, i) => ok && out.push({ kind: 'vert', id: o.id, index: i }));
      if (st.comp === 'edge') for (const key of allEdges(o.mesh)) {
        const [a, b] = edgeVerts(key);
        if (vis[a] && vis[b]) out.push({ kind: 'edge', id: o.id, key });
      }
      if (st.comp === 'face') o.mesh.f.forEach((f, fi) => {
        const c = toWorld(o, faceCenter(o.mesh, f));
        if (f.v.every(i => vis[i]) || (inside(c) && this.visible(c) && f.v.some(i => vis[i]))) out.push({ kind: 'face', id: o.id, index: fi });
      });
    }
    void topology;
    return out;
  }

  // Ground point (z = 0) under the cursor.
  ground(x, y, z = 0) {
    const p = this.rayAt(x, y).ray.intersectPlane(new THREE.Plane(new THREE.Vector3(0, 0, 1), -z), new THREE.Vector3());
    return p ? p.toArray() : null;
  }

  plane(x, y, normal, point) {
    const pl = new THREE.Plane().setFromNormalAndCoplanarPoint(new THREE.Vector3(...normal), new THREE.Vector3(...point));
    const p = this.rayAt(x, y).ray.intersectPlane(pl, new THREE.Vector3());
    return p ? p.toArray() : null;
  }

  // Closest point on an infinite line (origin, dir) to the cursor ray; returns the line parameter.
  lineParam(x, y, origin, dir) {
    const r = this.rayAt(x, y).ray;
    const d1 = new THREE.Vector3(...dir).normalize(), d2 = r.direction;
    const w = new THREE.Vector3(...origin).sub(r.origin);
    const a = d1.dot(d1), b = d1.dot(d2), c = d2.dot(d2), d = d1.dot(w), e = d2.dot(w);
    const den = a * c - b * b;
    if (Math.abs(den) < 1e-6) return null;
    return (b * e - c * d) / den;
  }
}
