import {
  bindSelection,
  elementsFor,
  componentGroups,
  verticesFor,
  convertSelection,
} from "./component_selection.js";
import {
  Euler,
  Matrix4,
  Quaternion,
  Vector3,
} from "./vendor/three.module.min.js";
import {
  editMesh,
  meshOperationNames,
  connectionContext,
} from "./mesh_operations.js";
import { bevelMesh } from "./bevel.js";
import {
  edgesOf,
  edgeKey,
  looseParts,
  meshPart,
  selectionParts,
  materialParts,
  materialSlots,
  faceMaterialIndex,
  assignMaterial,
  remapFaceAttributes,
  appendMesh,
} from "./mesh_data.js";
export { edgesOf, looseParts } from "./mesh_data.js";

export const clone = (value) => structuredClone(value);
const radians = Math.PI / 180;
export const orientation = (object) =>
  new Quaternion().setFromEuler(
    new Euler(...object.rotation.map((value) => value * radians)),
  );
export const objectMatrix = (object) =>
  new Matrix4().compose(
    new Vector3(...object.position),
    orientation(object),
    new Vector3(...object.scale),
  );
export const worldPoint = (object, point) =>
  new Vector3(...point).applyMatrix4(objectMatrix(object));

function bevelEdgesFor(object, domain, elements) {
  if (domain === "edge") return [...elements];
  if (domain === "face") return faceBoundary(object, elements);
  const selected = new Set(elements);
  return edgesOf(object).flatMap(([a, b], index) =>
    selected.has(a) && selected.has(b) ? [index] : []);
}

// Topology edits carry source identities through the same transaction as geometry.
// An absent mapping drops that component; it never reuses an equal numeric index.
function mappedMeshSelection(source, results, type) {
  const components = {};
  const componentOrder = [];
  const missing = new Set();
  const affected = new Map(results.flatMap(({ input, result }) =>
    input.ids.map((id) => [id, { input, result }])),
  );
  const mapRef = ({ objectId, index }) => {
    const pair = affected.get(objectId);
    if (!pair) return { objectId, index };
    const { input, result } = pair;
    const original = source.objects.find((object) => object.id === objectId);
    const targetId = input.object.id;
    if (type === "dissolve") {
      if (source.domain === "edge") return null;
      missing.add("Dissolve");
      return null;
    }
    if (source.domain === "face") {
      if (type === "bridge") return null;
      const face = index + (input.faceOffsets?.[objectId] || 0);
      const mapped = result.faceMap?.[face];
      if (mapped === undefined) {
        missing.add(meshOperationNames[type]);
        return null;
      }
      return { objectId: targetId, index: mapped };
    }
    const offset = input.offsets?.[objectId] || 0;
    const vertex = (id) => result.vertexMap
      ? result.vertexMap[id + offset]
      : id + offset;
    if (source.domain === "vertex") {
      const mapped = vertex(index);
      if (mapped === undefined) {
        missing.add(meshOperationNames[type]);
        return null;
      }
      return { objectId: targetId, index: mapped };
    }
    const endpoints = edgesOf(original)[index];
    if (!endpoints) return null;
    const sourceEdge = endpoints.map((id) => id + offset);
    const descendants = result.edgeDescendants?.[edgeKey(...sourceEdge)] || [sourceEdge];
    return descendants.flatMap((segment) => {
      const mapped = segment.map((id) => result.vertexMap ? result.vertexMap[id] : id);
      if (mapped.some((v) => v === undefined) || mapped[0] === mapped[1]) return [];
      const edge = edgesOf(result.object).findIndex(([a, b]) =>
        edgeKey(a, b) === edgeKey(...mapped));
      if (edge >= 0) return [{ objectId: targetId, index: edge }];
      missing.add(meshOperationNames[type]);
      return [];
    });
  };
  for (const [objectId, indices] of Object.entries(source.components || {}))
    for (const index of indices) {
      const mapped = mapRef({ objectId, index });
      if (!mapped) continue;
      for (const ref of Array.isArray(mapped) ? mapped : [mapped])
        (components[ref.objectId] ||= []).push(ref.index);
    }
  for (const [objectId, indices] of Object.entries(components))
    components[objectId] = [...new Set(indices)];
  for (const ref of source.componentOrder || []) {
    const mapped = mapRef(ref);
    for (const entry of Array.isArray(mapped) ? mapped : mapped ? [mapped] : [])
      if (components[entry.objectId]?.includes(entry.index) &&
          !componentOrder.some((item) => item.objectId === entry.objectId && item.index === entry.index))
        componentOrder.push(entry);
  }
  const crossObject = results.some(({ input }) => input.ids.length > 1);
  return {
    components,
    componentOrder,
    active: crossObject ? results[0].input.object.id : source.active,
    selection: crossObject
      ? [results[0].input.object.id]
      : [...source.selection],
    missing: [...missing],
  };
}

// Move the coordinate origin while leaving every world-space vertex in place.
export function setObjectOrigin(object, position, source = object) {
  if (position.every((value, i) => value === source.position[i])) {
    object.vertices = source.vertices.map((vertex) => [...vertex]);
    object.position = [...position];
    return true;
  }
  const previous = objectMatrix(source);
  const next = objectMatrix({ ...source, position });
  if (next.determinant() === 0) return false;
  const transform = next.invert().multiply(previous);
  object.vertices = source.vertices.map((vertex) =>
    new Vector3(...vertex).applyMatrix4(transform).toArray(),
  );
  object.position = [...position];
  return true;
}

export const boxFaces = [
  [0, 3, 2, 1],
  [4, 5, 6, 7],
  [0, 1, 5, 4],
  [1, 2, 6, 5],
  [2, 3, 7, 6],
  [3, 0, 4, 7],
];

export function box(name, size, position, color = "#a6aaa9") {
  const [x, y, z] = size.map((n) => n / 2);
  return {
    id: crypto.randomUUID(),
    name,
    position,
    rotation: [0, 0, 0],
    scale: [1, 1, 1],
    color,
    visible: true,
    vertices: [
      [-x, -y, -z],
      [x, -y, -z],
      [x, y, -z],
      [-x, y, -z],
      [-x, -y, z],
      [x, -y, z],
      [x, y, z],
      [-x, y, z],
    ],
    faces: clone(boxFaces),
  };
}

export function plane(name, size, position) {
  const object = box(name, size, position);
  const [x, y] = size.map((n) => n / 2);
  object.vertices = [
    [-x, -y, 0],
    [x, -y, 0],
    [x, y, 0],
    [-x, y, 0],
  ];
  object.faces = [[0, 1, 2, 3]];
  return object;
}

export function cylinder(name, size, position, segments = 16) {
  const object = box(name, size, position);
  const count = Number.isFinite(segments)
    ? Math.max(4, Math.min(64, Math.round(segments)))
    : 16;
  const [radiusX, radiusY, height] = size.map((n) => n / 2);
  object.vertices = [];
  for (const z of [-height, height])
    for (let i = 0; i < count; i++) {
      const angle = (i * Math.PI * 2) / count;
      object.vertices.push([
        Math.cos(angle) * radiusX,
        Math.sin(angle) * radiusY,
        z,
      ]);
    }
  object.faces = [
    Array.from({ length: count }, (_, i) => count - i - 1),
    Array.from({ length: count }, (_, i) => count + i),
    ...Array.from({ length: count }, (_, i) => [
      i,
      (i + 1) % count,
      count + ((i + 1) % count),
      count + i,
    ]),
  ];
  return object;
}

