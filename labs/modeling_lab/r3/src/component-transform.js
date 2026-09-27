import * as THREE from '/vendor/three.module.js';
import { clone } from './mesh.js';
import { normalizeMesh } from './component-mesh.js';
import { edgeKey, participating } from './selection.js';
import { toLocal, toWorld } from './transform.js';
import { validateMesh } from './validate.js';

const radians = value => value * Math.PI / 180;
const label = { move: 'Move', rotate: 'Rotate', scale: 'Scale' };

export function vertexGroups(scene) {
  const mode = scene.componentSelection.mode;
  return participating(scene).map(object => {
    const part = scene.componentSelection.byObject[object.id];
    if (!part) return { object, indices: [] };
    let indices = [];
    if (mode === 'vertex') indices = part.vertices;
    if (mode === 'edge') indices = part.edges.flatMap(key => key.split(':').map(Number));
    if (mode === 'face') indices = part.faces.flatMap(index => object.mesh.faces[index]?.verts || []);
    return { object, indices: [...new Set(indices)] };
  }).filter(group => group.indices.length);
}

export function selectedPoints(scene) {
  return vertexGroups(scene).flatMap(({ object, indices }) =>
    indices.map(index => toWorld(object, object.mesh.vertices[index])));
}

function centerOf(points) {
  return [0, 1, 2].map(axis => (Math.min(...points.map(point => point[axis])) +
    Math.max(...points.map(point => point[axis]))) / 2);
}

function axisVector(axis, local, scene) {
  const vector = new THREE.Vector3(axis === 'x' ? 1 : 0, axis === 'y' ? 1 : 0, axis === 'z' ? 1 : 0);
  if (!local) return vector;
  const activeId = scene.componentSelection.activeObjectId || scene.objectSelection.primaryId;
  const object = scene.objects.find(item => item.id === activeId);
  if (object) vector.applyEuler(new THREE.Euler(...object.transform.rotation.map(radians), 'XYZ'));
  return vector.normalize();
}

export class ComponentTransform {
  constructor(app) { this.app = app; this.active = null; }

  begin(kind, pointer, handle = null) {
    const points = selectedPoints(this.app.scene);
    if (!points.length) { this.app.setStatus(`${label[kind]} · nothing selected`); return false; }
    this.app.freezeLastOperation();
    const center = centerOf(points);
    const rect = this.app.view.canvas.getBoundingClientRect();
    const projected = this.app.view.project(center);
    this.active = { kind, before: clone(this.app.scene), start: pointer,
      center, screen: { x: rect.left + projected.x, y: rect.top + projected.y },
      axis: handle?.axis?.length === 1 ? handle.axis : null,
      axisMode: handle?.axis?.length === 1 ? 'world' : null,
      exclude: false, typed: '', handle };
    this.app.setStatus(`${label[kind]} · move mouse or type · Enter/click confirm · Esc cancel`);
    return true;
  }

  axis(event) {
    const modal = this.active;
    const key = event.key.toLowerCase();
    if (!'xyz'.includes(key) || key.length !== 1) return false;
    if (event.shiftKey) {
      modal.axis = key; modal.axisMode = 'world'; modal.exclude = true;
    } else if (modal.axis !== key || modal.exclude) {
      modal.axis = key; modal.axisMode = 'world'; modal.exclude = false;
    } else if (modal.axisMode === 'world') modal.axisMode = 'local';
    else { modal.axis = null; modal.axisMode = null; modal.exclude = false; }
    this.update(modal.last || modal.start);
    return true;
  }

  keyDown(event) {
    if (!this.active) return false;
    if (event.key === 'Escape') { this.cancel(); return true; }
    if (event.key === 'Enter') { this.confirm(); return true; }
    if (this.axis(event)) return true;
    if (event.key === 'Backspace') this.active.typed = this.active.typed.slice(0, -1);
    else if (/^[0-9.\-]$/.test(event.key)) this.active.typed += event.key;
    else return true;
    this.update(this.active.last || this.active.start);
    return true;
  }

