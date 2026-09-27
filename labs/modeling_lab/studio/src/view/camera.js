// Camera rig, Z-up. Orbit around a target (MMB / Alt+LMB), pan (Shift+MMB), dolly (wheel),
// fly (hold RMB + WASD/QE, Shift faster, wheel = speed), smooth framing (F).
import * as THREE from 'three';

export class CameraRig {
  constructor(camera) {
    this.camera = camera;
    this.target = new THREE.Vector3(0, 0, 0.8);
    this.yaw = -Math.PI * 0.62;
    this.pitch = 0.52;
    this.dist = 14;
    this.speed = 6;
    this.tween = null;
    this.keys = new Set();
    this.apply();
  }

  offsetDir(yaw = this.yaw, pitch = this.pitch) {
    return new THREE.Vector3(Math.cos(pitch) * Math.cos(yaw), Math.cos(pitch) * Math.sin(yaw), Math.sin(pitch));
  }

  apply() {
    this.camera.position.copy(this.target).addScaledVector(this.offsetDir(), this.dist);
    this.camera.lookAt(this.target);
    this.camera.updateMatrixWorld();
  }

  orbit(dx, dy) {
    this.yaw -= dx * 0.0065;
    this.pitch = THREE.MathUtils.clamp(this.pitch + dy * 0.0065, -1.54, 1.54);
    this.tween = null;
    this.apply();
  }

  pan(dx, dy, viewHeight) {
    const scale = 2 * this.dist * Math.tan(THREE.MathUtils.degToRad(this.camera.fov / 2)) / viewHeight;
    const right = new THREE.Vector3().setFromMatrixColumn(this.camera.matrixWorld, 0);
    const up = new THREE.Vector3().setFromMatrixColumn(this.camera.matrixWorld, 1);
    this.target.addScaledVector(right, -dx * scale).addScaledVector(up, dy * scale);
    this.tween = null;
    this.apply();
  }

  dolly(steps) {
    const factor = Math.pow(1.12, steps);
    const next = this.dist * factor;
    if (next < 0.4) {
      // Dolly through: push the target forward instead of getting stuck at the pivot.
      const forward = this.offsetDir().multiplyScalar(-1);
      this.target.addScaledVector(forward, 0.4 - next + 0.2);
      this.dist = 0.6;
    } else this.dist = Math.min(next, 800);
    this.tween = null;
    this.apply();
  }

  look(dx, dy) {
    const position = this.camera.position.clone();
    this.yaw -= dx * 0.0035;
    this.pitch = THREE.MathUtils.clamp(this.pitch + dy * 0.0035, -1.54, 1.54);
    this.target.copy(position).addScaledVector(this.offsetDir(), -this.dist);
    this.tween = null;
    this.apply();
  }

  fly(dt) {
    if (!this.keys.size) return false;
    const forward = this.offsetDir().multiplyScalar(-1);
    const right = new THREE.Vector3().setFromMatrixColumn(this.camera.matrixWorld, 0);
    const move = new THREE.Vector3();
    if (this.keys.has('KeyW')) move.add(forward);
    if (this.keys.has('KeyS')) move.sub(forward);
    if (this.keys.has('KeyD')) move.add(right);
    if (this.keys.has('KeyA')) move.sub(right);
    if (this.keys.has('KeyE')) move.z += 1;
    if (this.keys.has('KeyQ')) move.z -= 1;
    if (!move.lengthSq()) return false;
    const boost = this.keys.has('ShiftLeft') || this.keys.has('ShiftRight') ? 3 : 1;
    move.normalize().multiplyScalar(this.speed * boost * dt);
    this.target.add(move);
    this.apply();
    return true;
  }

  frame(box, instant = false) {
    if (!box) return;
    const center = new THREE.Vector3(...box.center);
    const radius = Math.max(0.5, new THREE.Vector3(...box.size).length() / 2);
    const fov = THREE.MathUtils.degToRad(this.camera.fov);
    const dist = Math.max(1.2, radius / Math.sin(Math.min(fov, fov * this.camera.aspect) / 2) * 1.08);
    if (instant) { this.target.copy(center); this.dist = dist; this.apply(); return; }
    this.tween = { t: 0, from: this.target.clone(), to: center, d0: this.dist, d1: dist };
  }

  update(dt) {
    let moved = this.fly(dt);
    if (this.tween) {
      const tw = this.tween;
      tw.t = Math.min(1, tw.t + dt / 0.22);
      const k = 1 - Math.pow(1 - tw.t, 3);
      this.target.lerpVectors(tw.from, tw.to, k);
      this.dist = tw.d0 + (tw.d1 - tw.d0) * k;
      this.apply();
      if (tw.t >= 1) this.tween = null;
      moved = true;
    }
    return moved;
  }

  // Align to an axis view (from the axes widget).
  viewAlong(axis) {
    const map = { x: [0, 0], '-x': [Math.PI, 0], y: [Math.PI / 2, 0], '-y': [-Math.PI / 2, 0], z: [-Math.PI / 2, 1.5395], '-z': [-Math.PI / 2, -1.5395] };
    const [yaw, pitch] = map[axis];
    this.tween = null;
    this.yaw = yaw; this.pitch = pitch;
    this.apply();
  }
}