// Analyze only the selected region; unrelated open or concave geometry is allowed.
export function extrusionRegion(object, selected, style = "region") {
  if (!object?.visible || !selected.length)
    return { error: "Select a face to extrude." };
  if (
    !object.faces ||
    !object.vertices ||
    selected.some((i) => !object.faces[i])
  )
    return { error: "Select valid faces to extrude." };
  if (style !== "region" && style !== "individual")
    return { error: "Choose Region or Individual faces." };

  const points = object.vertices.map((v) => worldPoint(object, v));
  const normals = new Map();
  for (const index of selected) {
    const face = object.faces[index];
    if (face.length < 3 || face.some((v) => !points[v]))
      return { error: "The selection contains an invalid face." };
    const normal = new Vector3();
    for (let i = 1; i < face.length - 1; i++)
      normal.add(
        points[face[i]]
          .clone()
          .sub(points[face[0]])
          .cross(points[face[i + 1]].clone().sub(points[face[0]])),
      );
    if (normal.lengthSq() < 1e-16)
      return { error: "The selection contains a face with no area." };
    normals.set(index, normal);
  }

  const chosen = new Set(selected);
  const edgeUses = new Map();
  object.faces.forEach((face, faceIndex) => {
    face.forEach((a, i) => {
      const b = face[(i + 1) % face.length];
      const key = [a, b].sort((x, y) => x - y).join(":");
      if (!edgeUses.has(key)) edgeUses.set(key, []);
      edgeUses.get(key).push({ a, b, faceIndex });
    });
  });
  const neighbors = new Map(selected.map((i) => [i, new Set()]));
  if (style === "region")
    for (const uses of edgeUses.values()) {
      const picked = uses.filter((use) => chosen.has(use.faceIndex));
      if (picked.length > 2)
        return { error: "The selected faces share a non-manifold edge." };
      if (picked.length === 2) {
        if (picked[0].a === picked[1].a)
          return { error: "The selected faces have inconsistent winding." };
        neighbors.get(picked[0].faceIndex).add(picked[1].faceIndex);
        neighbors.get(picked[1].faceIndex).add(picked[0].faceIndex);
      }
    }

  const groups = [],
    visited = new Set();
  for (const start of selected) {
    if (visited.has(start)) continue;
    const queue = [start],
      faces = [];
    while (queue.length) {
      const index = queue.pop();
      if (visited.has(index)) continue;
      visited.add(index);
      faces.push(index);
      queue.push(...neighbors.get(index));
    }
    const groupFaces = new Set(faces);
    const vertices = [...new Set(faces.flatMap((i) => object.faces[i]))];
    const boundary = [];
    for (const uses of edgeUses.values()) {
      const picked = uses.filter((use) => groupFaces.has(use.faceIndex));
      if (picked.length === 1) boundary.push([picked[0].a, picked[0].b]);
    }
    if (!boundary.length)
      return {
        error: "This closed selection has no perimeter. Use Individual faces.",
      };
    const normal = faces.reduce(
      (sum, index) => sum.add(normals.get(index)),
      new Vector3(),
    );
    if (normal.lengthSq() < 1e-16)
      return { error: "The face directions cancel. Use Individual faces." };
    normal.normalize();
    const origin = points[vertices[0]];
    const coplanar =
      vertices.every(
        (v) => Math.abs(points[v].clone().sub(origin).dot(normal)) < 1e-5,
      ) &&
      faces.every(
        (i) => normals.get(i).clone().normalize().dot(normal) > 0.99999,
      );
    const isolated = vertices.every((v) =>
      object.faces.every((face, i) => groupFaces.has(i) || !face.includes(v)),
    );
    const center = vertices
      .reduce((sum, v) => sum.add(points[v]), new Vector3())
      .divideScalar(vertices.length);
    groups.push({
      faces,
      vertices,
      boundary,
      normal: normal.toArray(),
      center: center.toArray(),
      capEligible: isolated && coplanar,
    });
  }
  return { groups, isolated: groups.some((group) => group.capEligible) };
}

export function extrusionStyleForSelection(groups, style) {
  if (style !== "region" || !groups.length) return style;
  const regions = groups.map(({ object, elements }) =>
    extrusionRegion(object, elements, "region"));
  if (!regions.some((region) => region.error ===
      "This closed selection has no perimeter. Use Individual faces.") ||
      regions.some((region) => region.error && region.error !==
        "This closed selection has no perimeter. Use Individual faces."))
    return style;
  return groups.every(({ object, elements }) =>
    !extrusionRegion(object, elements, "individual").error)
    ? "individual" : style;
}

export function extrudeMesh(
  object,
  selected,
  distance,
  closed = true,
  style = "region",
) {
  const region = extrusionRegion(object, selected, style);
  if (region.error) return region;
  if (!Number.isFinite(distance) || Math.abs(distance) > 10000)
    return { error: "Enter a distance between −10000 and 10000 m." };
  if (Math.abs(distance) < 1e-6) return { object: clone(object) };
  const result = clone(object);
  const inverse = objectMatrix(object).invert();
  result.materials = clone(materialSlots(object));
  result.faceMaterials = object.faces.map((_, i) =>
    faceMaterialIndex(object, i),
  );
  const outside = new Set([
    ...object.faces.flatMap((face, i) => (selected.includes(i) ? [] : face)),
    ...(object.looseEdges || []).flat(),
  ]);
  const vertexGroups = new Map();
  for (const group of region.groups)
    for (const v of group.vertices)
      vertexGroups.set(v, (vertexGroups.get(v) || 0) + 1);

  for (const group of region.groups) {
    const displacement = new Vector3(...group.normal).multiplyScalar(distance);
    for (const [a, b] of group.boundary)
      if (
        pointsAlong(
          worldPoint(object, object.vertices[a]),
          worldPoint(object, object.vertices[b]),
          displacement,
        )
      )
        return {
          error:
            "An edge runs along the extrusion direction. Use Individual faces.",
        };
    const capBottom = closed && group.capEligible;
    const boundaryVertices = new Set(group.boundary.flat());
    const top = new Map();
    for (const i of group.vertices) {
      const point = worldPoint(object, object.vertices[i])
        .add(displacement)
        .applyMatrix4(inverse)
        .toArray();
      // Reuse only an interior vertex with no remaining face at its old position.
      if (
        !capBottom &&
        !boundaryVertices.has(i) &&
        !outside.has(i) &&
        vertexGroups.get(i) === 1
      ) {
        result.vertices[i] = point;
        top.set(i, i);
      } else {
        top.set(i, result.vertices.length);
        result.vertices.push(point);
      }
    }
    for (const i of group.faces)
      result.faces[i] = object.faces[i].map((v) => top.get(v));
    const firstSide = result.faces.length;
    for (const [a, b] of group.boundary) {
      result.faces.push([a, b, top.get(b), top.get(a)]);
      const parent = group.faces.find(
        (i) => object.faces[i].includes(a) && object.faces[i].includes(b),
      );
      result.faceMaterials.push(faceMaterialIndex(object, parent));
      if (result.faceUVs) {
        const length = worldPoint(object, object.vertices[a]).distanceTo(
          worldPoint(object, object.vertices[b]),
        );
        result.faceUVs.push([
          [0, 0],
          [length, 0],
          [length, distance],
          [0, distance],
        ]);
      }
    }
    if (capBottom) {
      for (const i of group.faces) {
        result.faces.push([...object.faces[i]].reverse());
        result.faceMaterials.push(faceMaterialIndex(object, i));
        if (result.faceUVs)
          result.faceUVs.push(
            object.faceUVs[i] ? clone(object.faceUVs[i]).reverse() : null,
          );
      }
      if (distance < 0) {
        for (const i of group.faces) {
          result.faces[i].reverse();
          result.faceUVs?.[i]?.reverse();
        }
        for (let i = firstSide; i < result.faces.length; i++) {
          result.faces[i].reverse();
          result.faceUVs?.[i]?.reverse();
        }
      }
    }
  }
  return { object: result };
}

