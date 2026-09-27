// Modal transform shared by G/R/S and gizmo drags, in both levels.
// Object level transforms objects (pos/rot/scl); Edit level transforms selected vertices.
import * as THREE from 'three';
import { clone } from '../geo/mesh.js';
import { clean, dot, faceArea, faceNormal } from '../geo/mesh.js';
import { selectedVertexGroups, selectionCenter, selectionPoints, toLocal, toWorld, worldVerts } from '../doc.js';
import { falloff } from '../geo/sculpt.js';
import { setPivot } from './objectops.js';

const AX = { x: new THREE.Vector3(1, 0, 0), y: new THREE.Vector3(0, 1, 0), z: new THREE.Vector3(0, 0, 1) };
const NAME = { move: 'Move', rotate: 'Rotate', scale: 'Scale' };

export class Transform {
  constructor(app) { this.app = app; this.m = null; }

  get active() { return Boolean(this.m); }

  begin(kind, x, y, handle = null) {
    const app = this.app, st = app.state;
    const center = selectionCenter(st, app.cursor);
    if (!center) { app.flash(`${NAME[kind]} · nothing selected`); return false; }
    const s = app.pick.screen(center);
    this.m = {
      kind, before: clone(st), center: new THREE.Vector3(...center), start: { x, y }, last: { x, y },
      cs: { x: s.x, y: s.y }, axis: null, plane: false, local: false, typed: '', handle,
      gizmo: Boolean(handle), value: null,
    };
    if (handle?.kind === 'axis' || handle?.kind === 'ring') { this.m.axis = handle.axis; this.m.local = st.view.space === 'local'; }
    if (handle?.kind === 'plane') { this.m.axis = handle.axis; this.m.plane = true; this.m.local = st.view.space === 'local'; }
    const sr = Math.hypot(x - s.x, y - s.y);
    this.m.r0 = sr;
    // Vertex snap base: the selected point nearest the cursor when the move starts (Blender "Closest").
    let best = null;
    for (const p of selectionPoints(st)) { const q = app.pick.screen(p); const d = Math.hypot(q.x - x, q.y - y); if (!best || d < best.d) best = { d, p }; }
    this.m.snapBase = best?.p || center;
    app.hover = null;
    this.update(x, y);
    return true;
  }

  axisVec() {
    const m = this.m;
    if (!m.axis) return null;
    const v = AX[m.axis].clone();
    if (m.local) {
      const o = this.app.state.objects.find(x => x.id === this.app.state.sel[this.app.state.sel.length - 1]);
      if (o) v.applyEuler(new THREE.Euler(...o.rot.map(d => d * Math.PI / 180), 'XYZ'));
    }
    return v.normalize();
  }

  // World-space drag vector for move.
  moveDelta(x, y) {
    const m = this.m, cam = this.app.r.camera, pick = this.app.pick;
    const axis = this.axisVec();
    const viewDir = new THREE.Vector3(); cam.getWorldDirection(viewDir);
    let normal;
    if (axis && m.plane) normal = axis.clone();
    else if (axis) {
      // Plane containing the axis that faces the camera best.
      normal = viewDir.clone().sub(axis.clone().multiplyScalar(viewDir.dot(axis)));
      if (normal.lengthSq() < 1e-6) normal = new THREE.Vector3(0, 0, 1).cross(axis);
    } else normal = viewDir.clone();
    normal.normalize();
    const a = pick.plane(m.start.x, m.start.y, normal.toArray(), m.center.toArray());
    const b = pick.plane(x, y, normal.toArray(), m.center.toArray());
    if (!a || !b) return new THREE.Vector3();
    let d = new THREE.Vector3(...b).sub(new THREE.Vector3(...a));
    if (axis && !m.plane) d = axis.clone().multiplyScalar(d.dot(axis));
    if (axis && m.plane) d.sub(axis.clone().multiplyScalar(d.dot(axis)));
    return d;
  }

