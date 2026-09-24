import {
  Vector2,
  Vector3,
  ShapeUtils,
  Matrix4,
  Euler,
  Quaternion,
} from "./vendor/three.module.min.js";
import {
  edgesOf,
  edgeKey,
  materialSlots,
  faceMaterialIndex,
} from "./mesh_data.js";

const clone = structuredClone;
const point = (a) => new Vector3(...a);
const epsilon = 1e-8;
const fail = (message) => {
  throw new Error(message);
};
export const meshOperationNames = {
  bridge: "Bridge",
  fill: "Fill",
  gridFill: "Grid fill",
  merge: "Merge",
  dissolve: "Dissolve",
};
export const isMeshOperation = (type) =>
  Object.hasOwn(meshOperationNames, type);

export function meshTopology(mesh) {
  const edges = edgesOf(mesh),
    byKey = new Map(edges.map((e, i) => [edgeKey(...e), i]));
  const uses = edges.map(() => []);
  mesh.faces.forEach((face, f) =>
    face.forEach((a, i) =>
      uses[byKey.get(edgeKey(a, face[(i + 1) % face.length]))].push({
        face: f,
        a,
        b: face[(i + 1) % face.length],
      }),
    ),
  );
  return { edges, uses, byKey };
}

// Ordered paths are extracted from connectivity, never from screen position or vertex numbering.
export function boundaryPaths(mesh, selectedEdges) {
  const topology = meshTopology(mesh),
    chosen = [...new Set(selectedEdges)];
  if (!chosen.length) fail("Select boundary edges.");
  const adjacent = new Map();
  for (const index of chosen) {
    const edge = topology.edges[index];
    if (!edge || topology.uses[index].length > 1)
      fail("The selection includes an interior or non-manifold edge.");
    for (const v of edge) {
      if (!adjacent.has(v)) adjacent.set(v, []);
      adjacent.get(v).push(index);
      if (adjacent.get(v).length > 2)
        fail("The selected boundary branches. Select separate chains.");
    }
  }
  const remaining = new Set(chosen),
    paths = [];
  while (remaining.size) {
    const seed = remaining.values().next().value;
    const component = new Set(),
      pending = [seed];
    while (pending.length) {
      const e = pending.pop();
      if (component.has(e)) continue;
      component.add(e);
      for (const v of topology.edges[e])
        for (const n of adjacent.get(v)) if (!component.has(n)) pending.push(n);
    }
    const vertices = [
      ...new Set([...component].flatMap((e) => topology.edges[e])),
    ];
    const endpoints = vertices.filter((v) => adjacent.get(v).length === 1);
    let v = endpoints[0] ?? topology.edges[seed][0];
    const path = { vertices: [v], closed: endpoints.length === 0, edges: [] };
    while (true) {
      const e = adjacent.get(v).find((e) => remaining.has(e));
      if (e === undefined) break;
      remaining.delete(e);
      path.edges.push(e);
      v = topology.edges[e].find((i) => i !== v);
      if (v === path.vertices[0]) break;
      path.vertices.push(v);
    }
    paths.push(path);
  }
  return paths;
}

export function connectionContext(mesh, domain, elements) {
  try {
    const { paths } = connectionSource(mesh, { domain, elements });
    return {
      boundaryCount: paths.length,
      closedBoundaries: paths.every((path) => path.closed),
    };
  } catch {
    return { boundaryCount: 0, closedBoundaries: false };
  }
}

