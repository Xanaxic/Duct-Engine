// Transform gizmo drawn in the overlay scene. Constant screen size, hover highlight, axis + plane handles.
import * as THREE from 'three';
import { selectionCenter } from '../doc.js';

const AX = { x: [1, 0, 0], y: [0, 1, 0], z: [0, 0, 1] };
const COL = { x: '#e35b52', y: '#7cc244', z: '#4e8fe6', hot: '#ffd24a', view: '#dddddd' };

function mat(color, opacity = 1) {
  return new THREE.MeshBasicMaterial({ color, depthTest: false, depthWrite: false, transparent: true, opacity, side: THREE.DoubleSide, toneMapped: false });
}

export class Gizmo {
  constructor(app) {
    this.app = app;
    this.root = new THREE.Group();
    this.root.renderOrder = 20;
    app.r.overlayScene.add(this.root);
    this.parts = [];
    this.mode = null;
    this.hot = null;
    this.basis = new THREE.Quaternion();
  }

  build(mode) {
    this.root.clear();
    this.parts = [];
    this.mode = mode;
    if (!mode || mode === 'select') return;
    const add = (mesh, handle, color) => {
      mesh.userData = { handle, color };
      mesh.renderOrder = 20;
      this.root.add(mesh);
      this.parts.push(mesh);
    };
    for (const a of ['x', 'y', 'z']) {
      const dir = new THREE.Vector3(...AX[a]);
      const q = new THREE.Quaternion().setFromUnitVectors(new THREE.Vector3(0, 1, 0), dir);
      if (mode === 'move' || mode === 'scale') {
        const shaft = new THREE.Mesh(new THREE.CylinderGeometry(0.012, 0.012, 0.78, 8), mat(COL[a]));
        shaft.position.copy(dir.clone().multiplyScalar(0.39 + 0.12)); shaft.quaternion.copy(q);
        add(shaft, { kind: 'axis', axis: a }, COL[a]);
        const tip = mode === 'move'
          ? new THREE.Mesh(new THREE.ConeGeometry(0.055, 0.18, 16), mat(COL[a]))
          : new THREE.Mesh(new THREE.BoxGeometry(0.1, 0.1, 0.1), mat(COL[a]));
        tip.position.copy(dir.clone().multiplyScalar(0.98)); tip.quaternion.copy(q);
        add(tip, { kind: 'axis', axis: a }, COL[a]);
        // Invisible fat hit volume.
        const hit = new THREE.Mesh(new THREE.CylinderGeometry(0.07, 0.07, 1, 6), mat(COL[a], 0));
        hit.position.copy(dir.clone().multiplyScalar(0.58)); hit.quaternion.copy(q);
        add(hit, { kind: 'axis', axis: a }, null);
      }
      if (mode === 'move') {
        const other = ['x', 'y', 'z'].filter(b => b !== a);
        const plane = new THREE.Mesh(new THREE.PlaneGeometry(0.2, 0.2), mat(COL[a], 0.55));
        const n = dir;
        plane.quaternion.setFromUnitVectors(new THREE.Vector3(0, 0, 1), n);
        const off = new THREE.Vector3(...AX[other[0]]).add(new THREE.Vector3(...AX[other[1]])).multiplyScalar(0.28);
        plane.position.copy(off);
        add(plane, { kind: 'plane', axis: a }, COL[a]);
      }
      if (mode === 'rotate') {
        const ring = new THREE.Mesh(new THREE.TorusGeometry(0.9, 0.014, 6, 96), mat(COL[a]));
        ring.quaternion.setFromUnitVectors(new THREE.Vector3(0, 0, 1), dir);
        add(ring, { kind: 'ring', axis: a }, COL[a]);
        const hit = new THREE.Mesh(new THREE.TorusGeometry(0.9, 0.07, 6, 48), mat(COL[a], 0));
        hit.quaternion.copy(ring.quaternion);
        add(hit, { kind: 'ring', axis: a }, null);
      }
    }
    if (mode === 'scale') {
      const c = new THREE.Mesh(new THREE.BoxGeometry(0.13, 0.13, 0.13), mat(COL.view));
      add(c, { kind: 'uniform' }, COL.view);
    }
    if (mode === 'move') {
      const c = new THREE.Mesh(new THREE.SphereGeometry(0.06, 16, 12), mat(COL.view, 0.9));
      add(c, { kind: 'free' }, COL.view);
    }
  }

  sync() {
    const app = this.app;
    const st = app.state;
    const tool = app.tools.activeTransformTool();
    const center = selectionCenter(app.previewState || st, app.cursor);
    const want = center && !app.tools.modal ? tool : null;
    if (want !== this.mode) this.build(want);
    this.root.visible = Boolean(want && want !== 'select');
    if (!this.root.visible) return;
    this.root.position.set(...center);
    this.basis.identity();
    if (st.view.space === 'local') {
      const o = st.objects.find(x => x.id === st.sel[st.sel.length - 1]);
      if (o) this.basis.setFromEuler(new THREE.Euler(...o.rot.map(d => d * Math.PI / 180), 'XYZ'));
    }
    this.root.quaternion.copy(this.basis);
    this.scaleToScreen();
    this.paint();
  }

  scaleToScreen() {
    const cam = this.app.r.camera;
    const d = cam.position.distanceTo(this.root.position);
    const s = d * Math.tan(THREE.MathUtils.degToRad(cam.fov / 2)) * 0.26;
    this.root.scale.setScalar(s);
  }

  axisWorld(axis) { return new THREE.Vector3(...AX[axis]).applyQuaternion(this.basis).normalize(); }

  hit(x, y) {
    if (!this.root.visible) return null;
    this.scaleToScreen();
    this.root.updateMatrixWorld(true);
    const ray = this.app.pick.rayAt(x, y);
    const hits = ray.intersectObjects(this.parts, false);
    return hits[0]?.object.userData.handle || null;
  }

  setHot(handle) {
    const key = JSON.stringify(handle);
    if (key === JSON.stringify(this.hot)) return;
    this.hot = handle;
    this.paint();
  }

  paint() {
    for (const p of this.parts) {
      if (!p.userData.color) continue;
      const h = p.userData.handle;
      const hot = this.hot && this.hot.kind === h.kind && this.hot.axis === h.axis;
      p.material.color.set(hot ? COL.hot : p.userData.color);
    }
  }
}
