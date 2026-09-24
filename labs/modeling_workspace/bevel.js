// Bevel works on source polygons. Display triangulation is never an edit edge.
import { edgesOf, looseParts, meshPart, remapFaceAttributes, materialSlots, appendMesh } from './mesh_data.js';
const add = (a, b) => a.map((value, axis) => value + b[axis]);
const sub = (a, b) => a.map((value, axis) => value - b[axis]);
const mul = (a, scalar) => a.map((value) => value * scalar);
const dot = (a, b) => a.reduce((sum, value, axis) => sum + value * b[axis], 0);
const cross = (a, b) => [
  a[1] * b[2] - a[2] * b[1],
  a[2] * b[0] - a[0] * b[2],
  a[0] * b[1] - a[1] * b[0],
];
const length = (a) => Math.sqrt(dot(a, a));
const unit = (a) => mul(a, 1 / (length(a) || 1));
const distance = (a, b) => length(sub(a, b));
const mix = (a, b, factor) => add(a, mul(sub(b, a), factor));
const average = (points) =>
  mul(points.reduce((sum, point) => add(sum, point), [0, 0, 0]), 1 / points.length);
const edgeKey = (a, b) => (a < b ? `${a}:${b}` : `${b}:${a}`);
const cross2 = (a, b, c) =>
  (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);

function normal(mesh, face) {
  const result = [0, 0, 0];
  const points = face.vs.map((index) => mesh.v[index]);
  for (let i = 0; i < points.length; i++) {
    const a = points[i], b = points[(i + 1) % points.length];
    result[0] += (a[1] - b[1]) * (a[2] + b[2]);
    result[1] += (a[2] - b[2]) * (a[0] + b[0]);
    result[2] += (a[0] - b[0]) * (a[1] + b[1]);
  }
  return unit(result);
}

function frame(mesh, face) {
  const origin = mesh.v[face.vs[0]], n = normal(mesh, face);
  const u = unit(cross(Math.abs(n[1]) > 0.95 ? [0, 0, 1] : [0, 1, 0], n));
  const v = cross(n, u);
  const points = face.vs.map((index) => {
    const delta = sub(mesh.v[index], origin);
    return [dot(delta, u), dot(delta, v)];
  });
  const scale = Math.max(1e-6, ...points.flat().map(Math.abs));
  return { origin, n, points, scale, eps: Math.max(1e-15, scale ** 2 * 1e-12) };
}

function warped(mesh, face) {
  if (face.vs.length <= 3) return false;
  const { origin, n, scale } = frame(mesh, face);
  return face.vs.some((index) =>
    Math.abs(dot(sub(mesh.v[index], origin), n)) > Math.max(1e-6, scale * 1e-5));
}

function triangles(mesh, face) {
  if (face.vs.length < 3) return [];
  const { n, points, eps } = frame(mesh, face);
  if (length(n) < 0.5) return [];
  const slots = face.vs.map((_, index) => index), result = [];
  const area = points.reduce((sum, point, index) => {
    const next = points[(index + 1) % points.length];
    return sum + point[0] * next[1] - point[1] * next[0];
  }, 0);
  const sign = area < 0 ? -1 : 1;
  let guard = slots.length ** 2;
  while (slots.length > 3 && guard-- > 0) {
    let ear = -1;
    for (let i = 0; i < slots.length; i++) {
      const a = slots[(i + slots.length - 1) % slots.length];
      const b = slots[i], c = slots[(i + 1) % slots.length];
      if (sign * cross2(points[a], points[b], points[c]) <= eps) continue;
      const inside = (p) =>
        sign * cross2(points[a], points[b], p) >= -eps &&
        sign * cross2(points[b], points[c], p) >= -eps &&
        sign * cross2(points[c], points[a], p) >= -eps;
      if (slots.some((slot) => slot !== a && slot !== b && slot !== c &&
          inside(points[slot]))) continue;
      if (slots.length === 4) {
        const rest = slots.filter((_, index) => index !== i);
        if (Math.abs(cross2(points[rest[0]], points[rest[1]], points[rest[2]])) <= eps)
          continue;
      }
      ear = i;
      result.push([face.vs[a], face.vs[b], face.vs[c]]);
      break;
    }
    if (ear < 0) return [];
    slots.splice(ear, 1);
  }
  if (slots.length !== 3 ||
      Math.abs(cross2(points[slots[0]], points[slots[1]], points[slots[2]])) <= eps)
    return [];
  result.push(slots.map((slot) => face.vs[slot]));
  return result;
}

