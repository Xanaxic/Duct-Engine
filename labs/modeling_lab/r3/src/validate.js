import { bounds, faceArea, faceNormal } from './mesh.js';
import { triangulateFace } from './triangulate.js';

function distance(a, b) { return Math.hypot(...a.map((value, axis) => value - b[axis])); }
function dot(a, b) { return a.reduce((sum, value, axis) => sum + value * b[axis], 0); }

export function validateBlockNormals(mesh) {
  const center = bounds(mesh).map(([low, high]) => (low + high) / 2);
  for (const face of mesh.faces) {
    const point = face.verts.reduce((sum, index) =>
      sum.map((value, axis) => value + mesh.vertices[index][axis]), [0, 0, 0])
      .map(value => value / face.verts.length);
    const outward = point.map((value, axis) => value - center[axis]);
    if (dot(faceNormal(mesh, face), outward) <= 0) return 'Inward Block normal';
  }
  return '';
}

export function validateMesh(mesh, closed = false) {
  const edges = new Map();
  for (let i = 0; i < mesh.vertices.length; i++) {
    for (let j = i + 1; j < mesh.vertices.length; j++) {
      if (distance(mesh.vertices[i], mesh.vertices[j]) < 1e-5) return 'Duplicate vertices';
    }
  }
  for (const face of mesh.faces) {
    if (face.verts.length < 3 || new Set(face.verts).size !== face.verts.length) return 'Repeated face vertex';
    const normal = faceNormal(mesh, face);
    if (faceArea(mesh, face) < 1e-8) return 'Zero-area face';
    const origin = mesh.vertices[face.verts[0]];
    const planar = face.verts.every(index =>
      Math.abs(dot(mesh.vertices[index].map((v, axis) => v - origin[axis]), normal)) < 1e-5);
    let triangleArea = 0;
    const triangles = triangulateFace(mesh, face);
    if (!triangles.length) return 'Triangulation failed';
    for (const triangle of triangles) {
      const [a, b, c] = triangle.map(index => mesh.vertices[index]);
      const u = b.map((v, axis) => v - a[axis]), v = c.map((value, axis) => value - a[axis]);
      const cross = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]];
      triangleArea += Math.hypot(...cross) / 2;
    }
    if (planar && Math.abs(triangleArea - faceArea(mesh, face)) >= 1e-6) {
      return 'Triangulation area mismatch';
    }
    for (let i = 0; i < face.verts.length; i++) {
      const a = face.verts[i], b = face.verts[(i + 1) % face.verts.length];
      if (distance(mesh.vertices[a], mesh.vertices[b]) < 1e-5) return 'Zero-length edge';
      const key = [a, b].sort((x, y) => x - y).join(':');
      edges.set(key, (edges.get(key) || 0) + 1);
      const start = mesh.vertices[a], end = mesh.vertices[b];
      const segment = end.map((value, axis) => value - start[axis]);
      const lengthSquared = dot(segment, segment);
      for (let vertex = 0; vertex < mesh.vertices.length; vertex++) {
        if (vertex === a || vertex === b) continue;
        const offset = mesh.vertices[vertex].map((value, axis) => value - start[axis]);
        const t = dot(offset, segment) / lengthSquared;
        if (t > 1e-6 && t < 1 - 1e-6 &&
            distance(mesh.vertices[vertex], start.map((value, axis) => value + t * segment[axis])) < 1e-5) {
          return 'T-junction';
        }
      }
    }
  }
  if ([...edges.values()].some(count => count > 2)) return 'Non-manifold edge';
  if (closed && [...edges.values()].some(count => count !== 2)) return 'Open edge';
  return '';
}