function prepare(mesh) {
  const result = clone(mesh);
  result.materials = clone(materialSlots(mesh));
  result.faceMaterials = mesh.faces.map((_, i) => faceMaterialIndex(mesh, i));
  result.looseEdges ||= [];
  return result;
}
function normal(mesh, face) {
  const n = new Vector3();
  face.forEach((a, i) =>
    n.add(
      point(mesh.vertices[a]).cross(
        point(mesh.vertices[face[(i + 1) % face.length]]),
      ),
    ),
  );
  return n.normalize();
}
function area(mesh, face) {
  const sum = new Vector3(),
    a = point(mesh.vertices[face[0]]);
  for (let i = 1; i < face.length - 1; i++)
    sum.add(
      point(mesh.vertices[face[i]])
        .sub(a)
        .cross(point(mesh.vertices[face[i + 1]]).sub(a)),
    );
  return sum.length() / 2;
}
function frameFor(mesh, loop) {
  const origin = point(mesh.vertices[loop[0]]),
    n = normal(mesh, loop);
  if (n.lengthSq() < 0.5) fail("The boundary has no usable surface area.");
  const u = point(mesh.vertices[loop[1]]).sub(origin).normalize(),
    v = n.clone().cross(u).normalize();
  return {
    origin,
    n,
    u,
    v,
    project: (index) => {
      const p = point(mesh.vertices[index]).sub(origin);
      return new Vector2(p.dot(u), p.dot(v));
    },
  };
}
function crosses(a, b, c, d) {
  const turn = (x, y, z) =>
    (y.x - x.x) * (z.y - x.y) - (y.y - x.y) * (z.x - x.x);
  return (
    turn(a, b, c) * turn(a, b, d) < -epsilon * epsilon &&
    turn(c, d, a) * turn(c, d, b) < -epsilon * epsilon
  );
}
function validatePolygon(mesh, face) {
  const frame = frameFor(mesh, face),
    points = face.map(frame.project);
  for (let i = 0; i < points.length; i++)
    for (let j = i + 1; j < points.length; j++) {
      if (j === i + 1 || (i === 0 && j === points.length - 1)) continue;
      if (
        crosses(
          points[i],
          points[(i + 1) % points.length],
          points[j],
          points[(j + 1) % points.length],
        )
      )
        fail(
          "The result crosses itself. Adjust boundary pairing or split the region.",
        );
    }
}
function addFace(mesh, vertices, material = 0, uv = null) {
  if (new Set(vertices).size < 3 || area(mesh, vertices) < epsilon)
    fail("The result contains a zero-area face.");
  validatePolygon(mesh, vertices);
  mesh.faces.push(vertices);
  mesh.faceMaterials.push(material);
  if (mesh.faceUVs) mesh.faceUVs.push(uv);
  return mesh.faces.length - 1;
}
function removeFaces(mesh, removed) {
  mesh.faces = mesh.faces.filter((_, i) => !removed.has(i));
  mesh.faceMaterials = mesh.faceMaterials.filter((_, i) => !removed.has(i));
  if (mesh.faceUVs)
    mesh.faceUVs = mesh.faceUVs.filter((_, i) => !removed.has(i));
}
function boundarySelection(mesh, domain, elements) {
  const topology = meshTopology(mesh),
    selected = new Set(elements);
  if (domain === "edge") return [...elements];
  if (domain === "vertex")
    return topology.edges.flatMap(([a, b], i) =>
      selected.has(a) && selected.has(b) ? [i] : [],
    );
  return topology.edges.flatMap((_, i) =>
    topology.uses[i].filter((u) => selected.has(u.face)).length === 1
      ? [i]
      : [],
  );
}
function connectionSource(mesh, op) {
  const result = prepare(mesh),
    topology = meshTopology(mesh);
  const indices = boundarySelection(mesh, op.domain, op.elements);
  const keys = indices.map((i) => edgeKey(...topology.edges[i]));
  if (op.domain === "face") removeFaces(result, new Set(op.elements));
  const updated = meshTopology(result);
  // Removed face boundaries can become standalone edges.
  for (const i of indices)
    if (!updated.byKey.has(edgeKey(...topology.edges[i])))
      result.looseEdges.push(topology.edges[i]);
  const connected = meshTopology(result);
  const paths = boundaryPaths(
    result,
    keys.map((k) => connected.byKey.get(k)),
  );
  return { result, paths };
}
function orientCreated(mesh, first) {
  const t = meshTopology(mesh),
    orientation = new Map(),
    pending = [];
  const seed = (face, sign) => {
    if (orientation.has(face)) {
      if (orientation.get(face) !== sign)
        fail(
          "The connection would reverse a surface or create a twisted seam.",
        );
      return;
    }
    orientation.set(face, sign);
    pending.push(face);
  };
  for (const uses of t.uses) {
    if (uses.length > 2) fail("The result would create a non-manifold edge.");
    if (uses.length === 2 && uses.some((u) => u.face < first)) {
      const old = uses.find((u) => u.face < first),
        fresh = uses.find((u) => u.face >= first);
      if (fresh) seed(fresh.face, old.a === fresh.a ? -1 : 1);
    }
  }
  const propagate = () => {
    while (pending.length) {
      const f = pending.pop();
      for (let j = 0; j < mesh.faces[f].length; j++) {
        const a = mesh.faces[f][j],
          b = mesh.faces[f][(j + 1) % mesh.faces[f].length];
        const uses = t.uses[t.byKey.get(edgeKey(a, b))];
        const other = uses.find((u) => u.face !== f);
        if (other?.face >= first)
          seed(other.face, orientation.get(f) * (other.a === a ? -1 : 1));
      }
    }
  };
  propagate();
  for (let f = first; f < mesh.faces.length; f++) {
    if (!orientation.has(f)) {
      seed(f, 1);
      propagate();
    }
  }
  for (const [f, sign] of orientation)
    if (sign < 0) {
      mesh.faces[f].reverse();
      mesh.faceUVs?.[f]?.reverse();
    }
  const occupied = new Set(
    mesh.faces.flatMap((face) =>
      face.map((a, i) => edgeKey(a, face[(i + 1) % face.length])),
    ),
  );
  mesh.looseEdges = mesh.looseEdges.filter((e) => !occupied.has(edgeKey(...e)));
}
function pathPositions(mesh, path) {
  const vertices = path.vertices,
    lengths = [0],
    matrix = worldMatrix(mesh);
  for (let i = 1; i < vertices.length + (path.closed ? 1 : 0); i++)
    lengths.push(
      lengths.at(-1) +
        point(mesh.vertices[vertices[i - 1]])
          .applyMatrix4(matrix)
          .distanceTo(
            point(mesh.vertices[vertices[i % vertices.length]]).applyMatrix4(
              matrix,
            ),
          ),
    );
  const total = lengths.at(-1);
  if (total < epsilon) fail("A boundary has zero length.");
  return lengths.map((v) => v / total);
}
function splitEdge(mesh, a, b, index, t, edgeDescendants) {
  mesh.faces.forEach((face, f) => {
    const corner = face.findIndex(
      (v, i) =>
        (v === a && face[(i + 1) % face.length] === b) ||
        (v === b && face[(i + 1) % face.length] === a),
    );
    if (corner < 0) return;
    const factor = face[corner] === a ? t : 1 - t,
      uv = mesh.faceUVs?.[f];
    if (uv) {
      const x = uv[corner],
        y = uv[(corner + 1) % uv.length];
      uv.splice(
        corner + 1,
        0,
        x.map((v, j) => v + (y[j] - v) * factor),
      );
    }
    face.splice(corner + 1, 0, index);
  });
  const wire = mesh.looseEdges.findIndex(
    (e) => edgeKey(...e) === edgeKey(a, b),
  );
  if (wire >= 0) mesh.looseEdges.splice(wire, 1, [a, index], [index, b]);
  for (const segments of edgeDescendants?.values() || []) {
    const at = segments.findIndex((edge) => edgeKey(...edge) === edgeKey(a, b));
    if (at < 0) continue;
    const [start, end] = segments[at];
    segments.splice(at, 1, [start, index], [index, end]);
  }
}
function resample(mesh, path, parameters, edgeDescendants) {
  const positions = pathPositions(mesh, path),
    original = [...path.vertices],
    samples = [];
  for (let e = 0; e < positions.length - 1; e++) {
    const a = original[e],
      b = original[(e + 1) % original.length];
    let previous = a,
      previousT = 0;
    for (const t of parameters.filter(
      (t) => t >= positions[e] - epsilon && t < positions[e + 1] - epsilon,
    )) {
      const factor = (t - positions[e]) / (positions[e + 1] - positions[e]);
      if (factor < epsilon) {
        samples.push(a);
        continue;
      }
      const index = mesh.vertices.length;
      mesh.vertices.push(
        point(mesh.vertices[a]).lerp(point(mesh.vertices[b]), factor).toArray(),
      );
      splitEdge(
        mesh,
        previous,
        b,
        index,
        (factor - previousT) / (1 - previousT),
        edgeDescendants,
      );
      samples.push(index);
      previous = index;
      previousT = factor;
    }
  }
  if (!path.closed) samples.push(original.at(-1));
  return samples;
}
function pairedPaths(mesh, a, b, op, edgeDescendants) {
  if (a.closed !== b.closed) fail("Pair two open chains or two closed loops.");
  const matrix = worldMatrix(mesh);
  const score = (vertices) =>
    a.vertices.reduce(
      (sum, v, i) =>
        sum +
        point(mesh.vertices[v])
          .applyMatrix4(matrix)
          .distanceToSquared(
            point(
              mesh.vertices[
                vertices[
                  Math.round(
                    (i * (vertices.length - 1)) /
                      Math.max(1, a.vertices.length - 1),
                  )
                ]
              ],
            ).applyMatrix4(matrix),
          ),
      0,
    );
  let best = null;
  const topology = meshTopology(mesh);
  const boundaryDirection = (vertices) => {
    const uses =
      topology.uses[topology.byKey.get(edgeKey(vertices[0], vertices[1]))];
    return uses?.length === 1 ? (uses[0].a === vertices[0] ? 1 : -1) : 0;
  };
  const sourceDirection = boundaryDirection(a.vertices);
  for (const reverse of [false, true])
    for (
      let offset = 0;
      offset < (b.closed ? b.vertices.length : 1);
      offset++
    ) {
      const vertices = reverse ? [...b.vertices].reverse() : [...b.vertices];
      vertices.push(...vertices.splice(0, offset));
      if (sourceDirection && boundaryDirection(vertices) === sourceDirection)
        continue;
      const cost = score(vertices);
      if (!best || cost < best.cost) best = { vertices, cost };
    }
  if (!best)
    fail(
      "The boundaries have inconsistent surface winding. Correct their normals before connecting.",
    );
  let vertices = best.vertices;
  if (op.reverse) vertices.reverse();
  if (b.closed) {
    const shift =
      (((op.twist || 0) % vertices.length) + vertices.length) % vertices.length;
    vertices.push(...vertices.splice(0, shift));
  }
  b = { ...b, vertices };
  const parameters = [...pathPositions(mesh, a), ...pathPositions(mesh, b)]
    .sort((x, y) => x - y)
    .filter((v, i, arr) => i === 0 || v - arr[i - 1] > epsilon);
  return [
    resample(mesh, a, parameters, edgeDescendants),
    resample(mesh, b, parameters, edgeDescendants),
  ];
}
function selectedEdgeDescendants(mesh, op) {
  if (op.domain !== "edge") return new Map();
  const edges = edgesOf(mesh);
  return new Map(op.elements.map((index) => {
    const edge = edges[index];
    return [edgeKey(...edge), [edge]];
  }));
}
function orderedPairs(paths, mode) {
  if (paths.length < 2) fail("Select two boundary chains or loops.");
  if (mode === "pairs" && paths.length % 2)
    fail("Pairwise connection needs an even number of boundaries.");
  const pairs = [];
  for (let i = 0; i < paths.length - 1; i += mode === "pairs" ? 2 : 1)
    pairs.push([paths[i], paths[i + 1]]);
  if (mode === "closed" && paths.length > 2)
    pairs.push([paths.at(-1), paths[0]]);
  return pairs;
}
function refreshPath(mesh, path) {
  const topology = meshTopology(mesh),
    vertices = [];
  for (let i = 0; i < path.vertices.length - (path.closed ? 0 : 1); i++) {
    const a = path.vertices[i],
      b = path.vertices[(i + 1) % path.vertices.length];
    vertices.push(a);
    if (topology.byKey.has(edgeKey(a, b))) continue;
    const start = point(mesh.vertices[a]),
      delta = point(mesh.vertices[b]).sub(start),
      length = delta.lengthSq();
    const intermediate = mesh.vertices
      .flatMap((v, index) => {
        if (index === a || index === b) return [];
        const relative = point(v).sub(start),
          t = relative.dot(delta) / length;
        return t > epsilon &&
          t < 1 - epsilon &&
          relative.clone().addScaledVector(delta, -t).length() < epsilon
          ? [{ index, t }]
          : [];
      })
      .sort((x, y) => x.t - y.t);
    let previous = a;
    for (const candidate of intermediate)
      if (topology.byKey.has(edgeKey(previous, candidate.index))) {
        vertices.push(candidate.index);
        previous = candidate.index;
      }
    if (!topology.byKey.has(edgeKey(previous, b)))
      fail("A shared boundary changed during connection.");
  }
  if (!path.closed) vertices.push(path.vertices.at(-1));
  return { ...path, vertices };
}
function boundaryTangent(mesh, vertices, index, toward) {
  const vertex = vertices[index],
    adjacent = mesh.faces.filter((face) => face.includes(vertex));
  if (!adjacent.length) return toward.clone();
  const n = adjacent
    .reduce((sum, face) => sum.add(normal(mesh, face)), new Vector3())
    .normalize();
  const tangent = toward.clone().addScaledVector(n, -toward.dot(n));
  return tangent.lengthSq() > epsilon
    ? tangent.normalize().multiplyScalar(toward.length())
    : toward.clone();
}
function bridge(mesh, op) {
  const { result, paths } = connectionSource(mesh, op),
    pairs = orderedPairs(paths, op.connect),
    first = result.faces.length;
  const edgeDescendants = selectedEdgeDescendants(mesh, op);
  result.faceUVs ||= result.faces.map(() => null);
  const links = [];
  for (const [originalA, originalB] of pairs) {
    const a = refreshPath(result, originalA),
      b = refreshPath(result, originalB);
    const [av, bv] = pairedPaths(result, a, b, op, edgeDescendants),
      rows = [av];
    links.push(...av.map((v, i) => [v, bv[i]]));
    if (
      av.every(
        (v, i) =>
          point(result.vertices[v]).distanceTo(point(result.vertices[bv[i]])) <
          epsilon,
      )
    )
      fail("These boundaries coincide. Use Merge seams to weld them.");
    const center = av
      .reduce((v, i) => v.add(point(result.vertices[i])), new Vector3())
      .multiplyScalar(1 / av.length);
    const target = bv
      .reduce((v, i) => v.add(point(result.vertices[i])), new Vector3())
      .multiplyScalar(1 / bv.length);
    for (let row = 1; row <= op.cuts; row++) {
      const t = row / (op.cuts + 1),
        weight = t;
      rows.push(
        av.map((v, i) => {
          const start = point(result.vertices[v]),
            end = point(result.vertices[bv[i]]),
            direction = end.clone().sub(start);
          const p =
            op.curve === "smooth"
              ? start
                  .clone()
                  .multiplyScalar(2 * t * t * t - 3 * t * t + 1)
                  .addScaledVector(end, -2 * t * t * t + 3 * t * t)
                  .addScaledVector(
                    boundaryTangent(result, av, i, direction),
                    t * t * t - 2 * t * t + t,
                  )
                  .addScaledVector(
                    boundaryTangent(result, bv, i, direction),
                    t * t * t - t * t,
                  )
              : start.clone().lerp(end, weight);
          const radial = p.clone().sub(center.clone().lerp(target, weight));
          p.addScaledVector(radial, op.profile * Math.sin(Math.PI * t));
          const index = result.vertices.length;
          result.vertices.push(p.toArray());
          return index;
        }),
      );
    }
    rows.push(bv);
    for (let r = 0; r < rows.length - 1; r++)
      for (let i = 0; i < av.length - (a.closed ? 0 : 1); i++) {
        const j = (i + 1) % av.length;
        addFace(
          result,
          [rows[r][i], rows[r][j], rows[r + 1][j], rows[r + 1][i]],
          op.material ?? 0,
          [
            [i / av.length, r / (rows.length - 1)],
            [(i + 1) / av.length, r / (rows.length - 1)],
            [(i + 1) / av.length, (r + 1) / (rows.length - 1)],
            [i / av.length, (r + 1) / (rows.length - 1)],
          ],
        );
      }
  }
  orientCreated(result, first);
  return {
    object: result,
    domain: "face",
    elements: result.faces.flatMap((_, i) => (i >= first ? [i] : [])),
    links,
    edgeDescendants: Object.fromEntries(edgeDescendants),
  };
}