function pointsAlong(a, b, direction) {
  const edge = b.sub(a);
  return edge.lengthSq() < 1e-16 || edge.cross(direction).lengthSq() < 1e-16;
}

function edgeTopology(object) {
  const edges = edgesOf(object);
  const indices = new Map(edges.map(([a, b], i) => [edgeKey(a, b), i]));
  const incident = object.vertices.map(() => []);
  const facesByEdge = edges.map(() => []);
  const faceEdges = object.faces.map((face, faceIndex) =>
    face.map((a, i) => {
      const edge = indices.get(edgeKey(a, face[(i + 1) % face.length]));
      facesByEdge[edge].push(faceIndex);
      return edge;
    }),
  );
  edges.forEach(([a, b], index) => {
    incident[a].push(index);
    incident[b].push(index);
  });
  return { edges, incident, facesByEdge, faceEdges };
}

export function edgeLoop(object, seed, faceHint = null) {
  const topology = edgeTopology(object);
  if (!topology.edges[seed]) return [];
  const selected = new Set([seed]);
  const continuation = (current, vertex) => {
    const candidates = topology.incident[vertex].filter((i) => i !== current);
    if (candidates.length === 1) return candidates[0];

    const boundaryNeighbors = candidates.filter(
      (index) => topology.facesByEdge[index].length === 1,
    );
    if (
      topology.facesByEdge[current].length === 1 &&
      boundaryNeighbors.length === 1
    )
      return boundaryNeighbors[0];

    // At a three-way corner, the picked face disambiguates which side of
    // the edge the user meant to follow (including a four-sided cap).
    if (
      topology.incident[vertex].length === 3 &&
      topology.faceEdges[faceHint]?.includes(current)
    ) {
      const neighbor = topology.faceEdges[faceHint].find(
        (index) => index !== current && topology.edges[index].includes(vertex),
      );
      if (neighbor !== undefined) return neighbor;
    }

    // An n-gon boundary has one unambiguous neighbor at each corner.
    const polygonNeighbors = new Set();
    for (const faceIndex of topology.facesByEdge[current]) {
      if (object.faces[faceIndex].length <= 4) continue;
      const neighbor = topology.faceEdges[faceIndex].find(
        (index) => index !== current && topology.edges[index].includes(vertex),
      );
      if (neighbor !== undefined) polygonNeighbors.add(neighbor);
    }
    if (polygonNeighbors.size === 1) return [...polygonNeighbors][0];

    if (topology.incident[vertex].length !== 4) return null;
    const opposite = candidates.filter(
      (index) =>
        !topology.facesByEdge[index].some((face) =>
          topology.facesByEdge[current].includes(face),
        ),
    );
    return opposite.length === 1 ? opposite[0] : null;
  };

  for (const start of topology.edges[seed]) {
    let current = seed;
    let vertex = start;
    while (true) {
      const next = continuation(current, vertex);
      if (next === null || selected.has(next)) break;
      selected.add(next);
      vertex = topology.edges[next].find((v) => v !== vertex);
      current = next;
    }
  }
  return [...selected];
}

export function edgeRing(object, seed) {
  const topology = edgeTopology(object);
  if (!topology.edges[seed]) return [];
  const selected = new Set([seed]);
  const queue = [seed];
  while (queue.length) {
    const current = queue.pop();
    if (topology.facesByEdge[current].length > 2) continue;
    for (const faceIndex of topology.facesByEdge[current]) {
      const face = object.faces[faceIndex];
      if (face.length !== 4) continue;
      const faceEdges = topology.faceEdges[faceIndex];
      const opposite = faceEdges[(faceEdges.indexOf(current) + 2) % 4];
      if (selected.has(opposite)) continue;
      selected.add(opposite);
      queue.push(opposite);
    }
  }
  return [...selected];
}

// The seed is always an edge: it carries direction independently of selection mode.
export function topologySelection(
  object,
  domain,
  action,
  seed,
  faceHint = null,
) {
  if (domain === "face") {
    const topology = edgeTopology(object);
    if (!topology.edges[seed] || topology.facesByEdge[seed].length > 2)
      return [];
    const faces = new Set(),
      visited = new Set(),
      queue = [seed];
    while (queue.length) {
      const edge = queue.pop();
      if (visited.has(edge)) continue;
      visited.add(edge);
      if (topology.facesByEdge[edge].length > 2) continue;
      for (const face of topology.facesByEdge[edge]) {
        const ring = topology.faceEdges[face];
        if (ring.length !== 4) continue;
        faces.add(face);
        queue.push(ring[(ring.indexOf(edge) + 2) % 4]);
      }
    }
    return [...faces];
  }
  const indices =
    action === "loop"
      ? edgeLoop(object, seed, faceHint)
      : edgeRing(object, seed);
  const edges = edgesOf(object);
  return domain === "vertex"
    ? [...new Set(indices.flatMap((i) => edges[i]))]
    : indices;
}

// A cut follows opposite edges of quad faces. Its endpoints may meet a boundary
// or a non-quad face; those faces still receive the inserted boundary vertex.
export function loopCutPath(object, seed) {
  if (!object?.vertices || !object.faces) return null;
  const topology = edgeTopology(object);
  if (!topology.edges[seed]) return null;
  const directions = new Map([[seed, topology.edges[seed]]]);
  const faces = new Set();
  const segments = [];
  const pending = [seed];
  while (pending.length) {
    const edgeIndex = pending.shift();
    if (topology.facesByEdge[edgeIndex].length > 2) return null;
    const [u, v] = directions.get(edgeIndex);
    const a = object.vertices[u],
      b = object.vertices[v];
    if (!a || !b || a.every((value, axis) => Math.abs(value - b[axis]) < 1e-8))
      return null;
    for (const faceIndex of topology.facesByEdge[edgeIndex]) {
      const face = object.faces[faceIndex];
      if (face.length !== 4 || faces.has(faceIndex)) continue;
      if (new Set(face).size !== 4) return null;
      const slot = topology.faceEdges[faceIndex].indexOf(edgeIndex);
      const opposite = topology.faceEdges[faceIndex][(slot + 2) % 4];
      const from = face[slot],
        to = face[(slot + 1) % 4];
      const next =
        u === from && v === to
          ? [face[(slot + 3) % 4], face[(slot + 2) % 4]]
          : [face[(slot + 2) % 4], face[(slot + 3) % 4]];
      const known = directions.get(opposite);
      if (known && (known[0] !== next[0] || known[1] !== next[1])) return null;
      faces.add(faceIndex);
      segments.push([edgeIndex, opposite]);
      if (!known) {
        directions.set(opposite, next);
        pending.push(opposite);
      }
    }
  }
  if (!faces.size) return null;
  return {
    seed,
    edges: [...directions.keys()],
    directions: Object.fromEntries(directions),
    faces: [...faces],
    segments,
  };
}