function rawEdges(mesh) {
  const edges = new Map();
  for (const face of mesh.f)
    face.vs.forEach((a, index) => {
      const b = face.vs[(index + 1) % face.vs.length], key = edgeKey(a, b);
      if (!edges.has(key)) edges.set(key, { key, a, b, faces: [] });
      edges.get(key).faces.push(face.id);
    });
  return edges;
}

function check(mesh) {
  const faces = new Map(mesh.f.map((face) => [face.id, face]));
  for (const face of mesh.f)
    if (new Set(face.vs).size !== face.vs.length ||
        triangles(mesh, face).length !== face.vs.length - 2)
      throw Error("Bevel would create a degenerate face.");
  for (const edge of rawEdges(mesh).values()) {
    if (edge.faces.length !== 2) throw Error("Bevel requires a closed manifold mesh.");
    const sameDirection = (face) => face.vs.some((a, index) =>
      a === edge.a && face.vs[(index + 1) % face.vs.length] === edge.b);
    if (sameDirection(faces.get(edge.faces[0])) ===
        sameDirection(faces.get(edge.faces[1])))
      throw Error("Adjacent face directions disagree.");
  }
}

function bevelGeometry(source, keys, requested, segments) {
  const originalEdges = rawEdges(source);
  check(source);
  const faces = new Map(source.f.map((face) => [face.id, face]));
  const chosen = [...new Set(keys)].map((key) => originalEdges.get(key));
  if (!chosen.length || chosen.some((edge) => !edge))
    throw Error("Select an edge to bevel.");
  if (chosen.some((edge) => edge.faces.some((id) => warped(source, faces.get(id)))))
    throw Error("An adjacent face is warped.");
  const angled = chosen.filter((edge) =>
    dot(normal(source, faces.get(edge.faces[0])),
      normal(source, faces.get(edge.faces[1]))) < 0.99999);
  if (!angled.length) throw Error("Selected edges are flat.");
  const chosenKeys = new Set(angled.map((edge) => edge.key));
  const touched = new Set(angled.flatMap((edge) => [edge.a, edge.b]));
  const offsets = new Map();
  for (const face of source.f) {
    const n = normal(source, face);
    for (let j = 0; j < face.vs.length; j++) {
      const index = face.vs[j];
      const prev = face.vs[(j + face.vs.length - 1) % face.vs.length];
      const next = face.vs[(j + 1) % face.vs.length];
      const p = source.v[index];
      const a = unit(sub(p, source.v[prev]));
      const b = unit(sub(source.v[next], p));
      const da = chosenKeys.has(edgeKey(prev, index)) ? 1 : 0;
      const db = chosenKeys.has(edgeKey(index, next)) ? 1 : 0;
      let q = p;
      if (da || db) {
        const denominator = dot(cross(a, b), n);
        if (Math.abs(denominator) < 1e-7)
          throw Error("A selected edge meets a collinear split.");
        const A = add(p, mul(cross(n, a), da));
        const B = add(p, mul(cross(n, b), db));
        q = add(A, mul(a, dot(cross(sub(B, A), b), n) / denominator));
      }
      offsets.set(`${face.id}:${index}`, sub(q, p));
    }
  }
  let limit = Infinity;
  for (const face of source.f)
    face.vs.forEach((a, index) => {
      const b = face.vs[(index + 1) % face.vs.length];
      const edge = sub(source.v[b], source.v[a]);
      const size = length(edge);
      const rate = dot(sub(offsets.get(`${face.id}:${b}`),
        offsets.get(`${face.id}:${a}`)), mul(edge, 1 / size));
      if (rate < -1e-9) limit = Math.min(limit, size / -rate * 0.98);
    });
  const width = Math.min(requested, limit);
  if (width < 1e-6) throw Error("No room for a bevel at this width.");
  const positions = new Map();
  for (const face of source.f)
    for (const index of face.vs)
      positions.set(`${face.id}:${index}`,
        add(source.v[index], mul(offsets.get(`${face.id}:${index}`), width)));
  const result = { v: [], f: [] }, registry = new Map(), created = [];
  const vertex = (point) => {
    const key = point.map((value) => Math.round(value / 1e-8)).join(",");
    if (!registry.has(key)) {
      registry.set(key, result.v.length);
      result.v.push([...point]);
    }
    return registry.get(key);
  };
  for (const face of source.f) {
    let vs = [];
    face.vs.forEach((index, j) => {
      const prev = face.vs[(j + face.vs.length - 1) % face.vs.length];
      const next = face.vs[(j + 1) % face.vs.length];
      const q = positions.get(`${face.id}:${index}`);
      if (touched.has(index) && !chosenKeys.has(edgeKey(prev, index)) &&
          !chosenKeys.has(edgeKey(index, next))) {
        for (const edge of [originalEdges.get(edgeKey(prev, index)),
          originalEdges.get(edgeKey(index, next))]) {
          const other = edge.faces.find((id) => id !== face.id);
          vs.push(vertex(positions.get(`${other}:${index}`) || q));
        }
      } else vs.push(vertex(q));
    });
    vs = vs.filter((index, j) => index !== vs[(j + vs.length - 1) % vs.length]);
    result.f.push({ id: face.id, vs, parent: face.parent });
  }
  const cornerArcs = new Map();
  for (const edge of angled) {
    const first = faces.get(edge.faces[0]);
    const slot = first.vs.findIndex((a, index) =>
      edgeKey(a, first.vs[(index + 1) % first.vs.length]) === edge.key);
    const endpoints = [first.vs[slot], first.vs[(slot + 1) % first.vs.length]];
    const n0 = normal(source, first), n1 = normal(source, faces.get(edge.faces[1]));
    const angle = Math.acos(Math.max(-1, Math.min(1, dot(n0, n1))));
    const arcs = endpoints.map((index) => {
      const p0 = positions.get(`${edge.faces[0]}:${index}`);
      const p1 = positions.get(`${edge.faces[1]}:${index}`);
      const dn = sub(n1, n0);
      const radius = dot(sub(p1, p0), dn) / dot(dn, dn);
      const arc = {
        p0, p1, radius,
        c0: sub(p0, mul(n0, radius)),
        c1: sub(p1, mul(n1, radius)),
      };
      if (!cornerArcs.has(index)) cornerArcs.set(index, []);
      cornerArcs.get(index).push(arc);
      return arc;
    });
    let row = arcs.map((arc) => vertex(arc.p0));
    for (let step = 1; step <= segments; step++) {
      const factor = step / segments;
      const next = arcs.map((arc) => {
        if (step === segments) return vertex(arc.p1);
        const direction = mul(add(mul(n0, Math.sin((1 - factor) * angle)),
          mul(n1, Math.sin(factor * angle))), 1 / Math.sin(angle));
        return vertex(add(mix(arc.c0, arc.c1, factor), mul(direction, arc.radius)));
      });
      const id = `bevel:${result.f.length}`;
      created.push(result.f.length);
      result.f.push({ id, vs: [row[1], row[0], next[0], next[1]], parent: first.parent });
      row = next;
    }
  }
  const resultFaces = new Map(result.f.map((face) => [face.id, face]));
  const boundary = [...rawEdges(result).values()]
    .filter((edge) => edge.faces.length === 1)
    .map((edge) => {
      const face = resultFaces.get(edge.faces[0]);
      const slot = face.vs.findIndex((index, j) =>
        edgeKey(index, face.vs[(j + 1) % face.vs.length]) === edge.key);
      return [face.vs[(slot + 1) % face.vs.length], face.vs[slot]];
    });
  const addCorner = (vs) => {
    const id = `corner:${result.f.length}`;
    created.push(result.f.length);
    const parent = result.f.find(face => face.vs.includes(vs[0]))?.parent ?? 0;
    result.f.push({ id, vs, parent });
  };
  while (boundary.length) {
    const [a, b] = boundary.shift(), loop = [a, b];
    while (loop.at(-1) !== a) {
      const candidates = boundary.flatMap((edge, index) =>
        edge[0] === loop.at(-1) ? [index] : []);
      if (candidates.length !== 1) throw Error("Bevel corner cannot be joined.");
      const [edge] = boundary.splice(candidates[0], 1);
      loop.push(edge[1]);
      if (loop.length > 1000) throw Error("Bevel boundary is too large.");
    }
    loop.pop();
    if (loop.length < 3) continue;
    const cap = { vs: loop }, points = loop.map((index) => result.v[index]);
    if (!warped(result, cap)) {
      addCorner(loop);
      continue;
    }
    const centroid = average(points);
    const sourceVertex = [...touched].sort((x, y) =>
      distance(source.v[x], centroid) - distance(source.v[y], centroid))[0];
    const arcs = cornerArcs.get(sourceVertex) || [];
    const centers = arcs.flatMap((arc) => [arc.c0, arc.c1]);
    const center = average(centers);
    const radius = centers.length ? Math.abs(arcs[0].radius) : 0;
    const spherical = radius > 1e-7 &&
      centers.every((point) => distance(point, center) < 1e-6) &&
      points.every((point) => Math.abs(distance(point, center) - radius) < 1e-6);
    if (!spherical) {
      const pieces = triangles(result, cap);
      if (pieces.length !== loop.length - 2)
        throw Error("Bevel corner cannot form a valid surface.");
      pieces.forEach(addCorner);
      continue;
    }
    const corners = loop.flatMap((index, j) =>
      arcs.some((arc) => distance(result.v[index], arc.p0) < 1e-7 ||
        distance(result.v[index], arc.p1) < 1e-7) ? [j] : []);
    if (corners.length === 3 && loop.length === segments * 3 &&
        corners.every((j, index) =>
          (corners[(index + 1) % 3] - j + loop.length) % loop.length === segments)) {
      const ring = loop.slice(corners[0]).concat(loop.slice(0, corners[0]));
      const directions = [0, segments, 2 * segments].map((j) =>
        unit(sub(result.v[ring[j]], center)));
      const grid = new Map(), at = (i, j) => grid.get(`${i}:${j}`), n = segments;
      for (let i = 0; i <= n; i++)
        for (let j = 0; j <= n - i; j++) {
          let index;
          if (j === 0) index = ring[i];
          else if (i === 0) index = ring[(3 * n - j) % (3 * n)];
          else if (i + j === n) index = ring[n + j];
          else {
            const direction = unit(add(mul(directions[0], 1 - (i + j) / n),
              add(mul(directions[1], i / n), mul(directions[2], j / n))));
            index = vertex(add(center, mul(direction, radius)));
          }
          grid.set(`${i}:${j}`, index);
        }
      for (let i = 0; i < n; i++)
        for (let j = 0; j < n - i; j++) {
          addCorner([at(i, j), at(i + 1, j), at(i, j + 1)]);
          if (i + j < n - 1)
            addCorner([at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)]);
        }
      continue;
    }
    const pole = unit(sub(centroid, center));
    let ring = loop;
    const rings = Math.max(1, Math.ceil(segments / 2));
    for (let step = 1; step < rings; step++) {
      const factor = step / rings;
      const next = points.map((point) => vertex(add(center,
        mul(unit(mix(unit(sub(point, center)), pole, factor)), radius))));
      ring.forEach((index, j) => {
        const k = (j + 1) % ring.length;
        addCorner([index, ring[k], next[k]]);
        addCorner([index, next[k], next[j]]);
      });
      ring = next;
    }
    const tip = vertex(add(center, mul(pole, radius)));
    ring.forEach((index, j) => addCorner([index, ring[(j + 1) % ring.length], tip]));
  }
  check(result);
  return { vertices: result.v, faces: result.f.map((face) => face.vs),
    parents: result.f.map(face => face.parent),
    createdFaces: created,
    width, clamped: width < requested - 1e-6 };
}