function inside(p, polygon) {
  let hit = false;
  for (let i = 0, j = polygon.length - 1; i < polygon.length; j = i++)
    if (
      polygon[i].y > p.y !== polygon[j].y > p.y &&
      p.x <
        ((polygon[j].x - polygon[i].x) * (p.y - polygon[i].y)) /
          (polygon[j].y - polygon[i].y) +
          polygon[i].x
    )
      hit = !hit;
  return hit;
}
function fillRegions(mesh, paths) {
  const regions = paths.map((path) => {
    validatePolygon(mesh, path.vertices);
    const frame = frameFor(mesh, path.vertices);
    return {
      ...path,
      frame,
      area: Math.abs(ShapeUtils.area(path.vertices.map(frame.project))),
      parent: null,
    };
  });
  for (let i = 0; i < regions.length; i++) {
    const a = regions[i];
    for (const b of regions.slice(i + 1)) {
      if (
        !b.vertices.every(
          (v) =>
            Math.abs(
              point(mesh.vertices[v]).sub(a.frame.origin).dot(a.frame.n),
            ) < 1e-5,
        )
      )
        continue;
      const first = a.vertices.map(a.frame.project),
        second = b.vertices.map(a.frame.project);
      const onSegment = (p, x, y) => {
        const delta = y.clone().sub(x),
          length = delta.lengthSq();
        const t = length ? p.clone().sub(x).dot(delta) / length : 0;
        return (
          t >= 0 &&
          t <= 1 &&
          p.distanceTo(x.clone().addScaledVector(delta, t)) < epsilon
        );
      };
      for (let j = 0; j < first.length; j++)
        for (let k = 0; k < second.length; k++) {
          const x = first[j],
            y = first[(j + 1) % first.length];
          const p = second[k],
            q = second[(k + 1) % second.length];
          if (
            crosses(x, y, p, q) ||
            onSegment(x, p, q) ||
            onSegment(y, p, q) ||
            onSegment(p, x, y) ||
            onSegment(q, x, y)
          )
            fail(
              "Fill boundaries intersect. Split or weld the crossing before filling.",
            );
        }
    }
  }
  for (const region of regions) {
    const candidates = regions.filter(
      (other) =>
        other !== region &&
        other.area > region.area + epsilon &&
        Math.abs(other.frame.n.dot(region.frame.n)) > 0.999 &&
        region.vertices.every(
          (v) =>
            Math.abs(
              point(mesh.vertices[v])
                .sub(other.frame.origin)
                .dot(other.frame.n),
            ) < 1e-5,
        ) &&
        inside(
          other.frame.project(region.vertices[0]),
          other.vertices.map(other.frame.project),
        ),
    );
    region.parent = candidates.sort((a, b) => a.area - b.area)[0] || null;
  }
  const depth = (region) => (region.parent ? 1 + depth(region.parent) : 0);
  return regions
    .filter((region) => depth(region) % 2 === 0)
    .map((region) => ({
      ...region,
      holes: regions.filter((r) => r.parent === region),
    }));
}
function fill(mesh, op) {
  if (op.domain === "face")
    fail("Select the open boundary in Edge or Vertex mode.");
  const { result, paths } = connectionSource(mesh, op);
  if (paths.some((p) => !p.closed)) fail("Fill needs closed boundary loops.");
  const first = result.faces.length;
  result.faceUVs ||= result.faces.map(() => null);
  for (const region of fillRegions(result, paths)) {
    const { frame } = region,
      contour = region.vertices.map(frame.project),
      holes = region.holes.map((h) => h.vertices.map(frame.project));
    const flat = [
      ...region.vertices,
      ...region.holes.flatMap((h) => h.vertices),
    ];
    const nonplanar = region.vertices.some(
      (v) =>
        Math.abs(point(result.vertices[v]).sub(frame.origin).dot(frame.n)) >
        1e-5,
    );
    if (!holes.length && !nonplanar && op.output !== "triangles")
      addFace(
        result,
        region.vertices,
        op.material ?? 0,
        contour.map((p) => p.toArray()),
      );
    else {
      const triangles = ShapeUtils.triangulateShape(contour, holes);
      if (!triangles.length)
        fail("The boundary cannot be filled without intersections.");
      for (const tri of triangles) {
        const face = tri.map((i) => flat[i]);
        addFace(
          result,
          face,
          op.material ?? 0,
          face.map((v) => frame.project(v).toArray()),
        );
      }
    }
  }
  orientCreated(result, first);
  return {
    object: result,
    domain: "face",
    elements: result.faces.flatMap((_, i) => (i >= first ? [i] : [])),
  };
}
function gridFill(mesh, op) {
  if (op.domain === "face")
    fail("Select a closed edge boundary for Grid fill.");
  const { result, paths } = connectionSource(mesh, op),
    first = result.faces.length;
  result.faceUVs ||= result.faces.map(() => null);
  for (const path of paths) {
    const loop = [...path.vertices],
      n = loop.length;
    if (!path.closed || n < 4 || n % 2)
      fail(
        "Grid fill needs a closed boundary with an even number of vertices.",
      );
    const w = op.span || Math.max(1, Math.floor(n / 4)),
      h = n / 2 - w;
    if (w < 1 || h < 1)
      fail("Span must leave at least one cell in both directions.");
    const offset = (((op.offset || 0) % n) + n) % n;
    loop.push(...loop.splice(0, offset));
    const grid = Array.from({ length: h + 1 }, () => Array(w + 1));
    for (let x = 0; x <= w; x++) {
      grid[0][x] = loop[x];
      grid[h][x] = loop[(2 * w + h - x) % n];
    }
    for (let y = 0; y <= h; y++) {
      grid[y][w] = loop[w + y];
      grid[y][0] = loop[(n - y) % n];
    }
    for (let y = 1; y < h; y++)
      for (let x = 1; x < w; x++) {
        const u = x / w,
          v = y / h;
        const p = point(result.vertices[grid[0][x]])
          .multiplyScalar(1 - v)
          .addScaledVector(point(result.vertices[grid[h][x]]), v)
          .addScaledVector(point(result.vertices[grid[y][0]]), 1 - u)
          .addScaledVector(point(result.vertices[grid[y][w]]), u);
        for (const [cx, cy, weight] of [
          [0, 0, (1 - u) * (1 - v)],
          [w, 0, u * (1 - v)],
          [0, h, (1 - u) * v],
          [w, h, u * v],
        ])
          p.addScaledVector(point(result.vertices[grid[cy][cx]]), -weight);
        grid[y][x] = result.vertices.length;
        result.vertices.push(p.toArray());
      }
    for (let y = 0; y < h; y++)
      for (let x = 0; x < w; x++)
        addFace(
          result,
          [grid[y][x], grid[y][x + 1], grid[y + 1][x + 1], grid[y + 1][x]],
          op.material ?? 0,
          [
            [x / w, y / h],
            [(x + 1) / w, y / h],
            [(x + 1) / w, (y + 1) / h],
            [x / w, (y + 1) / h],
          ],
        );
  }
  orientCreated(result, first);
  return {
    object: result,
    domain: "face",
    elements: result.faces.flatMap((_, i) => (i >= first ? [i] : [])),
  };
}

