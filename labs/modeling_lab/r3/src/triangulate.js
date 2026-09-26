import { faceNormal } from './mesh.js';

function projected(mesh, face) {
  const normal = faceNormal(mesh, face);
  const axis = normal.map(Math.abs).indexOf(Math.max(...normal.map(Math.abs)));
  return face.verts.map(index => {
    const point = mesh.vertices[index];
    return axis === 0 ? [point[1], point[2]] : axis === 1 ? [point[0], point[2]] : [point[0], point[1]];
  });
}

function cross(a, b, c) {
  return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
}

export function triangulateFace(mesh, face) {
  const points = projected(mesh, face);
  const remaining = face.verts.map((_, index) => index);
  const triangles = [];
  let signedArea = 0;
  for (let i = 0; i < points.length; i++) {
    const a = points[i], b = points[(i + 1) % points.length];
    signedArea += a[0] * b[1] - b[0] * a[1];
  }
  const winding = Math.sign(signedArea);
  if (!winding) return triangles;
  while (remaining.length > 3) {
    let ear = -1;
    for (let i = 0; i < remaining.length; i++) {
      const previous = remaining[(i + remaining.length - 1) % remaining.length];
      const current = remaining[i], next = remaining[(i + 1) % remaining.length];
      const area = cross(points[previous], points[current], points[next]) * winding;
      if (area <= 1e-10) continue;
      const contains = remaining.some(other => other !== previous && other !== current && other !== next &&
        cross(points[previous], points[current], points[other]) * winding >= -1e-10 &&
        cross(points[current], points[next], points[other]) * winding >= -1e-10 &&
        cross(points[next], points[previous], points[other]) * winding >= -1e-10);
      if (!contains) { ear = i; break; }
    }
    if (ear < 0) {
      // A collinear vertex may lie on an ear boundary. Remove it only from derived triangulation.
      const flat = remaining.findIndex((index, i) => Math.abs(cross(
        points[remaining[(i + remaining.length - 1) % remaining.length]], points[index],
        points[remaining[(i + 1) % remaining.length]])) < 1e-10);
      if (flat < 0) return [];
      remaining.splice(flat, 1);
      continue;
    }
    const indices = [remaining[(ear + remaining.length - 1) % remaining.length], remaining[ear],
      remaining[(ear + 1) % remaining.length]];
    triangles.push(indices.map(index => face.verts[index]));
    remaining.splice(ear, 1);
  }
  if (remaining.length === 3 && Math.abs(cross(...remaining.map(index => points[index]))) > 1e-10) {
    triangles.push(remaining.map(index => face.verts[index]));
  }
  return triangles;
}

export function triangulateMesh(mesh) {
  return mesh.faces.flatMap((face, faceIndex) => triangulateFace(mesh, face).map(verts => ({ verts, faceIndex })));
}
