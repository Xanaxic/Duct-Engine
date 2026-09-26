import { addFace, clone, faceNormal } from '../mesh.js';

const dot = (a, b) => a.reduce((sum, value, axis) => sum + value * b[axis], 0);
const near = (a, b) => Math.abs(a - b) < 1e-7;

function frame(mesh, face) {
  const normal = faceNormal(mesh, face);
  const u = [-normal[1], normal[0], 0];
  const points = face.verts.map(index => mesh.vertices[index]);
  const range = axis => [Math.min(...points.map(axis)), Math.max(...points.map(axis))];
  return { normal, u, point: points[0], uRange: range(point => dot(point, u)),
    vRange: range(point => point[2]) };
}

export function openingCandidate(mesh, faceIndex) {
  const frontFace = mesh.faces[faceIndex];
  if (!frontFace) return null;
  const front = frame(mesh, frontFace);
  if (Math.abs(front.normal[2]) >= 1e-4 || Math.hypot(...front.normal) < 0.9) return null;
  let nearest = null;
  for (let index = 0; index < mesh.faces.length; index++) {
    if (index === faceIndex) continue;
    const back = frame(mesh, mesh.faces[index]);
    if (dot(front.normal, back.normal) > -0.9999) continue;
    const distance = -dot(back.point.map((value, axis) => value - front.point[axis]), front.normal);
    if (distance <= 1e-6) continue;
    const backU = mesh.faces[index].verts.map(vertex => dot(mesh.vertices[vertex], front.u));
    const backV = mesh.faces[index].verts.map(vertex => mesh.vertices[vertex][2]);
    const uMin = Math.max(front.uRange[0], Math.min(...backU));
    const uMax = Math.min(front.uRange[1], Math.max(...backU));
    const vMin = Math.max(front.vRange[0], Math.min(...backV));
    const vMax = Math.min(front.vRange[1], Math.max(...backV));
    if (uMax - uMin < 0.16 || vMax - vMin < 0.16) continue;
    if (!nearest || distance < nearest.distance) nearest = {
      frontIndex: faceIndex, backIndex: index, front, back, distance,
      uMin, uMax, vMin, vMax,
    };
  }
  return nearest;
}

function clip(points, coordinate, limit, keepAbove) {
  const result = [];
  for (let i = 0; i < points.length; i++) {
    const a = points[i], b = points[(i + 1) % points.length];
    const av = coordinate(a), bv = coordinate(b);
    const insideA = keepAbove ? av >= limit - 1e-8 : av <= limit + 1e-8;
    const insideB = keepAbove ? bv >= limit - 1e-8 : bv <= limit + 1e-8;
    if (insideA) result.push(a);
    if (insideA !== insideB) {
      const t = (limit - av) / (bv - av);
      result.push(a.map((value, axis) => value + t * (b[axis] - value)));
    }
  }
  return result.filter((point, index) => !result.slice(0, index).some(other =>
    other.every((value, axis) => near(value, point[axis]))));
}

function cutFace(output, source, face, basis, uCuts, vCuts, material) {
  const original = face.verts.map(index => source.vertices[index]);
  for (let row = 0; row < 3; row++) {
    for (let column = 0; column < 3; column++) {
      if (row === 1 && column === 1) continue;
      const u0 = uCuts[column], u1 = uCuts[column + 1];
      const v0 = vCuts[row], v1 = vCuts[row + 1];
      if (u1 - u0 < 1e-8 || v1 - v0 < 1e-8) continue;
      let polygon = clip(original, point => dot(point, basis.u), u0, true);
      polygon = clip(polygon, point => dot(point, basis.u), u1, false);
      polygon = clip(polygon, point => point[2], v0, true);
      polygon = clip(polygon, point => point[2], v1, false);
      if (polygon.length >= 3) addFace(output, polygon, material);
    }
  }
}