function worldMatrix(mesh) {
  return new Matrix4().compose(
    point(mesh.position),
    new Quaternion().setFromEuler(
      new Euler(...mesh.rotation.map((v) => (v * Math.PI) / 180)),
    ),
    point(mesh.scale),
  );
}
function vertexSelection(mesh, op) {
  return [
    ...new Set(
      op.domain === "vertex"
        ? op.elements
        : op.elements.flatMap(
            (i) => (op.domain === "edge" ? edgesOf(mesh) : mesh.faces)[i],
          ),
    ),
  ];
}
function remapVertices(mesh, groups) {
  const remap = mesh.vertices.map((_, i) => i),
    result = prepare(mesh),
    retained = [];
  const faceMap = [];
  for (const { vertices, position } of groups) {
    const target = vertices[0];
    for (const v of vertices) remap[v] = target;
    result.vertices[target] = position;
    retained.push(target);
  }
  const faces = [],
    materials = [],
    uvs = [],
    wires = [];
  mesh.faces.forEach((face, f) => {
    const mapped = face.map((v) => remap[v]),
      corners = [];
    mapped.forEach((v, i) => {
      if (v !== mapped[(i + mapped.length - 1) % mapped.length])
        corners.push(i);
    });
    const loop = corners.map((i) => mapped[i]);
    if (new Set(loop).size < 3) {
      if (new Set(loop).size === 2) wires.push([...new Set(loop)]);
      return;
    }
    if (new Set(loop).size !== loop.length)
      fail("The merge would fold a face onto itself. Split that face first.");
    if (area(result, loop) < epsilon) return;
    faceMap[f] = faces.length;
    faces.push(loop);
    materials.push(faceMaterialIndex(mesh, f));
    uvs.push(mesh.faceUVs?.[f] ? corners.map((i) => mesh.faceUVs[f][i]) : null);
  });
  result.faces = faces;
  result.faceMaterials = materials;
  if (mesh.faceUVs) result.faceUVs = uvs;
  const used = [...new Set(remap)],
    compact = new Map(used.map((v, i) => [v, i]));
  result.vertices = used.map((v) => result.vertices[v]);
  result.faces = faces.map((f) => f.map((v) => compact.get(v)));
  const surface = new Set(
    result.faces.flatMap((f) =>
      f.map((a, i) => edgeKey(a, f[(i + 1) % f.length])),
    ),
  );
  result.looseEdges = [
    ...new Map(
      [...(mesh.looseEdges || []), ...wires]
        .map((e) => e.map((v) => compact.get(remap[v])))
        .filter(([a, b]) => a !== b && !surface.has(edgeKey(a, b)))
        .map((e) => [edgeKey(...e), e]),
    ).values(),
  ];
  const topology = meshTopology(result);
  if (topology.uses.some((uses) => uses.length > 2))
    fail("The merge would create a non-manifold edge.");
  const seen = new Set();
  for (const face of result.faces) {
    const key = [...face].sort((a, b) => a - b).join(":");
    if (seen.has(key))
      fail(
        "The merge would create overlapping duplicate faces. Remove the interior faces first.",
      );
    seen.add(key);
  }
  return {
    object: result,
    domain: "vertex",
    elements: [...new Set(retained.map((v) => compact.get(v)))],
    vertexMap: remap.map((vertex) => compact.get(vertex)),
    faceMap,
  };
}
function merge(mesh, op) {
  const vertices = vertexSelection(mesh, op);
  if (
    op.method === "target" &&
    mesh.vertices[op.target] &&
    !vertices.includes(op.target)
  )
    vertices.push(op.target);
  if (vertices.length < 2) fail("Select at least two vertices.");
  const mean = (indices) =>
    indices
      .reduce((p, i) => p.add(point(mesh.vertices[i])), new Vector3())
      .multiplyScalar(1 / indices.length)
      .toArray();
  if (op.method === "seams") {
    const { result, paths } = connectionSource(mesh, op),
      pairs = orderedPairs(paths, "pairs"),
      groups = [];
    const edgeDescendants = selectedEdgeDescendants(mesh, op);
    for (const [a, b] of pairs) {
      const [av, bv] = pairedPaths(result, a, b, op, edgeDescendants);
      for (let i = 0; i < av.length; i++)
        groups.push({
          vertices: [bv[i], av[i]],
          position: point(result.vertices[av[i]])
            .lerp(point(result.vertices[bv[i]]), op.factor)
            .toArray(),
        });
    }
    return {
      ...remapVertices(result, groups),
      edgeDescendants: Object.fromEntries(edgeDescendants),
    };
  }
  if (["first", "last", "target"].includes(op.method)) {
    const target =
      op.method === "target"
        ? op.target
        : op.method === "first"
          ? op.order?.[0]
          : op.order?.at(-1);
    if (target === undefined || !mesh.vertices[target])
      fail(
        "This selection has no ordered target. Pick the target vertex explicitly.",
      );
    return remapVertices(mesh, [
      {
        vertices: [target, ...vertices.filter((v) => v !== target)],
        position: [...mesh.vertices[target]],
      },
    ]);
  }
  if (op.method === "center")
    return remapVertices(mesh, [{ vertices, position: mean(vertices) }]);
  const parent = new Map(vertices.map((v) => [v, v]));
  const root = (v) => {
    while (parent.get(v) !== v) v = parent.get(v);
    return v;
  };
  const unite = (a, b) => parent.set(root(a), root(b));
  if (op.method === "collapse") {
    for (const [a, b] of edgesOf(mesh))
      if (parent.has(a) && parent.has(b)) unite(a, b);
  } else {
    const matrix = worldMatrix(mesh),
      points = new Map(
        vertices.map((v) => [v, point(mesh.vertices[v]).applyMatrix4(matrix)]),
      );
    for (let i = 0; i < vertices.length; i++)
      for (let j = 0; j < i; j++)
        if (
          points.get(vertices[i]).distanceTo(points.get(vertices[j])) <=
          op.threshold
        )
          unite(vertices[i], vertices[j]);
  }
  const clusters = new Map();
  for (const v of vertices) {
    const r = root(v);
    if (!clusters.has(r)) clusters.set(r, []);
    clusters.get(r).push(v);
  }
  const groups = [...clusters.values()]
    .filter((v) => v.length > 1)
    .map((vertices) => ({ vertices, position: mean(vertices) }));
  if (!groups.length)
    return {
      object: clone(mesh),
      domain: op.domain,
      elements: [...op.elements],
      weldedVertices: 0,
    };
  const result = remapVertices(mesh, groups);
  return op.method === "distance"
    ? { ...result, weldedVertices: groups.reduce((count, group) =>
        count + group.vertices.length - 1, 0) }
    : result;
}