export function loopCutFactorRange(count) {
  if (!Number.isInteger(count) || count < 1 || count > 32) return null;
  const halfSpan = (count - 1) / (2 * (count + 1));
  return [halfSpan + 0.02, 1 - halfSpan - 0.02];
}

export function loopCutPositions(count, factor) {
  const range = loopCutFactorRange(count);
  if (
    !range ||
    !Number.isFinite(factor) ||
    factor < range[0] ||
    factor > range[1]
  )
    return null;
  const step = 1 / (count + 1);
  return Array.from(
    { length: count },
    (_, index) => factor + (index - (count - 1) / 2) * step,
  );
}

export function loopCutMesh(object, path, factor, count = 1) {
  const positions = loopCutPositions(count, factor);
  if (!path || !positions)
    return { error: "Invalid loop cut position or count." };
  const topology = edgeTopology(object);
  const result = clone(object);
  const inserted = new Map();
  for (const index of path.edges) {
    const [a, b] = path.directions[index];
    const start = object.vertices[a],
      end = object.vertices[b];
    if (!start || !end) return { error: "The cut path changed." };
    const vertices = positions.map((position) => {
      const vertex = result.vertices.length;
      result.vertices.push(
        start.map((n, axis) => n + (end[axis] - n) * position),
      );
      return vertex;
    });
    inserted.set(index, vertices);
  }
  const cutFaces = new Set(path.faces);
  const newEdges = [];
  const parents = [];
  result.faces = object.faces.flatMap((face, faceIndex) => {
    const edges = topology.faceEdges[faceIndex];
    if (cutFaces.has(faceIndex)) {
      const slot = edges.findIndex((edge) => inserted.has(edge));
      const opposite = (slot + 2) % 4;
      const first = inserted.get(edges[slot]),
        second = inserted.get(edges[opposite]);
      if (slot < 0 || !first || !second) {
        parents.push(faceIndex);
        return [face];
      }
      const [a, b, c, d] = Array.from(
        { length: 4 },
        (_, i) => face[(slot + i) % 4],
      );
      const p =
        path.directions[edges[slot]][0] === a ? first : [...first].reverse();
      const q =
        path.directions[edges[opposite]][0] === d
          ? second
          : [...second].reverse();
      const firstSide = [a, ...p, b];
      const secondSide = [d, ...q, c];
      p.forEach((vertex, index) => newEdges.push([vertex, q[index]]));
      parents.push(...Array(count + 1).fill(faceIndex));
      return Array.from({ length: count + 1 }, (_, index) => [
        firstSide[index],
        firstSide[index + 1],
        secondSide[index + 1],
        secondSide[index],
      ]);
    }
    parents.push(faceIndex);
    return [
      face.flatMap((vertex, i) => {
        const additions = inserted.get(edges[i]);
        if (!additions) return [vertex];
        const [start] = path.directions[edges[i]];
        return [
          vertex,
          ...(start === vertex ? additions : [...additions].reverse()),
        ];
      }),
    ];
  });
  remapFaceAttributes(object, result, parents);
  const indices = new Map(
    edgesOf(result).map(([a, b], i) => [edgeKey(a, b), i]),
  );
  return {
    object: result,
    edges: newEdges.map(([a, b]) => indices.get(edgeKey(a, b))),
  };
}

export function faceBoundary(object, selectedFaces) {
  const topology = edgeTopology(object);
  const uses = new Map();
  for (const faceIndex of selectedFaces) {
    if (!topology.faceEdges[faceIndex]) continue;
    for (const edge of topology.faceEdges[faceIndex])
      uses.set(edge, (uses.get(edge) || 0) + 1);
  }
  return [...uses].filter(([, count]) => count === 1).map(([edge]) => edge);
}

export function bounds(object) {
  return [0, 1, 2].map((axis) => {
    const coordinates = object.vertices.length
      ? object.vertices.map((v) => v[axis])
      : [0];
    return { min: Math.min(...coordinates), max: Math.max(...coordinates) };
  });
}

export function starterScene() {
  const objects = [
    box("Loading platform", [3.6, 3, 1.5], [0, 0, 0.75]),
    box("Foundation", [3.85, 3.25, 0.18], [0, 0, 0.09], "#797e80"),
    ...[0, 1, 2, 3].map((i) =>
      box(
        `Step ${String(i + 1).padStart(2, "0")}`,
        [1.45, 0.62, (i + 1) * 0.3],
        [-2.6, -1.25 + i * 0.61, (i + 1) * 0.15],
        "#929899",
      ),
    ),
    box("Back wall", [8, 0.28, 3.7], [-0.9, 2.3, 1.85], "#697375"),
    box("Door recess", [1.9, 0.09, 2.9], [-2.7, 2.11, 1.45], "#40494b"),
    box("Support column", [0.52, 0.52, 3.7], [1.15, 1.9, 1.85], "#8a9292"),
  ];
  return {
    objects,
    selection: [objects[0].id],
    active: objects[0].id,
    mode: "object",
    domain: "face",
    elements: [],
  };
}