  update(x, y, ctrl = false) {
    const m = this.m;
    if (!m) return;
    m.last = { x, y };
    const app = this.app;
    const snap = app.state.view.snap !== ctrl;
    const step = app.state.view.grid;
    const typed = m.typed !== '' && m.typed !== '-' && Number.isFinite(Number(m.typed)) ? Number(m.typed) : null;
    const axis = this.axisVec();
    let apply;
    if (m.kind === 'move') {
      let d = this.moveDelta(x, y);
      if (typed !== null) {
        const dir = axis && !m.plane ? axis : (d.lengthSq() > 1e-9 ? d.clone().normalize() : new THREE.Vector3(1, 0, 0));
        d = dir.clone().multiplyScalar(typed);
      } else if (snap) {
        if (axis && !m.plane) d = axis.clone().multiplyScalar(Math.round(d.dot(axis) / step) * step);
        else d.set(...d.toArray().map(v => Math.round(v / step) * step));
      }
      app.snapTarget = null;
      if (snap && typed === null && app.state.view.snapTo === 'vertex') {
        const target = this.vertexTarget(x, y);
        if (target) {
          d = new THREE.Vector3(...target).sub(new THREE.Vector3(...m.snapBase));
          if (axis && !m.plane) d = axis.clone().multiplyScalar(d.dot(axis));
          app.snapTarget = target;
        }
      }
      m.value = d;
      apply = p => p.clone().add(d);
    }
    if (m.kind === 'rotate') {
      const a0 = Math.atan2(m.start.y - m.cs.y, m.start.x - m.cs.x), a1 = Math.atan2(y - m.cs.y, x - m.cs.x);
      const view = new THREE.Vector3(); app.r.camera.getWorldDirection(view);
      const ax = axis || view.clone().negate();
      let deg = (a0 - a1) * 180 / Math.PI;
      if (ax.dot(view) > 0) deg = -deg;
      deg = ((deg + 540) % 360) - 180;
      if (typed !== null) deg = typed;
      else if (snap) deg = Math.round(deg / 15) * 15;
      m.value = deg;
      const q = new THREE.Quaternion().setFromAxisAngle(ax.clone().normalize(), deg * Math.PI / 180);
      m.q = q;
      apply = p => p.clone().sub(m.center).applyQuaternion(q).add(m.center);
    }
    if (m.kind === 'scale') {
      const r1 = Math.hypot(x - m.cs.x, y - m.cs.y);
      let f = m.r0 > 12 ? r1 / m.r0 : 1 + (x - m.start.x) / 120;
      if (typed !== null) f = typed;
      else if (snap) f = Math.round(f * 20) / 20;
      f = Math.abs(f) < 0.01 ? 0.01 * Math.sign(f || 1) : f;
      m.value = f;
      apply = p => {
        const rel = p.clone().sub(m.center);
        if (axis && !m.plane) rel.add(axis.clone().multiplyScalar(rel.dot(axis) * (f - 1)));
        else if (axis && m.plane) { const along = axis.clone().multiplyScalar(rel.dot(axis)); rel.sub(along).multiplyScalar(f).add(along); }
        else rel.multiplyScalar(f);
        return rel.add(m.center);
      };
    }
    const next = clone(m.before);
    if (next.level === 'object' && app.pivotEdit) {
      // Pivot edit: move the origin, keep the geometry where it is in the world.
      for (const o of next.objects.filter(o => next.sel.includes(o.id))) {
        const src = m.before.objects.find(b => b.id === o.id);
        if (m.kind === 'move') setPivot(o, apply(new THREE.Vector3(...src.pos)).toArray());
      }
      app.setPreview(next);
      app.readout = this.readout() + ' · pivot';
      return;
    }
    if (next.level === 'object') {
      for (const o of next.objects.filter(o => next.sel.includes(o.id))) {
        const src = m.before.objects.find(b => b.id === o.id);
        const individual = app.state.view.pivot === 'origin' && m.kind !== 'move';
        const pos = individual ? new THREE.Vector3(...src.pos) : apply(new THREE.Vector3(...src.pos));
        o.pos = pos.toArray();
        if (m.kind === 'rotate') {
          const q0 = new THREE.Quaternion().setFromEuler(new THREE.Euler(...src.rot.map(d => d * Math.PI / 180), 'XYZ'));
          const e = new THREE.Euler().setFromQuaternion(m.q.clone().multiply(q0), 'XYZ');
          o.rot = [e.x, e.y, e.z].map(r => Math.round(r * 180 / Math.PI * 1e4) / 1e4);
        }
        if (m.kind === 'scale') {
          const f = m.value;
          if (axis && !m.plane) {
            // Scale along the axis: map onto the object's local axes via the rotation.
            const q0 = new THREE.Quaternion().setFromEuler(new THREE.Euler(...src.rot.map(d => d * Math.PI / 180), 'XYZ'));
            const local = axis.clone().applyQuaternion(q0.clone().invert());
            o.scl = src.scl.map((s, k) => s * (1 + (f - 1) * Math.abs(local.getComponent(k))));
          } else o.scl = src.scl.map(s => s * f);
        }
      }
    } else {
      const soft = app.state.view.soft;
      const R = app.state.view.softRadius;
      for (const { o, ids } of selectedVertexGroups(m.before)) {
        const target = next.objects.find(x => x.id === o.id);
        const W = o.mesh.v.map(p => toWorld(o, p));
        const sel = new Set(ids);
        for (let i = 0; i < W.length; i++) {
          let w = sel.has(i) ? 1 : 0;
          if (!w && soft) {
            // Soft selection (proportional editing): weight by distance to the nearest selected vertex.
            let d = Infinity;
            for (const j of ids) d = Math.min(d, Math.hypot(W[i][0] - W[j][0], W[i][1] - W[j][1], W[i][2] - W[j][2]));
            w = falloff(d, 0, R);
          }
          if (!w) continue;
          const p0 = new THREE.Vector3(...W[i]);
          const p1 = apply(p0.clone());
          target.mesh.v[i] = toLocal(target, p0.lerp(p1, w).toArray());
        }
      }
    }
    app.setPreview(next);
    app.readout = this.readout();
  }