function dissolve(mesh, op) {
  const result = prepare(mesh),
    topology = meshTopology(mesh),
    chosen = new Set(op.elements),
    remove = new Set();
  for (let i = 0; i < topology.edges.length; i++) {
    const [a, b] = topology.edges[i],
      uses = topology.uses[i];
    const requested =
      op.domain === "edge"
        ? chosen.has(i)
        : op.domain === "face"
          ? uses.length === 2 && uses.every((u) => chosen.has(u.face))
          : chosen.has(a) || chosen.has(b);
    if (!requested || uses.length !== 2) continue;
    const [x, y] = uses.map((u) => u.face);
    if (
      op.preserveMaterial &&
      faceMaterialIndex(mesh, x) !== faceMaterialIndex(mesh, y)
    )
      continue;
    if (
      op.planar &&
      normal(mesh, mesh.faces[x]).angleTo(normal(mesh, mesh.faces[y])) >
        (op.angle * Math.PI) / 180
    )
      continue;
    if (op.preserveUV && mesh.faceUVs) {
      const same = [a, b].every((v) => {
        const u = mesh.faceUVs[x]?.[mesh.faces[x].indexOf(v)],
          w = mesh.faceUVs[y]?.[mesh.faces[y].indexOf(v)];
        return (
          (!u && !w) ||
          (u && w && u.every((n, j) => Math.abs(n - w[j]) < epsilon))
        );
      });
      if (!same) continue;
    }
    remove.add(i);
  }
  const parents = mesh.faces.map((_, i) => i),
    root = (i) => {
      while (parents[i] !== i) i = parents[i];
      return i;
    };
  for (const i of remove) {
    const [a, b] = topology.uses[i],
      left = root(a.face),
      right = root(b.face);
    if (left === right) continue;
    const protectedBorder = topology.uses.some(
      (uses, e) =>
        !remove.has(e) &&
        uses.length === 2 &&
        ((root(uses[0].face) === left && root(uses[1].face) === right) ||
          (root(uses[0].face) === right && root(uses[1].face) === left)),
    );
    if (!protectedBorder) parents[left] = right;
  }
  const groups = new Map();
  mesh.faces.forEach((_, i) => {
    const r = root(i);
    if (!groups.has(r)) groups.set(r, []);
    groups.get(r).push(i);
  });
  const replacement = [],
    materials = [],
    uvs = [],
    affectedFaces = [],
    affectedVertices = new Set(vertexSelection(mesh, op));
  for (const faces of groups.values()) {
    if (faces.length === 1) {
      const f = faces[0];
      replacement.push([...mesh.faces[f]]);
      materials.push(faceMaterialIndex(mesh, f));
      uvs.push(clone(mesh.faceUVs?.[f] || null));
      continue;
    }
    const selected = new Set(faces),
      edges = topology.edges.flatMap((e, i) =>
        topology.uses[i].filter((u) => selected.has(u.face)).length === 1
          ? [e]
          : [],
      );
    const boundaryMesh = { ...mesh, faces: [], looseEdges: edges },
      paths = boundaryPaths(
        boundaryMesh,
        edgesOf(boundaryMesh).map((_, i) => i),
      );
    for (const region of fillRegions(mesh, paths)) {
      const flat = [
        ...region.vertices,
        ...region.holes.flatMap((h) => h.vertices),
      ];
      const polygons = region.holes.length
        ? ShapeUtils.triangulateShape(
            region.vertices.map(region.frame.project),
            region.holes.map((h) => h.vertices.map(region.frame.project)),
          ).map((tri) => tri.map((i) => flat[i]))
        : [region.vertices];
      for (let face of polygons) {
        if (normal(mesh, face).dot(normal(mesh, mesh.faces[faces[0]])) < 0)
          face = [...face].reverse();
        affectedFaces.push(replacement.length);
        replacement.push(face);
        materials.push(
          op.preserveMaterial ? faceMaterialIndex(mesh, faces[0]) : op.material,
        );
        uvs.push(
          mesh.faceUVs
            ? face.map((v) => {
                const source = faces.find(
                  (f) => mesh.faces[f].includes(v) && mesh.faceUVs[f],
                );
                return source === undefined
                  ? [0, 0]
                  : [...mesh.faceUVs[source][mesh.faces[source].indexOf(v)]];
              })
            : null,
        );
      }
    }
  }
  for (const face of replacement) validatePolygon(mesh, face);
  result.faces = replacement;
  result.faceMaterials = materials;
  if (mesh.faceUVs) result.faceUVs = uvs;
  // Remove only collinear, degree-two vertices. Shared boundaries and corners survive.
  if (op.clean || op.domain === "vertex") {
    const t = meshTopology(result),
      incident = result.vertices.map(() => new Set());
    t.edges.forEach(([a, b]) => {
      incident[a].add(b);
      incident[b].add(a);
    });
    const discard = new Set();
    incident.forEach((neighbors, v) => {
      if (neighbors.size !== 2 || !affectedVertices.has(v)) return;
      const [a, b] = [...neighbors],
        x = point(result.vertices[a]).sub(point(result.vertices[v])),
        y = point(result.vertices[b]).sub(point(result.vertices[v]));
      if (x.angleTo(y) > Math.PI - 1e-5) discard.add(v);
    });
    result.faces.forEach((face, f) => {
      const kept = face.flatMap((v, i) => (discard.has(v) ? [] : [i]));
      if (kept.length >= 3) {
        result.faces[f] = kept.map((i) => face[i]);
        if (result.faceUVs?.[f])
          result.faceUVs[f] = kept.map((i) => result.faceUVs[f][i]);
      }
    });
    for (const v of discard) {
      const wires = result.looseEdges.filter((e) => e.includes(v));
      if (wires.length === 2) {
        result.looseEdges = result.looseEdges.filter((e) => !e.includes(v));
        result.looseEdges.push(wires.map((e) => e.find((i) => i !== v)));
      }
    }
  }
  const used = new Set([...result.faces.flat(), ...result.looseEdges.flat()]);
  // Preserve original isolated vertices unrelated to the dissolve.
  const originallyUsed = new Set(edgesOf(mesh).flat());
  mesh.vertices.forEach((_, i) => {
    if (!originallyUsed.has(i)) used.add(i);
  });
  const indices = [...used].sort((a, b) => a - b),
    remap = new Map(indices.map((v, i) => [v, i]));
  result.vertices = indices.map((i) => result.vertices[i]);
  result.faces = result.faces.map((f) => f.map((v) => remap.get(v)));
  result.looseEdges = result.looseEdges.map((e) => e.map((v) => remap.get(v)));
  return { object: result, domain: "face", elements: affectedFaces };
}

