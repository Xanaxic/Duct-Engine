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
    const plane = handle?.kind === 'plane';
    this.active = { kind, before: clone(this.app.scene), base: clone(this.app.scene), start: pointer,
      center, screen: { x: rect.left + projected.x, y: rect.top + projected.y },
      axis: plane ? [...'xyz'].find(axis => !handle.axis.includes(axis)) : handle?.axis?.length === 1 ? handle.axis : null,
      axisMode: handle ? this.app.arrange.space : null,
      exclude: plane, typed: '', handle };
    this.app.hover = null;
    this.app.setStatus(`${label[kind]} · move mouse or type · Enter/click confirm · Esc cancel`);
    this.app.refresh();
    return true;
  }

  pauseNavigation() { if (this.active) this.active.navigating = true; }

  resumeNavigation(pointer) {
    const modal = this.active;
    if (!modal?.navigating) return;
    modal.navigating = false;
    if (modal.typed) return;
    modal.base = clone(this.app.scene);
    modal.start = pointer;
    modal.last = pointer;
    modal.center = centerOf(selectedPoints(this.app.scene));
    const rect = this.app.view.canvas.getBoundingClientRect();
    const projected = this.app.view.project(modal.center);
    modal.screen = { x: rect.left + projected.x, y: rect.top + projected.y };
  }

  pointerDelta(pointer, axis) {
    const modal = this.active;
    const view = this.app.view;
    const normal = new THREE.Vector3();
    view.camera.getWorldDirection(normal);
    if (axis) {
      if (modal.exclude) normal.copy(axis);
      else normal.addScaledVector(axis, -normal.dot(axis));
    }
    if (normal.lengthSq() < 1e-8) return new THREE.Vector3();
    const plane = new THREE.Plane().setFromNormalAndCoplanarPoint(normal.normalize(), new THREE.Vector3(...modal.center));
    const rect = view.canvas.getBoundingClientRect();
    const ray = new THREE.Raycaster();
    const intersect = point => {
      ray.setFromCamera(new THREE.Vector2((point.x - rect.left) / rect.width * 2 - 1,
        -(point.y - rect.top) / rect.height * 2 + 1), view.camera);
      return ray.ray.intersectPlane(plane, new THREE.Vector3());
    };
    const from = intersect(modal.start), to = intersect(pointer);
    return from && to ? to.sub(from) : new THREE.Vector3();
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
    if (!modal || modal.navigating) return false;
    modal.last = pointer;
    const view = this.app.view;
    const camera = view.camera;
    const dx = pointer.x - modal.start.x;
    const up = new THREE.Vector3(0, 1, 0).applyQuaternion(camera.quaternion);
    const typed = modal.typed && Number.isFinite(Number(modal.typed)) ? Number(modal.typed) : null;
    const snap = this.app.snap !== Boolean(pointer.ctrlKey);
    const axis = modal.axis && axisVector(modal.axis, modal.axisMode === 'local', modal.before);
    let delta = this.pointerDelta(pointer, axis);
    if (axis) {
      if (modal.exclude) {
        delta.addScaledVector(axis, -delta.dot(axis));
        if (typed !== null && delta.length()) delta.normalize().multiplyScalar(typed);
      }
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
    const facing = new THREE.Vector3(0, 0, 1).applyQuaternion(camera.quaternion);
    const direction = axis && axis.dot(facing) < 0 ? -1 : 1;
    let angle = typed === null ? (startAngle - endAngle) * 180 / Math.PI * direction : typed;
    if (modal.kind === 'rotate' && snap && typed === null) angle = Math.round(angle / 15) * 15;
    const rotateAxis = axis?.clone() || new THREE.Vector3(0, 0, 1).applyQuaternion(camera.quaternion);
    const turn = new THREE.Quaternion().setFromAxisAngle(rotateAxis.normalize(), radians(angle));
    const startRadius = Math.hypot(modal.start.x - modal.screen.x, modal.start.y - modal.screen.y);
    let factor = typed === null ? startRadius < 20 || modal.handle?.axis === 'uniform' ? 1 + dx / 80 :
      Math.hypot(pointer.x - modal.screen.x, pointer.y - modal.screen.y) / startRadius : typed;
    factor = Math.max(0.01, snap && typed === null ? Math.round(factor * 10) / 10 : factor);
    const scene = clone(modal.base);
    for (const { object, indices } of vertexGroups(modal.base)) {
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
    const constraint = modal.axis ? `${modal.exclude ? 'Exclude ' : ''}${modal.axis.toUpperCase()} ${modal.axisMode}` : 'Free';
    const value = modal.kind === 'move' ? `${delta.toArray().map(v => v.toFixed(2)).join(', ')} m` :
      modal.kind === 'rotate' ? `${angle.toFixed(1)}°` : `${factor.toFixed(2)}×`;
    const input = modal.typed ? `${modal.typed} ${modal.kind === 'move' ? 'm' : modal.kind === 'rotate' ? '°' : '×'}` : value;
    modal.feedback = `${label[modal.kind]} · ${constraint} · ${input}`;
    this.app.setStatus(`${modal.feedback} · Enter/click confirm · Esc cancel`);
    this.app.redrawScene();
    this.app.renderOverlay();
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