  readout() {
    const m = this.m;
    const soft = this.app.state.level === 'edit' && this.app.state.view.soft ? ` · <span class="typed">Soft ${this.app.state.view.softRadius.toFixed(2)} m</span>` : '';
    return this.readoutCore(m) + soft;
  }

  readoutCore(m) {
    const ax = m.axis ? `<span class="ax-${m.axis}">${m.plane ? '⊥' : ''}${m.axis.toUpperCase()}${m.local ? ' local' : ''}</span> ` : '';
    const typed = m.typed ? ` <span class="typed">[${m.typed}]</span>` : '';
    if (m.kind === 'move') {
      const d = m.value || new THREE.Vector3();
      const txt = m.axis && !m.plane ? `${d.length().toFixed(2)} m` : `${d.x.toFixed(2)}, ${d.y.toFixed(2)}, ${d.z.toFixed(2)} m`;
      return `Move ${ax}${txt}${typed}`;
    }
    if (m.kind === 'rotate') return `Rotate ${ax}${(m.value || 0).toFixed(1)}°${typed}`;
    return `Scale ${ax}${(m.value || 1).toFixed(2)}×${typed}`;
  }

  // Nearest non-moving vertex to the cursor within 18 px (other objects, or unselected vertices in Edit mode).
  vertexTarget(x, y) {
    const st = this.m.before, app = this.app;
    const moving = new Map(selectedVertexGroups(st).map(g => [g.o.id, new Set(g.ids)]));
    let best = null;
    for (const o of st.objects) {
      if (o.hidden || !app.draw.isVisible(o)) continue;
      const skipAll = st.level === 'object' && st.sel.includes(o.id);
      if (skipAll) continue;
      const skip = st.level === 'edit' ? moving.get(o.id) : null;
      worldVerts(o).forEach((p, i) => {
        if (skip?.has(i)) return;
        const q = app.pick.screen(p);
        if (!q.front) return;
        const dpx = Math.hypot(q.x - x, q.y - y);
        if (dpx < 18 && (!best || dpx < best.d)) best = { d: dpx, p };
      });
    }
    return best?.p || null;
  }

  wheel(dy) {
    const v = this.app.state.view;
    if (!this.m || !v.soft || this.app.state.level !== 'edit') return false;
    v.softRadius = Math.max(0.1, Math.min(100, v.softRadius * (dy < 0 ? 1.15 : 1 / 1.15)));
    this.update(this.m.last.x, this.m.last.y);
    return true;
  }