function bevelPart(object, selectedEdges, width, segments) {
  if (!object?.visible) return { error: "Select a visible mesh." };
  if (!Number.isFinite(width) || width < 0 ||
      !Number.isInteger(segments) || segments < 1 || segments > 8)
    return { error: "Invalid bevel width or segments." };
  const source = {
    v: object.vertices,
    f: object.faces.map((vs, index) => ({ id: `source:${index}`, vs, parent: index })),
  };
  const keys = [...rawEdges(source).keys()];
  const selected = [...new Set(selectedEdges)].map((index) => keys[index]);
  if (!selected.length || selected.some((key) => key === undefined))
    return { error: "Select an edge to bevel." };
  if (width < 1e-6)
    return { object: structuredClone(object), faces: [], width: 0, clamped: false };
  try {
    const result = bevelGeometry(source, selected, width, segments);
    const output = { ...structuredClone(object), vertices: result.vertices, faces: result.faces };
    const wireVertices = new Map();
    for (const index of new Set((object.looseEdges || []).flat())) {
      const point = object.vertices[index];
      let mapped = output.vertices.findIndex(v => distance(v, point) < 1e-10);
      if (mapped < 0) { mapped = output.vertices.length; output.vertices.push([...point]); }
      wireVertices.set(index, mapped);
    }
    output.looseEdges = (object.looseEdges || []).map(edge => edge.map(i => wireVertices.get(i)));
    remapFaceAttributes(object, output, result.parents);
    return { object: output, faces: result.createdFaces,
      width: result.width, clamped: result.clamped };
  } catch (error) {
    return { error: error.message };
  }
}

