export function faces(scene, ids = null) {
  return Object.entries(scene.componentSelection.byObject).filter(([objectId]) => !ids || ids.includes(objectId))
    .flatMap(([objectId, parts]) =>
    parts.faces.map(faceIndex => ({ objectId, faceIndex })));
}

export function participating(scene) {
  return scene.objects.filter(object => scene.objectSelection.ids.includes(object.id) && object.mesh);
}

export const edgeKey = (a, b) => [Math.min(a, b), Math.max(a, b)].join(':');

export function edges(mesh) {
  const result = new Set();
  for (const face of mesh.faces) for (let i = 0; i < face.verts.length; i++) {
    result.add(edgeKey(face.verts[i], face.verts[(i + 1) % face.verts.length]));
  }
  return [...result];
}

export function parts(scene, objectId) {
  return scene.componentSelection.byObject[objectId] ||= { vertices: [], edges: [], faces: [] };
}
