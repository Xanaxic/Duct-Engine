import * as THREE from '/vendor/three.module.js';
import { bounds } from './mesh.js';
import { pointerRay } from './pick.js';
import { toWorld } from './transform.js';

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
  const object = scene.objects.find(item => item.id === scene.objectSelection.primaryId);
  if (!object) return null;
  const box = bounds(object.mesh);
  const eye = camera.position.toArray();
  const candidates = faces.map((face, rank) => {
    const localCenter = face.center(box);
    const center = toWorld(object, localCenter);
    const normal = new THREE.Vector3(...toWorld(object, localCenter.map((value, axis) =>
      value + face.normal[axis]))).sub(new THREE.Vector3(...center)).normalize().toArray();
    const toward = center.map((coordinate, axis) => eye[axis] - coordinate);
    const facing = normal.reduce((sum, value, axis) => sum + value * toward[axis], 0);
    return { face, rank, localCenter, facing, distance: Math.hypot(...toward) };
  }).filter(candidate => candidate.facing > 0);
  candidates.sort((left, right) => left.distance - right.distance || left.rank - right.rank);
  const chosen = candidates[0];
  if (!chosen) return null;
  const normal = chosen.face.normal;
  const outerLocal = [chosen.localCenter[0], chosen.localCenter[1], box[2][1]];
  const pointLocal = outerLocal.map((coordinate, axis) => coordinate - normal[axis] * thickness -
    (axis === 2 ? thickness : 0));
  const outer = toWorld(object, outerLocal);
  const inwardPoint = toWorld(object, outerLocal.map((value, axis) => value - normal[axis]));
  return { outer, inward: inwardPoint.map((value, axis) => value - outer[axis]),
    point: toWorld(object, pointLocal) };
}

export function projectedThickness(camera, canvas, x, y, handle) {
  const ray = pointerRay(camera, canvas, x, y);
  const origin = new THREE.Vector3(...handle.outer);
  const inward = new THREE.Vector3(...handle.inward);
  const scale = inward.length();
  inward.normalize();
  const offset = origin.clone().sub(ray.origin);
  const alignment = ray.direction.dot(inward);
  if (Math.abs(alignment) >= Math.cos(2 * Math.PI / 180)) return null;
  const divisor = 1 - alignment * alignment;
  return (alignment * ray.direction.dot(offset) - inward.dot(offset)) / divisor / scale;
}
