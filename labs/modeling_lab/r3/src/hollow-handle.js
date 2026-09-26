import * as THREE from '/vendor/three.module.js';
import { bounds } from './mesh.js';
import { pointerRay } from './pick.js';

const faces = [
  { normal: [0, -1, 0], center: box => [(box[0][0] + box[0][1]) / 2, box[1][0],
    (box[2][0] + box[2][1]) / 2] },
  { normal: [1, 0, 0], center: box => [box[0][1], (box[1][0] + box[1][1]) / 2,
    (box[2][0] + box[2][1]) / 2] },
  { normal: [0, 1, 0], center: box => [(box[0][0] + box[0][1]) / 2, box[1][1],
    (box[2][0] + box[2][1]) / 2] },
  { normal: [-1, 0, 0], center: box => [box[0][0], (box[1][0] + box[1][1]) / 2,
    (box[2][0] + box[2][1]) / 2] },
];

export function hollowHandle(scene, camera, thickness) {
  const object = scene.objects.find(item => item.id === scene.primaryId);
  if (!object) return null;
  const box = bounds(object.mesh);
  const eye = camera.position.toArray();
  const candidates = faces.map((face, rank) => {
    const center = face.center(box);
    const toward = center.map((coordinate, axis) => eye[axis] - coordinate);
    const facing = face.normal.reduce((sum, value, axis) => sum + value * toward[axis], 0);
    return { face, rank, center, facing, distance: Math.hypot(...toward) };
  }).filter(candidate => candidate.facing > 0);
  candidates.sort((left, right) => left.distance - right.distance || left.rank - right.rank);
  const chosen = candidates[0];
  if (!chosen) return null;
  const normal = chosen.face.normal;
  const outer = [chosen.center[0], chosen.center[1], box[2][1]];
  const point = outer.map((coordinate, axis) => coordinate - normal[axis] * thickness -
    (axis === 2 ? thickness : 0));
  return { outer, inward: normal.map(value => -value), point };
}

export function projectedThickness(camera, canvas, x, y, handle) {
  const ray = pointerRay(camera, canvas, x, y);
  const origin = new THREE.Vector3(...handle.outer);
  const inward = new THREE.Vector3(...handle.inward);
  const offset = origin.clone().sub(ray.origin);
  const alignment = ray.direction.dot(inward);
  const divisor = 1 - alignment * alignment;
  if (divisor > 1e-5) {
    const distance = (alignment * ray.direction.dot(offset) - inward.dot(offset)) / divisor;
    return Math.abs(distance);
  }
  const plane = new THREE.Plane(new THREE.Vector3(0, 0, 1), -origin.z);
  const ground = ray.intersectPlane(plane, new THREE.Vector3());
  return ground ? Math.abs(ground.sub(origin).dot(inward)) : 0.01;
}