  key(e) {
    const m = this.m;
    if (!m) return false;
    const code = e.code;
    if (code === 'Escape') { this.cancel(); return true; }
    if (code === 'Enter' || code === 'NumpadEnter' || code === 'Space') { this.confirm(); return true; }
    const axisKey = { KeyX: 'x', KeyY: 'y', KeyZ: 'z' }[code];
    if (axisKey) {
      if (e.shiftKey) { m.axis = axisKey; m.plane = true; m.local = false; }
      else if (m.axis !== axisKey || m.plane) { m.axis = axisKey; m.plane = false; m.local = false; }
      else if (!m.local) m.local = true;
      else { m.axis = null; m.local = false; }
      this.update(m.last.x, m.last.y);
      return true;
    }
    if (code === 'KeyG' || code === 'KeyR' || code === 'KeyS') {
      const kind = { KeyG: 'move', KeyR: 'rotate', KeyS: 'scale' }[code];
      if (kind !== m.kind) { const before = m.before; this.m = null; this.app.setPreview(null); this.app.state = before; this.begin(kind, m.last.x, m.last.y); }
      return true;
    }
    if (code === 'KeyO' && this.app.state.level === 'edit') { this.app.state.view.soft = !this.app.state.view.soft; this.update(m.last.x, m.last.y); this.app.changedOverlay(); return true; }
    if ((code === 'PageUp' || code === 'PageDown') && this.app.state.view.soft) { this.wheel(code === 'PageUp' ? -1 : 1); return true; }
    if (code === 'Backspace') { m.typed = m.typed.slice(0, -1); this.update(m.last.x, m.last.y); return true; }
    const ch = e.key;
    if (/^[0-9.]$/.test(ch) || (ch === '-' && !m.typed)) { m.typed += ch; this.update(m.last.x, m.last.y); return true; }
    if (code === 'Minus' || code === 'NumpadSubtract') { m.typed = m.typed.startsWith('-') ? m.typed.slice(1) : `-${m.typed}`; this.update(m.last.x, m.last.y); return true; }
    return true; // modal: swallow everything else
  }

  confirm() {
    const m = this.m;
    if (!m) return;
    const app = this.app;
    let next = app.previewState || m.before;
    if (next.level === 'edit') {
      // A component transform must not turn faces inside out (moving a loop past its neighbour folds the strip).
      for (const o of next.objects.filter(o => next.sel.includes(o.id))) {
        const src = m.before.objects.find(b => b.id === o.id);
        const flipped = o.mesh.f.findIndex((f, fi) => {
          const a0 = faceNormal(src.mesh, src.mesh.f[fi]), a1 = faceNormal(o.mesh, f);
          return faceArea(o.mesh, f) > 1e-6 && dot(a0, a1) < -0.2;
        });
        if (flipped >= 0) {
          app.flash(`${NAME[m.kind]} would fold faces inside out — move less or merge first`);
          return;
        }
      }
      // Weld collapsed points and drop degenerate faces (D55), keep selection meaningful.
      next = clone(next);
      for (const o of next.objects.filter(o => next.sel.includes(o.id))) {
        const { mesh, vmap, fmap } = clean(o.mesh);
        o.mesh = mesh;
        const s = next.csel[o.id];
        if (s) {
          s.verts = [...new Set(s.verts.map(i => vmap[i]).filter(i => i >= 0))];
          s.edges = [...new Set(s.edges.map(k => k.split(':').map(Number).map(i => vmap[i])).filter(([a, b]) => a >= 0 && b >= 0 && a !== b)
            .map(([a, b]) => a < b ? `${a}:${b}` : `${b}:${a}`))];
          s.faces = [...new Set(s.faces.map(i => fmap[i]).filter(i => i >= 0))];
        }
      }
    }
    this.m = null;
    app.readout = null; app.snapTarget = null;
    app.setPreview(null);
    app.commit(m.before, next, NAME[m.kind]);
  }

  cancel() {
    if (!this.m) return;
    const before = this.m.before;
    this.m = null;
    this.app.readout = null; this.app.snapTarget = null;
    this.app.setPreview(null);
    this.app.state = before;
    this.app.changed();
  }
}