export function editMesh(mesh, op) {
  try {
    if (!mesh?.visible) fail("Select a visible mesh.");
    if (!op.elements?.length) fail("Select geometry for this operation.");
    if (
      op.material !== undefined &&
      (!Number.isInteger(op.material) || !materialSlots(mesh)[op.material])
    )
      fail("Choose an existing material.");
    const result = { bridge, fill, gridFill, merge, dissolve }[op.type](
      mesh,
      op,
    );
    const faceKeys = new Set();
    for (const face of result.object.faces) {
      const key = [...face].sort((a, b) => a - b).join(":");
      if (faceKeys.has(key))
        fail(
          "The result would contain overlapping duplicate faces. Reduce the selection or use planar dissolve.",
        );
      faceKeys.add(key);
    }
    if (
      JSON.stringify(result.object.vertices) ===
        JSON.stringify(mesh.vertices) &&
      JSON.stringify(result.object.faces) === JSON.stringify(mesh.faces) &&
      JSON.stringify(result.object.looseEdges || []) ===
        JSON.stringify(mesh.looseEdges || [])
    )
      return {
        object: clone(mesh),
        domain: op.domain,
        elements: [...op.elements],
        ...(op.type === "merge" && op.method === "distance"
          ? { weldedVertices: 0 } : {}),
      };
    return result;
  } catch (error) {
    return { error: error.message };
  }
}
