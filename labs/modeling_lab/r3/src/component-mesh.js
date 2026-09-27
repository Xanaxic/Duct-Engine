import { faceArea } from './mesh.js';

export function normalizeMesh(mesh) {
  const canonical = mesh.vertices.map((point, index) => {
    for (let other = 0; other < index; other++) {
      if (Math.hypot(...point.map((value, axis) => value - mesh.vertices[other][axis])) < 1e-5) {
        return other;
      }
    }
    return index;
  });
  const root = index => canonical[index] === index ? index : root(canonical[index]);
  const faces = [];
  const faceMap = Array(mesh.faces.length).fill(-1);
  for (const [oldIndex, face] of mesh.faces.entries()) {
    const mapped = face.verts.map(root);
    const compact = [...new Set(mapped.filter((vertex, index) =>
      vertex !== mapped[(index + 1) % mapped.length]))];
    if (new Set(compact).size < 3) continue;
    const candidate = { ...face, verts: compact };
    if (faceArea(mesh, candidate) >= 1e-8) {
      faceMap[oldIndex] = faces.length;
      faces.push(candidate);
    }
  }
  const used = [...new Set(faces.flatMap(face => face.verts))].sort((a, b) => a - b);
  const indices = new Map(used.map((old, index) => [old, index]));
  mesh.vertices = used.map(index => mesh.vertices[index]);
  mesh.faces = faces.map(face => ({ ...face, verts: face.verts.map(index => indices.get(index)) }));
  return { vertexMap: canonical.map((_, old) => indices.get(root(old)) ?? -1), faceMap };
}
