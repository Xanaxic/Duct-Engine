import * as THREE from '/vendor/three.module.js';

const raycaster = new THREE.Raycaster();
const pointer = new THREE.Vector2();

export function pointerRay(camera, canvas, clientX, clientY) {
  const rect = canvas.getBoundingClientRect();
  pointer.set((clientX - rect.left) / rect.width * 2 - 1, -(clientY - rect.top) / rect.height * 2 + 1);
  raycaster.setFromCamera(pointer, camera);
  return raycaster.ray.clone();
}

export function pickFace(camera, canvas, faceMeshes, x, y) {
  const ray = pointerRay(camera, canvas, x, y);
  const hits = raycaster.intersectObjects(faceMeshes, false);
  const hit = hits[0];
  return hit ? { objectId: hit.object.userData.objectId, faceIndex: hit.object.userData.faceIndex,
    point: hit.point.toArray() } : null;
}

export function groundPoint(camera, canvas, x, y) {
  const ray = pointerRay(camera, canvas, x, y);
  const point = ray.intersectPlane(new THREE.Plane(new THREE.Vector3(0, 0, 1), 0), new THREE.Vector3());
  return point ? point.toArray() : null;
}

export function wallPoint(camera, canvas, x, y, normal, origin) {
  const ray = pointerRay(camera, canvas, x, y);
  const plane = new THREE.Plane().setFromNormalAndCoplanarPoint(
    new THREE.Vector3(...normal), new THREE.Vector3(...origin));
  const point = ray.intersectPlane(plane, new THREE.Vector3());
  return point ? point.toArray() : null;
}