function pointOn(frameValue, u, v) {
  const du = u - dot(frameValue.point, frameValue.u);
  return frameValue.point.map((coordinate, axis) =>
    coordinate + frameValue.u[axis] * du + (axis === 2 ? v - frameValue.point[2] : 0));
}

export function openingOutline(ctx) {
  if (!ctx.candidate) return [];
  const { front, uMin, vMin } = ctx.candidate;
  const u0 = uMin + ctx.params.offset, u1 = u0 + ctx.params.width;
  const v0 = vMin + ctx.params.sill, v1 = v0 + ctx.params.height;
  return [[u0, v0], [u1, v0], [u1, v1], [u0, v1]].map(([u, v]) => pointOn(front, u, v));
}

function addTunnelFace(mesh, points, desired, material) {
  const index = mesh.faces.length;
  addFace(mesh, points, material);
  if (mesh.faces.length === index) return;
  if (dot(faceNormal(mesh, mesh.faces[index]), desired) < 0) mesh.faces[index].verts.reverse();
}

function compact(mesh) {
  const used = [...new Set(mesh.faces.flatMap(face => face.verts))];
  const positions = new Map(used.map((index, compactIndex) => [index, compactIndex]));
  mesh.vertices = used.map(index => mesh.vertices[index]);
  for (const face of mesh.faces) face.verts = face.verts.map(index => positions.get(index));
}

export function eliminateTJunctions(mesh) {
  compact(mesh);
  for (const face of mesh.faces) {
    const repaired = [];
    for (let i = 0; i < face.verts.length; i++) {
      const a = face.verts[i], b = face.verts[(i + 1) % face.verts.length];
      const start = mesh.vertices[a], end = mesh.vertices[b];
      const edge = end.map((value, axis) => value - start[axis]);
      const lengthSquared = dot(edge, edge);
      repaired.push(a);
      const interior = [];
      for (let vertex = 0; vertex < mesh.vertices.length; vertex++) {
        if (vertex === a || vertex === b) continue;
        const difference = mesh.vertices[vertex].map((value, axis) => value - start[axis]);
        const t = dot(difference, edge) / lengthSquared;
        if (t <= 1e-6 || t >= 1 - 1e-6) continue;
        const error = Math.hypot(...difference.map((value, axis) => value - t * edge[axis]));
        if (error < 1e-6) interior.push({ vertex, t });
      }
      interior.sort((left, right) => left.t - right.t);
      repaired.push(...interior.map(item => item.vertex));
    }
    face.verts = repaired;
  }
}

export function openMesh(source, faceIndex, requested) {
  const candidate = openingCandidate(source, faceIndex);
  if (!candidate) return null;
  const { frontIndex, backIndex, front, back, uMin, uMax, vMin, vMax } = candidate;
  const width = Math.min(requested.width, uMax - uMin);
  const height = Math.min(requested.height, vMax - vMin);
  const offset = Math.max(0, Math.min(requested.offset, uMax - uMin - width));
  const sill = Math.max(0, Math.min(requested.sill, vMax - vMin - height));
  const u0 = uMin + offset, u1 = u0 + width, v0 = vMin + sill, v1 = v0 + height;
  const output = { vertices: clone(source.vertices), faces: [] };
  for (let index = 0; index < source.faces.length; index++) {
    const face = source.faces[index];
    if (index === frontIndex || index === backIndex) {
      const basis = index === frontIndex ? front : { ...back, u: front.u };
      const rangeU = index === frontIndex ? front.uRange : [
        Math.min(...face.verts.map(vertex => dot(source.vertices[vertex], front.u))),
        Math.max(...face.verts.map(vertex => dot(source.vertices[vertex], front.u))),
      ];
      cutFace(output, source, face, basis, [rangeU[0], u0, u1, rangeU[1]],
        [basis.vRange[0], v0, v1, basis.vRange[1]], face.material);
    } else output.faces.push(clone(face));
  }
  const f = (u, v) => pointOn(front, u, v);
  const g = (u, v) => pointOn({ ...back, u: front.u }, u, v);
  const material = source.faces[frontIndex].material;
  addTunnelFace(output, [f(u0, v0), g(u0, v0), g(u0, v1), f(u0, v1)], front.u, material);
  addTunnelFace(output, [f(u1, v0), f(u1, v1), g(u1, v1), g(u1, v0)], front.u.map(value => -value), material);
  addTunnelFace(output, [f(u0, v0), f(u1, v0), g(u1, v0), g(u0, v0)], [0, 0, 1], material);
  addTunnelFace(output, [f(u0, v1), g(u0, v1), g(u1, v1), f(u1, v1)], [0, 0, -1], material);
  eliminateTJunctions(output);
  return { mesh: output, width, height, sill, offset, candidate };
}