// The document owns geometry, selection and undo. UI/camera state remains outside history.
export class ModelingDocument extends EventTarget {
  constructor() {
    super();
    this.state = starterScene();
    this.past = [];
    this.future = [];
    this.transaction = null;
    this.mappingGaps = new Set();
  }
  get state() {
    return this.documentState;
  }
  set state(value) {
    this.documentState = bindSelection(value);
  }
  get componentGroups() {
    return componentGroups(this.state);
  }
  get componentCount() {
    return this.componentGroups.reduce((sum, g) => sum + g.elements.length, 0);
  }
  get canBevelSelection() {
    return this.componentGroups.length > 0 && this.componentGroups.every(({ object, elements }) =>
      bevelEdgesFor(object, this.state.domain, elements).length > 0);
  }
  clearComponents() {
    this.state.components = {};
    this.state.componentOrder = [];
  }
  changed() {
    this.dispatchEvent(new Event("change"));
  }
  get active() {
    return this.state.objects.find((o) => o.id === this.state.active);
  }
  snapshot() {
    return clone(this.state);
  }
  begin(label) {
    this.cancel();
    this.transaction = { label, before: this.snapshot() };
  }
  commit() {
    if (!this.transaction) return false;
    const { label, before, operation, replacing, recordNoop } = this.transaction;
    if (operation?.type === "loopCut") {
      this.state.domain = "edge";
      this.state.elements = [...(this.transaction.previewEdges || [])];
    }
    for (const gap of this.transaction.mappingGaps || [])
      this.mappingGaps.add(gap);
    this.transaction = null;
    // Selection-only changes do not create geometry undo records.
    const changed =
      JSON.stringify(before.objects) !== JSON.stringify(this.state.objects) ||
      recordNoop ||
      (replacing &&
        JSON.stringify(replacing.operation) !== JSON.stringify(operation));
    if (changed) {
      if (replacing) {
        if (
          !recordNoop &&
          JSON.stringify(replacing.before.objects) ===
          JSON.stringify(this.state.objects)
        )
          this.past.pop();
        else {
          replacing.after = this.snapshot();
          replacing.operation = clone(operation);
        }
      } else
        this.past.push({ label, before, after: this.snapshot(), operation });
      if (this.past.length > 80) this.past.shift();
      this.future = [];
    }
    this.changed();
    return changed;
  }
  recentOperation(type = null) {
    const entry = this.past.at(-1);
    return entry?.operation &&
      (!type || entry.operation.type === type) &&
      entry.operation.objectId === this.state.active &&
      this.state.mode === "modeling"
      ? entry
      : null;
  }
  get orderedElements() {
    const order = this.state.componentOrder;
    if (
      order?.length &&
      order.every((ref) =>
        elementsFor(this.state, ref.objectId).includes(ref.index),
      ) &&
      order.length === this.componentCount
    )
      return order
        .filter((ref) => ref.objectId === this.state.active)
        .map((ref) => ref.index);
    return [];
  }
  inputOrder(input, source = this.state) {
    const order = source.componentOrder;
    const count = componentGroups(source).reduce(
      (n, g) => n + g.elements.length,
      0,
    );
    if (
      order?.length === count &&
      order.every((ref) =>
        elementsFor(source, ref.objectId).includes(ref.index),
      )
    )
      return order
        .filter((ref) => input.ids.includes(ref.objectId))
        .map((ref) => (input.offsets?.[ref.objectId] || 0) + ref.index);
    return input.ids.length === 1 && input.object.id === this.state.active
      ? this.orderedElements
      : [];
  }
  meshInputs(type, source = this.state) {
    const groups = componentGroups(source);
    if (!groups.length) return [];
    if (!["bridge", "merge"].includes(type) || groups.length === 1)
      return groups.map(({ object, elements }) => ({
        object: clone(object),
        elements: [...elements],
        ids: [object.id],
      }));
    const target =
      groups.find((g) => g.object.id === source.active) || groups.at(-1);
    const object = clone(target.object),
      ids = groups.map((g) => g.object.id);
    const inverse = objectMatrix(object).invert();
    const offsets = {},
      faceOffsets = {};
    const ordered = [target, ...groups.filter((g) => g !== target)];
    for (const group of ordered) {
      const offset = group === target ? 0 : object.vertices.length;
      const faceOffset = group === target ? 0 : object.faces.length;
      offsets[group.object.id] = offset;
      faceOffsets[group.object.id] = faceOffset;
      if (group !== target) {
        const transform = inverse.clone().multiply(objectMatrix(group.object));
        appendMesh(
          object,
          group.object,
          (v) => new Vector3(...v).applyMatrix4(transform).toArray(),
          transform.determinant() < 0,
        );
      }
    }
    const edgeIndices = new Map(
      edgesOf(object).map(([a, b], i) => [edgeKey(a, b), i]),
    );
    const orderedSelection = groups.flatMap((g) =>
      g.elements.map((i) =>
        source.domain === "edge"
          ? edgeIndices.get(
              edgeKey(
                ...edgesOf(g.object)[i].map((v) => v + offsets[g.object.id]),
              ),
            )
          : i +
            (source.domain === "face"
              ? faceOffsets[g.object.id]
              : offsets[g.object.id]),
      ),
    );
    return [{ object, elements: orderedSelection, ids, offsets, faceOffsets }];
  }
  beginMeshEdit(type, settings, adjust = false, context = {}) {
    this.cancel();
    const recent = adjust && this.recentOperation(type);
    if (adjust && !recent) return false;
    const source = recent ? recent.before : this.state;
    const inputs = this.meshInputs(type, source),
      primary = inputs.find((i) => i.object.id === source.active) || inputs[0];
    if (source.mode !== "modeling" || !primary) return false;
    this.transaction = {
      label: meshOperationNames[type],
      before: this.snapshot(),
      source: clone(source),
      inputs,
      replacing: recent || null,
      operation: recent
        ? clone(recent.operation)
        : {
            ...settings,
            ...context,
            type,
            objectId: primary.object.id,
            domain: source.domain,
            elements: [...primary.elements],
            order: this.inputOrder(primary, source),
            materialOptions: materialSlots(primary.object).map((slot, i) => [
              i,
              slot.name,
            ]),
            ...connectionContext(
              primary.object,
              source.domain,
              primary.elements,
            ),
          },
    };
    return true;
  }
  previewMeshEdit(operation) {
    const transaction = this.transaction;
    if (!transaction?.inputs) return "No mesh operation is active.";
    const results = [];
    for (const input of transaction.inputs) {
      const result = editMesh(input.object, {
        ...operation,
        elements: input.elements,
      });
      if (result.error) return result.error;
      if (
        operation.type === "merge" && operation.method !== "distance" &&
        input.ids.length > 1 &&
        result.object.vertices.length === input.object.vertices.length
      )
        return "No vertices match the current weld distance. Adjust the distance or target selection.";
      results.push({ input, result });
    }
    if (operation.type === "merge" && operation.method === "distance" &&
        results.every(({ result }) => result.weldedVertices === 0)) {
      this.state = clone(transaction.source);
      transaction.operation = clone(operation);
      transaction.mergedVertices = 0;
      transaction.recordNoop = true;
      transaction.links = [];
      transaction.mappingGaps = [];
      this.changed();
      return null;
    }
    const state = clone(transaction.source);
    for (const { input, result } of results) {
      state.objects = state.objects.filter(
        (o) => !input.ids.includes(o.id) || o.id === input.object.id,
      );
      state.objects[state.objects.findIndex((o) => o.id === input.object.id)] =
        result.object;
    }
    const mapped = mappedMeshSelection(transaction.source, results, operation.type);
    state.components = mapped.components;
    state.componentOrder = mapped.componentOrder;
    state.active = mapped.active;
    state.selection = mapped.selection;
    this.state = state;
    transaction.operation = clone(operation);
    transaction.mergedVertices = operation.type === "merge" && operation.method === "distance"
      ? results.reduce((count, { result }) => count + result.weldedVertices, 0)
      : null;
    transaction.recordNoop = transaction.mergedVertices === 0;
    transaction.links = results[0].result.links || [];
    transaction.mappingGaps = mapped.missing;
    this.changed();
    return null;
  }
  beginBevel(adjust = false, whole = false, selected = null) {
    this.cancel();
    const recent = adjust && this.recentOperation("bevel");
    if (adjust && !recent) return false;
    const source = recent ? recent.before : this.state;
    const groups = whole
      ? [
          {
            object: source.objects.find((o) => o.id === source.active),
            elements: [],
          },
        ]
      : componentGroups(source);
    const inputs = groups
      .filter((g) => g.object?.visible)
      .map(({ object, elements }) => ({
        object: clone(object),
        edges: whole
          ? edgesOf(object).map((_, i) => i)
          : selected && object.id === source.active
            ? selected
            : bevelEdgesFor(object, source.domain, elements),
      }));
    if (
      source.mode !== "modeling" ||
      !inputs.length ||
      inputs.some((i) => !i.edges.length)
    )
      return false;
    const primary =
      inputs.find((i) => i.object.id === source.active) || inputs[0];
    this.transaction = {
      label: "Bevel edges",
      before: this.snapshot(),
      source: clone(source),
      inputs,
      replacing: recent || null,
      operation: recent
        ? clone(recent.operation)
        : {
            type: "bevel",
            objectId: primary.object.id,
            edges: [...primary.edges],
            whole,
            width: 0,
            segments: 2,
          },
    };
    return true;
  }
  previewBevel(width, segments = this.transaction?.operation?.segments || 2) {
    const t = this.transaction;
    if (t?.operation?.type !== "bevel") return "No bevel is active.";
    let results = t.inputs.map((input) => ({
      input,
      result: bevelMesh(input.object, input.edges, width, segments),
    }));
    const error = results.find((r) => r.result.error);
    if (error) return error.result.error;
    const actualWidth = Math.min(...results.map((r) => r.result.width));
    if (actualWidth !== width)
      results = t.inputs.map((input) => ({
        input,
        result: bevelMesh(input.object, input.edges, actualWidth, segments),
      }));
    const state = clone(t.source);
    t.mappingGaps = [];
    for (const { input, result } of results) {
      if (result.error) return result.error;
      state.objects[state.objects.findIndex((o) => o.id === input.object.id)] =
        result.object;
      const originalSelection = elementsFor(t.source, input.object.id);
      if (t.source.domain === "face") {
        const mapped = originalSelection.map((index) =>
          actualWidth < 1e-6 ? index : result.faceMap?.[index]);
        if (mapped.every((index) => index !== undefined))
          state.components[input.object.id] = mapped;
        else {
          delete state.components[input.object.id];
          t.mappingGaps.push("Bevel face selection");
        }
      } else if (actualWidth >= 1e-6) {
        delete state.components[input.object.id];
        t.mappingGaps.push(
          t.source.domain === "vertex"
            ? "Bevel vertex selection"
            : "Bevel edge selection",
        );
      }
    }
    state.selection = [...t.source.selection];
    state.componentOrder = t.source.componentOrder.flatMap((ref) => {
      if (!t.inputs.some((input) => input.object.id === ref.objectId))
        return [ref];
      const index = t.source.domain === "face"
        ? actualWidth < 1e-6 ? ref.index
          : results.find(({ input }) => input.object.id === ref.objectId)?.result.faceMap?.[ref.index]
        : actualWidth < 1e-6 ? ref.index : undefined;
      return index === undefined || !state.components[ref.objectId]?.includes(index)
        ? [] : [{ objectId: ref.objectId, index }];
    });
    this.state = state;
    t.previewFaces = this.state.elements;
    Object.assign(t.operation, {
      width: actualWidth,
      segments,
      clamped: actualWidth !== width,
    });
    this.changed();
    return null;
  }
  beginLoopCut(seed, adjust = false, objectId = null) {
    this.cancel();
    const recent = adjust && this.recentOperation("loopCut");
    if (adjust && !recent) return false;
    const source = recent ? recent.before : this.state;
    const targetId = recent?.operation?.objectId || objectId || source.active;
    const original = source.objects.find((o) => o.id === targetId);
    const path = loopCutPath(original, recent ? recent.operation.seed : seed);
    if (source.mode !== "modeling" || !path) return false;
    this.transaction = {
      label: "Loop cut",
      before: this.snapshot(),
      source: clone(source),
      replacing: recent || null,
      path,
      operation: recent
        ? clone(recent.operation)
        : {
            type: "loopCut",
            objectId: original.id,
            seed,
            factor: 0.5,
            count: 1,
          },
    };
    return true;
  }
  previewLoopCut(factor, count = this.transaction?.operation?.count || 1) {
    const transaction = this.transaction;
    if (transaction?.operation?.type !== "loopCut") return false;
    const original = transaction.source.objects.find(
      (object) => object.id === transaction.operation.objectId,
    );
    const result = loopCutMesh(original, transaction.path, factor, count);
    if (result.error) return false;
    const state = clone(transaction.source);
    if (state.domain !== "edge") convertSelection(state, "edge");
    const index = state.objects.findIndex(
      (object) => object.id === original.id,
    );
    state.objects[index] = result.object;
    state.active = original.id;
    state.selection = [...new Set([...state.selection, original.id])];
    state.components[original.id] = result.edges;
    state.componentOrder = state.componentOrder.filter(
      (ref) => ref.objectId !== original.id,
    );
    this.state = state;
    transaction.previewEdges = result.edges;
    transaction.operation.factor = factor;
    transaction.operation.count = count;
    this.changed();
    return true;
  }
  beginExtrusion(adjust = false, style = null) {
    this.cancel();
    const recent = adjust && this.recentOperation("extrude");
    if (adjust && !recent) return false;
    const source = recent ? recent.before : this.state,
      chosenStyle = style || recent?.operation?.style || "region";
    const inputs = componentGroups(source).map(({ object, elements }) => ({
      object: clone(object),
      faces: [...elements],
      region: extrusionRegion(object, elements, chosenStyle),
    }));
    if (
      source.mode !== "modeling" ||
      source.domain !== "face" ||
      !inputs.length ||
      inputs.some((i) => i.region.error)
    )
      return false;
    const primary =
      inputs.find((i) => i.object.id === source.active) || inputs[0];
    this.transaction = {
      label: "Extrude faces",
      before: this.snapshot(),
      source: clone(source),
      inputs,
      replacing: recent || null,
      operation: recent
        ? clone(recent.operation)
        : {
            type: "extrude",
            objectId: primary.object.id,
            faces: primary.faces,
            distance: 0,
            closed: inputs.some((i) => i.region.isolated),
            isolated: inputs.some((i) => i.region.isolated),
            style: chosenStyle,
          },
    };
    this.transaction.operation.style = chosenStyle;
    return true;
  }
  previewExtrusion(
    distance,
    closed = this.transaction?.operation?.closed,
    style = this.transaction?.operation?.style,
  ) {
    const t = this.transaction;
    if (t?.operation?.type !== "extrude") return "No extrusion is active.";
    const results = t.inputs.map((input) => ({
      input,
      region: extrusionRegion(input.object, input.faces, style),
      result: extrudeMesh(input.object, input.faces, distance, closed, style),
    }));
    const error = results.find((r) => r.result.error);
    if (error) return error.result.error;
    const state = clone(t.source);
    for (const { input, result } of results) {
      state.objects[state.objects.findIndex((o) => o.id === input.object.id)] =
        result.object;
    }
    t.mappingGaps = [];
    if (t.before.domain !== t.source.domain) {
      // A hidden Last Operation cannot map a later domain's components through
      // the original face extrusion. Keep the current domain, drop only those
      // affected objects, and never reuse their numeric indices.
      const affected = new Set(t.inputs.map((input) => input.object.id));
      state.domain = t.before.domain;
      state.components = clone(t.before.components);
      for (const id of affected) delete state.components[id];
      state.componentOrder = t.before.componentOrder.filter(
        (ref) => !affected.has(ref.objectId));
      state.selection = [...t.before.selection];
      state.active = t.before.active;
      t.mappingGaps = ["Extrude revision after domain change"];
    }
    this.state = state;
    const isolated = results.some((r) => r.region.isolated);
    Object.assign(t.operation, {
      distance: Math.abs(distance) < 1e-6 ? 0 : distance,
      closed: !!closed && isolated,
      isolated,
      style,
    });
    this.changed();
    return null;
  }
  cancel() {
    if (!this.transaction) return false;
    this.state = this.transaction.before;
    this.transaction = null;
    this.changed();
    return true;
  }
  execute(label, action) {
    this.begin(label);
    action(this.state);
    this.commit();
  }
  get canJoinObjects() {
    return (
      this.state.mode === "object" &&
      !this.transaction &&
      this.state.selection.includes(this.state.active) &&
      this.state.objects.filter((object) =>
        this.state.selection.includes(object.id),
      ).length > 1
    );
  }
  separationPlans(mode = "loose") {
    if (this.transaction) return [];
    const state = this.state;
    if (mode === "selection" && state.mode !== "modeling") return [];
    const sources =
      state.mode === "modeling"
        ? this.componentGroups.length
          ? this.componentGroups.map((g) => g.object)
          : mode === "selection"
            ? []
            : [this.active].filter(Boolean)
        : state.objects.filter((object) => state.selection.includes(object.id));
    return sources.flatMap((object) => {
      const parts =
        mode === "selection"
          ? selectionParts(object, state.domain, elementsFor(state, object.id))
          : mode === "material"
            ? materialParts(object)
            : looseParts(object).map((group) =>
                meshPart(object, group.faces, group.vertices, group.edges),
              );
      return parts.length > 1 ? [{ object, parts }] : [];
    });
  }
  separateObjects(mode = "loose") {
    const state = this.state,
      plans = this.separationPlans(mode);
    if (!plans.length) return [];
    const created = [];
    this.execute(
      mode === "selection"
        ? `Separate selected ${state.domain === "vertex" ? "vertices" : state.domain + "s"}`
        : mode === "material"
          ? "Separate by material"
          : "Separate loose parts",
      () => {
        for (const { object, parts } of plans) {
          const original = clone(object);
          Object.assign(object, parts[0]);
          for (let i = 1; i < parts.length; i++) {
            const part = {
              ...clone(original),
              ...parts[i],
              id: crypto.randomUUID(),
            };
            const base = `${original.name} part`;
            let suffix = i;
            while (state.objects.some((o) => o.name === `${base} ${suffix}`))
              suffix++;
            part.name = `${base} ${suffix}`;
            state.objects.push(part);
            created.push(part.id);
          }
        }
        if (state.mode === "modeling") {
          const changed = new Set(plans.map(({ object }) => object.id));
          for (const id of changed) delete state.components[id];
          state.componentOrder = state.componentOrder.filter(
            (ref) => !changed.has(ref.objectId));
          this.transaction.mappingGaps = ["Separate"];
        }
      },
    );
    return created;
  }
  moveOrigins(delta) {
    if (!this.transaction || this.state.mode !== "object") return;
    for (const original of this.transaction.before.objects) {
      if (!this.transaction.before.selection.includes(original.id)) continue;
      const object = this.state.objects.find((o) => o.id === original.id);
      setObjectOrigin(
        object,
        original.position.map((v, i) => v + delta[i]),
        original,
      );
    }
    this.changed();
  }
  centerOrigins(bottom = false) {
    if (this.transaction || this.state.mode !== "object") return;
    const objects = this.state.objects.filter(
      (object) =>
        this.state.selection.includes(object.id) && object.vertices.length,
    );
    if (!objects.length) return;
    this.execute(
      bottom ? "Origin to bottom center" : "Origin to geometry center",
      () => {
        for (const object of objects) {
          const points = object.vertices.map((v) => worldPoint(object, v));
          const position = [0, 1, 2].map((axis) => {
            const values = points.map((point) => point.getComponent(axis));
            const min = Math.min(...values),
              max = Math.max(...values);
            return bottom && axis === 2 ? min : (min + max) / 2;
          });
          setObjectOrigin(object, position);
        }
      },
    );
  }
  joinObjects() {
    if (!this.canJoinObjects) return null;
    const target = this.active;
    const targetMatrix = objectMatrix(target);
    if (targetMatrix.determinant() === 0)
      return "Cannot join into an object with zero scale. Choose another active object.";
    const inverse = targetMatrix.invert();
    const combined = clone(target);
    for (const object of this.state.objects) {
      if (object.id === target.id || !this.state.selection.includes(object.id))
        continue;
      const transform = inverse.clone().multiply(objectMatrix(object));
      appendMesh(
        combined,
        object,
        (vertex) => new Vector3(...vertex).applyMatrix4(transform).toArray(),
        transform.determinant() < 0,
      );
    }
    this.execute("Join objects", (state) => {
      Object.assign(target, combined);
      state.objects = state.objects.filter(
        (object) =>
          object.id === target.id || !state.selection.includes(object.id),
      );
      state.selection = [target.id];
      state.elements = [];
    });
    return null;
  }
  setMaterial(material) {
    if (this.transaction) return;
    const componentMode =
      this.state.mode === "modeling" && this.state.domain === "face";
    const groups = componentMode
      ? this.componentGroups
      : this.state.objects
          .filter((o) => this.state.selection.includes(o.id))
          .map((object) => ({ object, elements: null }));
    if (!groups.length) return;
    this.execute(
      componentMode ? "Assign face material" : "Assign object material",
      () => {
        for (const { object, elements } of groups)
          assignMaterial(object, material, elements);
      },
    );
  }
  undo() {
    if (this.transaction) {
      this.cancel();
      return;
    }
    const entry = this.past.pop();
    if (!entry) return;
    this.future.push(entry);
    this.restoreHistory(entry.before);
    this.changed();
  }
  redo() {
    this.cancel();
    const entry = this.future.pop();
    if (!entry) return;
    this.past.push(entry);
    this.restoreHistory(entry.after);
    this.changed();
  }
  restoreHistory(snapshot) {
    const { mode, domain } = this.state;
    this.state = clone(snapshot);
    this.state.mode = mode;
    this.state.domain =
      mode === "modeling" && snapshot.mode === "modeling"
        ? snapshot.domain
        : domain;
    if (snapshot.domain !== this.state.domain) this.clearComponents();
  }
  selectedVertices(object = this.active, state = this.state) {
    return object
      ? verticesFor(object, state.domain, elementsFor(state, object.id))
      : [];
  }
  move(delta) {
    if (!this.transaction) return;
    const before = this.transaction.before;
    if (before.mode === "object") {
      for (const object of this.state.objects)
        if (before.selection.includes(object.id)) {
          const original = before.objects.find((o) => o.id === object.id);
          object.position = original.position.map((v, i) => v + delta[i]);
        }
    } else
      for (const { object: original } of componentGroups(before)) {
        const object = this.state.objects.find((o) => o.id === original.id);
        const inverse = objectMatrix(original).invert();
        for (const index of this.selectedVertices(original, before)) {
          if (delta.every((v) => v === 0)) {
            object.vertices[index] = [...original.vertices[index]];
            continue;
          }
          object.vertices[index] = worldPoint(
            original,
            original.vertices[index],
          )
            .add(new Vector3(...delta))
            .applyMatrix4(inverse)
            .toArray();
        }
      }
    this.changed();
  }
  transform(kind, values, pivot) {
    if (kind === "move") return this.move(values);
    if (!this.transaction) return;
    const before = this.transaction.before;
    const rotation = new Quaternion().setFromEuler(
      new Euler(...values.map((v) => v * radians)),
    );
    if (before.mode === "object") {
      for (const object of this.state.objects) {
        if (!before.selection.includes(object.id)) continue;
        const original = before.objects.find((o) => o.id === object.id);
        if (kind === "rotate" && values.every((v) => v === 0)) {
          object.position = [...original.position];
          object.rotation = [...original.rotation];
          continue;
        }
        if (kind === "rotate") {
          object.position = new Vector3(...original.position)
            .sub(pivot)
            .applyQuaternion(rotation)
            .add(pivot)
            .toArray();
          const euler = new Euler().setFromQuaternion(
            rotation.clone().multiply(orientation(original)),
          );
          object.rotation = [euler.x, euler.y, euler.z].map((v) => v / radians);
        } else {
          // Local scale at each object's origin keeps object TRS free of shear.
          object.scale = original.scale.map((v, i) => v * values[i]);
        }
      }
    } else
      for (const { object: original } of componentGroups(before)) {
        const object = this.state.objects.find((o) => o.id === original.id);
        const matrix = objectMatrix(original),
          inverse = matrix.clone().invert();
        const basis = orientation(
            before.objects.find((o) => o.id === before.active) || original,
          ),
          inverseBasis = basis.clone().invert();
        for (const index of this.selectedVertices(original, before)) {
          if (values.every((v) => v === (kind === "scale" ? 1 : 0))) {
            object.vertices[index] = [...original.vertices[index]];
            continue;
          }
          const point = new Vector3(...original.vertices[index])
            .applyMatrix4(matrix)
            .sub(pivot);
          if (kind === "rotate") point.applyQuaternion(rotation);
          else
            point
              .applyQuaternion(inverseBasis)
              .multiply(new Vector3(...values))
              .applyQuaternion(basis);
          object.vertices[index] = point
            .add(pivot)
            .applyMatrix4(inverse)
            .toArray();
        }
      }
    this.changed();
  }
  selectObject(id, additive = false) {
    this.cancel();
    const s = this.state;
    this.clearComponents();
    if (!id) {
      s.selection = [];
      s.active = null;
      s.elements = [];
    } else if (additive && s.mode === "object") {
      s.selection = s.selection.includes(id)
        ? s.selection.filter((v) => v !== id)
        : [...s.selection, id];
      s.active = s.selection.at(-1) || null;
      s.elements = [];
    } else {
      s.selection = [id];
      s.active = id;
      s.elements = [];
    }
    this.changed();
  }
  selectElement(index, mode, objectId = this.state.active) {
    this.cancel();
    const previousOrder = [...(this.state.componentOrder || [])];
    const wasOrdered = previousOrder.length === this.componentCount;
    if (mode === "replace" || index === null) this.clearComponents();
    const state = this.state;
    if (index !== null) {
      const elements = elementsFor(state, objectId);
      const selected = elements.includes(index);
      if (mode !== "remove" || selected) state.active = objectId;
      const next = mode === "remove" || (mode === "toggle" && selected)
        ? elements.filter((v) => v !== index)
        : selected ? elements : [...elements, index];
      if (next.length) state.components[objectId] = next;
      else delete state.components[objectId];
      state.selection = this.componentGroups.map((g) => g.object.id);
      if (!next.length && state.selection.length)
        state.active = state.selection.at(-1);
      const refs = mode === "replace" ? [] : previousOrder.filter(
        (ref) => ref.objectId !== objectId || ref.index !== index,
      );
      if (mode === "replace" || wasOrdered) {
        if (next.includes(index)) refs.push({ objectId, index });
        state.componentOrder = refs;
      } else state.componentOrder = [];
    } else state.selection = [];
    this.changed();
  }
  flipSelectedNormals() {
    if (
      this.state.mode !== "modeling" ||
      this.state.domain !== "face" ||
      !this.componentCount
    )
      return;
    this.execute("Flip normals", () => {
      for (const { object, elements } of this.componentGroups)
        for (const face of elements) {
          object.faces[face].reverse();
          object.faceUVs?.[face]?.reverse();
        }
    });
  }
  deleteSelectedElements() {
    const { mode, domain } = this.state;
    if (mode !== "modeling" || !this.componentCount || this.transaction)
      return false;
    const parts = this.componentGroups.map(({ object, elements }) => {
      const selected = new Set(elements);
      const removedEdges = new Set(
        domain === "edge"
          ? edgesOf(object)
              .filter((_, index) => selected.has(index))
              .map(([a, b]) => edgeKey(a, b))
          : [],
      );
      const faceIndices = object.faces.flatMap((face, index) => {
        const remove =
          domain === "face"
            ? selected.has(index)
            : domain === "vertex"
              ? face.some((vertex) => selected.has(vertex))
              : face.some((vertex, i) =>
                  removedEdges.has(
                    edgeKey(vertex, face[(i + 1) % face.length]),
                  ),
                );
        return remove ? [] : [index];
      });
      const looseEdges = (object.looseEdges || []).filter(([a, b]) =>
        domain === "vertex"
          ? !selected.has(a) && !selected.has(b)
          : domain !== "edge" || !removedEdges.has(edgeKey(a, b)),
      );
      const usedBefore = new Set(edgesOf(object).flat());
      const isolated = object.vertices.flatMap((_, i) =>
        !usedBefore.has(i) && !(domain === "vertex" && selected.has(i))
          ? [i]
          : [],
      );
      const part = meshPart(object, faceIndices, isolated, looseEdges);
      return { object, part };
    });
    this.execute(
      `Delete ${domain === "vertex" ? "vertices" : domain + "s"}`,
      () => {
        for (const { object, part } of parts) Object.assign(object, part);
        this.clearComponents();
      },
    );
    return true;
  }
  selectedBoundaryEdges() {
    if (
      this.transaction ||
      this.state.mode !== "modeling" ||
      this.state.domain !== "face"
    )
      return [];
    return this.componentGroups.flatMap(({ object, elements }) =>
      faceBoundary(object, elements),
    );
  }
  selectBoundaryEdges() {
    if (!this.selectedBoundaryEdges().length) return false;
    const selection = {};
    for (const { object, elements } of this.componentGroups) {
      const edges = faceBoundary(object, elements);
      if (edges.length) selection[object.id] = edges;
    }
    this.state.components = selection;
    this.state.domain = "edge";
    this.changed();
    return true;
  }
  selectTopology(
    action,
    seeds,
    mode = "replace",
    faceHint = null,
    objectId = this.state.active,
  ) {
    const domain = this.state.domain;
    if (this.state.mode !== "modeling") return false;
    this.cancel();
    const object = this.state.objects.find((o) => o.id === objectId);
    if (!object || !seeds.length) return false;
    const indices = [
      ...new Set(
        seeds.flatMap((seed) =>
          topologySelection(
            object,
            domain,
            action,
            seed,
            seeds.length === 1 ? faceHint : null,
          ),
        ),
      ),
    ];
    if (!indices.length) return false;
    if (mode === "replace") this.clearComponents();
    this.state.active = objectId;
    const current = elementsFor(this.state, objectId);
    const next = mode === "remove"
      ? current.filter((index) => !indices.includes(index))
      : [...new Set([...current, ...indices])];
    if (next.length) this.state.components[objectId] = next;
    else delete this.state.components[objectId];
    this.state.selection = this.componentGroups.map((g) => g.object.id);
    this.state.componentOrder = [];
    this.changed();
    return true;
  }
}
