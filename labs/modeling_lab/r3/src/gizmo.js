import * as THREE from '/vendor/three.module.js';
import { worldMesh } from './transform.js';

const colors = { x: 0xe0524c, y: 0x6cbf3c, z: 0x4f8fe8, plane: 0xf2c94c };
const axes = { x: new THREE.Vector3(1, 0, 0), y: new THREE.Vector3(0, 1, 0),
  z: new THREE.Vector3(0, 0, 1) };

export function selectionBounds(scene, points = null) {
  const objects = scene.objects.filter(object => scene.objectSelection.ids.includes(object.id));
  const vertices = points || objects.flatMap(object => worldMesh(object).vertices);
  if (!vertices.length) return null;
  return [0, 1, 2].map(axis => [Math.min(...vertices.map(point => point[axis])),
    Math.max(...vertices.map(point => point[axis]))]);
}

function material(color, opacity = 1) {
  return new THREE.MeshBasicMaterial({ color, transparent: opacity < 1, opacity,
    depthTest: false, depthWrite: false, side: THREE.DoubleSide });
}

export class Gizmo {
  constructor(view) {
    this.view = view;
    this.group = new THREE.Group();
    this.parts = [];
    this.center = null;
    this.view.scene.add(this.group);
    this.raycaster = new THREE.Raycaster();
  }

  clear() {
    this.group.traverse(child => { child.geometry?.dispose(); child.material?.dispose(); });
    this.group.clear();
    this.parts = [];
    this.center = null;
  }

  add(geometry, color, kind, axis, point, opacity = 1) {
    const mesh = new THREE.Mesh(geometry, material(color, opacity));
    mesh.renderOrder = 6;
    mesh.userData = { kind, axis, point, color };
    this.group.add(mesh);
    this.parts.push(mesh);
    return mesh;
  }

  axis(axis, tool) {
    const direction = axes[axis];
    const rotation = new THREE.Quaternion().setFromUnitVectors(new THREE.Vector3(0, 1, 0), direction);
    const shaft = this.add(new THREE.CylinderGeometry(0.025, 0.025, 0.72, 8), colors[axis], tool,
      axis, direction.clone().multiplyScalar(0.8).toArray());
    shaft.position.copy(direction).multiplyScalar(0.39);
    shaft.quaternion.copy(rotation);
    const cap = tool === 'move'
      ? new THREE.ConeGeometry(0.09, 0.22, 12) : new THREE.BoxGeometry(0.15, 0.15, 0.15);
    const head = this.add(cap, colors[axis], tool, axis, direction.clone().multiplyScalar(0.88).toArray());
    head.position.copy(direction).multiplyScalar(0.88);
    if (tool === 'move') head.quaternion.copy(rotation);
  }

  plane(first, second) {
    const a = axes[first], b = axes[second];
    const vertices = [];
    for (const [u, v] of [[0.28, 0.28], [0.53, 0.28], [0.53, 0.53],
      [0.28, 0.28], [0.53, 0.53], [0.28, 0.53]]) {
      vertices.push(...a.clone().multiplyScalar(u).addScaledVector(b, v).toArray());
    }
    const geometry = new THREE.BufferGeometry();
    geometry.setAttribute('position', new THREE.Float32BufferAttribute(vertices, 3));
    this.add(geometry, colors.plane, 'plane', `${first}${second}`,
      a.clone().add(b).multiplyScalar(0.405).toArray(), 0.65);
  }

  ring(axis) {
    const point = axis === 'x' ? [0, 0.8, 0] : axis === 'y' ? [0, 0, 0.8] : [0.8, 0, 0];
    const ring = this.add(new THREE.TorusGeometry(0.8, 0.035, 8, 64), colors[axis],
      'rotate', axis, point);
    ring.quaternion.setFromUnitVectors(new THREE.Vector3(0, 0, 1), axes[axis]);
  }

  update(scene, tool, space, points = null) {
    this.clear();
    if (tool === 'select') return;
    const box = selectionBounds(scene, points);
    if (!box) return;
    this.center = box.map(([low, high]) => (low + high) / 2);
    this.group.position.set(...this.center);
    const primary = scene.objects.find(object => object.id ===
      (points ? scene.componentSelection.activeObjectId || scene.objectSelection.primaryId : scene.objectSelection.primaryId));
    const rotation = space === 'local' && primary ? primary.transform.rotation : [0, 0, 0];
    this.group.rotation.set(...rotation.map(value => value * Math.PI / 180), 'XYZ');
    if (tool === 'move' || tool === 'scale') {
      for (const axis of 'xyz') this.axis(axis, tool);
      if (tool === 'move') for (const [first, second] of [['x', 'y'], ['x', 'z'], ['y', 'z']]) {
        this.plane(first, second);
      }
      if (tool === 'scale') this.add(new THREE.BoxGeometry(0.19, 0.19, 0.19),
        colors.plane, 'scale', 'uniform', [0, 0, 0]);
    } else if (tool === 'rotate') for (const axis of 'xyz') this.ring(axis);
    this.updateScale();
  }

  updateScale() {
    if (!this.center) return;
    const distance = this.view.camera.position.distanceTo(new THREE.Vector3(...this.center));
    this.group.scale.setScalar(distance * 0.12);
    this.group.updateMatrixWorld(true);
  }

  hit(x, y) {
    if (!this.parts.length) return null;
    const rect = this.view.canvas.getBoundingClientRect();
    const pointer = new THREE.Vector2((x - rect.left) / rect.width * 2 - 1,
      -(y - rect.top) / rect.height * 2 + 1);
    this.raycaster.setFromCamera(pointer, this.view.camera);
    const hits = this.raycaster.intersectObjects(this.parts, false);
    const front = hits.reduce((chosen, hit) =>
      !chosen || this.parts.indexOf(hit.object) > this.parts.indexOf(chosen.object) ? hit : chosen, null);
    return front?.object.userData || null;
  }

  hover(hit) {
    for (const part of this.parts) {
      part.material.color.setHex(hit && part.userData.kind === hit.kind && part.userData.axis === hit.axis
        ? 0xf2c94c : part.userData.color);
    }
    this.view.draw();
  }

  read() {
    if (!this.center) return null;
    return { center: this.center, screen: this.view.project(this.center),
      handles: this.parts.filter(part => part.userData.point).map(part => {
        const point = this.group.localToWorld(new THREE.Vector3(...part.userData.point)).toArray();
        return { kind: part.userData.kind, axis: part.userData.axis, world: point,
          screen: this.view.project(point) };
      }) };
  }
}