export function bevelMesh(object, selectedEdges, width, segments = 1) {
  if (!object?.visible) return { error: 'Select a visible mesh.' };
  if (!Number.isFinite(width) || width < 0 || !Number.isInteger(segments) || segments < 1 || segments > 8)
    return { error: 'Invalid bevel width or segments.' };
  const edges = edgesOf(object), selected = new Set(selectedEdges.map(i => edges[i] && edgeKey(...edges[i])));
  if (!selected.size || selected.has(undefined)) return { error: 'Select an edge to bevel.' };
  if (width < 1e-6) return { object: structuredClone(object), faces: [], width: 0, clamped: false };
  const output = { ...structuredClone(object), vertices: [], faces: [], looseEdges: [],
    materials: structuredClone(materialSlots(object)), faceMaterials: [] };
  if (object.faceUVs) output.faceUVs = [];
  const created = [];
  const faceMap = [];
  let actualWidth = width;
  const groups = looseParts(object);
  const prepare = group => {
    const part = { ...structuredClone(object), ...meshPart(object, group.faces, group.vertices, group.edges) };
    const selectedLocal = edgesOf(part).flatMap(([a,b], i) => selected.has(edgeKey(group.vertices[a],group.vertices[b])) ? [i] : []);
    return { part, selectedLocal };
  };
  const prepared = groups.map(prepare);
  // All affected components use one clamped width, never separate hidden values.
  for (const {part, selectedLocal} of prepared) if (selectedLocal.length) {
    if (selectedLocal.some(i => i >= edgesOf({...part, looseEdges: []}).length))
      return {error: 'Bevel needs polygon edges; the selected wire has no adjoining faces.'};
    const result = bevelPart(part, selectedLocal, width, segments);
    if (result.error) return result;
    actualWidth = Math.min(actualWidth, result.width);
  }
  for (const [groupIndex, {part, selectedLocal}] of prepared.entries()) {
    const result = selectedLocal.length ? bevelPart(part, selectedLocal, actualWidth, segments) : { object: part, faces: [] };
    if (result.error) return result;
    const sourceFaces = groups[groupIndex].faces;
    sourceFaces.forEach((sourceFace, localFace) => {
      faceMap[sourceFace] = output.faces.length + localFace;
    });
    created.push(...result.faces.map(i => i + output.faces.length));
    appendMesh(output, result.object);
  }
  return { object: output, faces: created, faceMap, width: actualWidth, clamped: actualWidth < width - 1e-6 };
}
