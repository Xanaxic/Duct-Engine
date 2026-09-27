export const clone = value => structuredClone(value);

export function emptyScene() {
  return { objects: [], objectSelection: { ids: [], primaryId: null },
    componentSelection: { mode: 'face', byObject: {}, activeObjectId: null }, nextBlockId: 1 };
}

export function addVertex(mesh, point) {
  const found = mesh.vertices.findIndex(vertex => vertex.every((coordinate, axis) =>
    Math.abs(coordinate - point[axis]) < 1e-7));
  if (found >= 0) return found;
  mesh.vertices.push(point.map(value => Math.round(value * 1e7) / 1e7));
  return mesh.vertices.length - 1;
}

export function addFace(mesh, points, material = 'Blockout Grey') {
  const verts = points.map(point => addVertex(mesh, point));
  if (new Set(verts).size >= 3) mesh.faces.push({ verts, material });
}

export function blockMesh(start, width, depth, height) {
  const x0 = start[0], x1 = x0 + width;
  const y0 = start[1], y1 = y0 + depth;
  const z0 = start[2], z1 = z0 + height;
  const mesh = { vertices: [], faces: [] };
  if (Math.abs(height) < 1e-8) {
    addFace(mesh, [[x0, y0, z0], [x1, y0, z0], [x1, y1, z0], [x0, y1, z0]]);
    return mesh;
  }
  addFace(mesh, [[x0, y1, z0], [x1, y1, z0], [x1, y0, z0], [x0, y0, z0]]);
  addFace(mesh, [[x0, y0, z1], [x1, y0, z1], [x1, y1, z1], [x0, y1, z1]]);
  addFace(mesh, [[x0, y0, z0], [x1, y0, z0], [x1, y0, z1], [x0, y0, z1]]);
  addFace(mesh, [[x1, y0, z0], [x1, y1, z0], [x1, y1, z1], [x1, y0, z1]]);
  addFace(mesh, [[x1, y1, z0], [x0, y1, z0], [x0, y1, z1], [x1, y1, z1]]);
  addFace(mesh, [[x0, y1, z0], [x0, y0, z0], [x0, y0, z1], [x0, y1, z1]]);
  return mesh;
}

export function bounds(mesh) {
  return [0, 1, 2].map(axis => [
    Math.min(...mesh.vertices.map(vertex => vertex[axis])),
    Math.max(...mesh.vertices.map(vertex => vertex[axis])),
  ]);
}

export function faceNormal(mesh, face) {
  const n = [0, 0, 0];
  for (let i = 0; i < face.verts.length; i++) {
    const a = mesh.vertices[face.verts[i]], b = mesh.vertices[face.verts[(i + 1) % face.verts.length]];
    n[0] += (a[1] - b[1]) * (a[2] + b[2]);
    n[1] += (a[2] - b[2]) * (a[0] + b[0]);
    n[2] += (a[0] - b[0]) * (a[1] + b[1]);
  }
  const length = Math.hypot(...n);
  return length ? n.map(value => value / length) : [0, 0, 0];
}

export function faceArea(mesh, face) {
  const normal = faceNormal(mesh, face);
  let area = 0;
  for (let i = 0; i < face.verts.length; i++) {
    const a = mesh.vertices[face.verts[i]], b = mesh.vertices[face.verts[(i + 1) % face.verts.length]];
    area += normal[0] * (a[1] * b[2] - a[2] * b[1]);
    area += normal[1] * (a[2] * b[0] - a[0] * b[2]);
    area += normal[2] * (a[0] * b[1] - a[1] * b[0]);
  }
  return Math.abs(area) / 2;
}

export function isAxisAlignedBox(mesh) {
  if (mesh.faces.length !== 6 || mesh.vertices.length !== 8) return false;
  const box = bounds(mesh);
  if (box.some(([low, high]) => high - low < 1e-6)) return false;
  return mesh.vertices.every(vertex => vertex.every((coordinate, axis) =>
    Math.abs(coordinate - box[axis][0]) < 1e-6 || Math.abs(coordinate - box[axis][1]) < 1e-6));
}