  update(pointer) {
    const modal = this.active;
    if (!modal) return false;
    modal.last = pointer;
    const view = this.app.view;
    const camera = view.camera;
    const dx = pointer.x - modal.start.x, dy = pointer.y - modal.start.y;
    const distance = camera.position.distanceTo(new THREE.Vector3(...modal.center));
    const units = 2 * distance * Math.tan(radians(camera.fov) / 2) / view.canvas.clientHeight;
    const right = new THREE.Vector3(1, 0, 0).applyQuaternion(camera.quaternion);
    const up = new THREE.Vector3(0, 1, 0).applyQuaternion(camera.quaternion);
    const typed = modal.typed && Number.isFinite(Number(modal.typed)) ? Number(modal.typed) : null;
    const snap = this.app.snap !== Boolean(pointer.ctrlKey);
    const axis = modal.axis && axisVector(modal.axis, modal.axisMode === 'local', modal.before);
    let delta = right.multiplyScalar(dx * units).addScaledVector(up, -dy * units);
    if (axis) {
      if (modal.exclude) delta.addScaledVector(axis, -delta.dot(axis));
      else delta = axis.clone().multiplyScalar(typed === null ? delta.dot(axis) : typed);
    } else if (typed !== null) delta = delta.length() ? delta.normalize().multiplyScalar(typed) :
      up.clone().multiplyScalar(typed);
    if (modal.kind === 'move' && snap && typed === null) {
      if (axis && !modal.exclude) {
        delta = axis.clone().multiplyScalar(Math.round(delta.dot(axis) / this.app.snapSize) * this.app.snapSize);
      } else {
        delta = new THREE.Vector3(...delta.toArray().map(value =>
          Math.round(value / this.app.snapSize) * this.app.snapSize));
        if (axis) delta.addScaledVector(axis, -delta.dot(axis));
      }
    }
    const startAngle = Math.atan2(modal.start.y - modal.screen.y, modal.start.x - modal.screen.x);
    const endAngle = Math.atan2(pointer.y - modal.screen.y, pointer.x - modal.screen.x);
    let angle = typed === null ? (endAngle - startAngle) * 180 / Math.PI : typed;
    if (modal.kind === 'rotate' && snap && typed === null) angle = Math.round(angle / 15) * 15;
    const rotateAxis = axis?.clone() || new THREE.Vector3(0, 0, 1).applyQuaternion(camera.quaternion);
    const turn = new THREE.Quaternion().setFromAxisAngle(rotateAxis.normalize(), radians(angle));
    const startRadius = Math.hypot(modal.start.x - modal.screen.x, modal.start.y - modal.screen.y) || 1;
    let factor = typed === null ? Math.hypot(pointer.x - modal.screen.x, pointer.y - modal.screen.y) /
      startRadius : typed;
    factor = Math.max(0.01, snap && typed === null ? Math.round(factor * 10) / 10 : factor);
    const scene = clone(modal.before);
    for (const { object, indices } of vertexGroups(modal.before)) {
      const result = scene.objects.find(item => item.id === object.id);
      for (const index of indices) {
        const world = new THREE.Vector3(...toWorld(object, object.mesh.vertices[index]));
        if (modal.kind === 'move') world.add(delta);
        if (modal.kind === 'rotate') world.sub(new THREE.Vector3(...modal.center))
          .applyQuaternion(turn).add(new THREE.Vector3(...modal.center));
        if (modal.kind === 'scale') {
          const relative = world.sub(new THREE.Vector3(...modal.center));
          if (axis && !modal.exclude) relative.addScaledVector(axis, relative.dot(axis) * (factor - 1));
          else if (axis) relative.multiplyScalar(factor)
            .addScaledVector(axis, relative.dot(axis) * (1 / factor - 1));
          else relative.multiplyScalar(factor);
          world.add(new THREE.Vector3(...modal.center));
        }
        result.mesh.vertices[index] = toLocal(result, world.toArray());
      }
    }
    this.app.scene = scene;
    this.app.redrawScene();
    return true;
  }

  confirm() {
    const modal = this.active;
    if (!modal) return false;
    const candidate = clone(this.app.scene);
    for (const object of candidate.objects) {
      const original = modal.before.objects.find(item => item.id === object.id);
      if (JSON.stringify(object.mesh) === JSON.stringify(original?.mesh)) continue;
      const { vertexMap, faceMap } = normalizeMesh(object.mesh);
      const reason = validateMesh(object.mesh, false);
      if (reason) { this.app.setStatus(`${label[modal.kind]}: ${reason}`); return false; }
      const selection = candidate.componentSelection.byObject[object.id];
      if (selection) {
        selection.vertices = [...new Set(selection.vertices.map(index => vertexMap[index]).filter(index => index >= 0))];
        selection.edges = [...new Set(selection.edges.map(key => {
          const [a, b] = key.split(':').map(Number).map(index => vertexMap[index]);
          return a < 0 || b < 0 || a === b ? null : edgeKey(a, b);
        }).filter(Boolean))];
        selection.faces = [...new Set(selection.faces.map(index => faceMap[index]).filter(index => index >= 0))];
      }
    }
    this.app.scene = candidate;
    this.active = null;
    this.app.history.push(modal.before, this.app.scene, 'transform', label[modal.kind], this.app.level);
    this.app.setStatus(label[modal.kind]);
    this.app.refresh();
    return true;
  }

  cancel() {
    if (!this.active) return false;
    this.app.scene = this.active.before;
    this.active = null;
    this.app.setStatus(this.app.input.active.idleStatus);
    this.app.refresh();
    return true;
  }
}