export default {
  id: 'opening', name: 'Opening', level: 'object',
  params: [
    { key: 'width', label: 'Width', unit: 'm', min: 0.16, step: 0.16 },
    { key: 'height', label: 'Height', unit: 'm', min: 0.16, step: 0.16 },
    { key: 'sill', label: 'Sill', unit: 'm', min: 0, step: 0.16 },
    { key: 'offset', label: 'Offset', unit: 'm', min: 0, step: 0.16 },
  ],
  unavailable(ctx) { return ctx.scene.selectedObjectIds.length ? '' : 'Opening: select a box'; },
  begin(ctx) { ctx.phase = 'hover'; ctx.params = { width: 0.16, height: 0.16, sill: 0, offset: 0 }; ctx.field = 0; ctx.typed = {}; },
  pointer(ctx, ev) {
    if (ev.type === 'move') ctx.cursorScreen = [ev.x, ev.y];
    if (ev.type === 'move' && ctx.phase === 'hover') ctx.hover = ev.hit;
    if (ev.type === 'down' && ctx.phase === 'hover' && ev.hit && ev.hit.candidate) {
      ctx.target = { objectId: ev.hit.objectId, faceIndex: ev.hit.faceIndex };
      ctx.candidate = ev.hit.candidate;
      ctx.start = ev.hit.point;
      ctx.phase = 'draw';
    } else if (ev.type === 'move' && ctx.phase === 'draw' && ev.wallPoint) {
      const candidate = ctx.candidate;
      const startU = dot(ctx.start, candidate.front.u), endU = dot(ev.wallPoint, candidate.front.u);
      const startV = ctx.start[2], endV = ev.wallPoint[2];
      const snapped = value => ev.snap ? Math.round(value / (ev.grid || 0.16)) * (ev.grid || 0.16) : value;
      const u0 = Math.max(candidate.uMin, Math.min(candidate.uMax, snapped(Math.min(startU, endU))));
      const u1 = Math.max(candidate.uMin, Math.min(candidate.uMax, snapped(Math.max(startU, endU))));
      let v0 = Math.max(candidate.vMin, Math.min(candidate.vMax, snapped(Math.min(startV, endV))));
      const v1 = Math.max(candidate.vMin, Math.min(candidate.vMax, snapped(Math.max(startV, endV))));
      if (!ev.ctrl && v0 - candidate.vMin <= 0.32 + 1e-7) v0 = candidate.vMin;
      for (const [key, value] of Object.entries({ width: u1 - u0, height: v1 - v0, sill: v0 - candidate.vMin,
        offset: u0 - candidate.uMin })) if (!(key in ctx.typed)) ctx.params[key] = value;
    } else if (ev.type === 'up' && ctx.phase === 'draw') ctx.phase = 'adjust';
  },
  build(ctx, params) {
    if (!ctx.target || params.width < 0.16 - 1e-7 || params.height < 0.16 - 1e-7) return clone(ctx.before);
    const scene = clone(ctx.before);
    const object = scene.objects.find(item => item.id === ctx.target.objectId);
    const result = openMesh(object.mesh, ctx.target.faceIndex, params);
    if (!result) return clone(ctx.before);
    object.mesh = result.mesh;
    return scene;
  },
};
