import assert from "node:assert/strict";
import {
  box,
  plane,
  clone,
  worldPoint,
  extrudeMesh,
  extrusionRegion,
  ModelingDocument,
} from "./document.js";

let checks = 0;
const check = (name, predicate) => {
  assert.ok(predicate, name);
  checks++;
  console.log(`PASS: ${name}`);
};
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
function topology(mesh) {
  const edges = new Map();
  let volume = 0;
  for (const face of mesh.faces) {
    face.forEach((a, i) => {
      const b = face[(i + 1) % face.length],
        key = [a, b].sort((x, y) => x - y).join(":");
      if (!edges.has(key)) edges.set(key, []);
      edges.get(key).push(a < b ? 1 : -1);
    });
    for (let i = 1; i < face.length - 1; i++) {
      const a = worldPoint(mesh, mesh.vertices[face[0]]),
        b = worldPoint(mesh, mesh.vertices[face[i]]),
        c = worldPoint(mesh, mesh.vertices[face[i + 1]]);
      volume += a.dot(b.cross(c)) / 6;
    }
  }
  return {
    open: [...edges.values()].filter((e) => e.length === 1).length,
    manifold: [...edges.values()].every(
      (e) => e.length === 1 || (e.length === 2 && e[0] !== e[1]),
    ),
    volume,
    loose: mesh.vertices.length - new Set(mesh.faces.flat()).size,
  };
}
const p = plane("Plane", [2, 2, 0], [0, 0, 0]);
const before = clone(p),
  solid = extrudeMesh(p, [0], 1).object;
check(
  "Plane becomes an eight-vertex, six-face solid",
  solid.vertices.length === 8 && solid.faces.length === 6,
);
check(
  "Closed plane extrusion has consistent winding and no open edges",
  topology(solid).open === 0 && topology(solid).manifold,
);
check(
  "Closed plane extrusion has the expected volume",
  Math.abs(topology(solid).volume - 4) < 1e-8,
);
check("Extrusion leaves its input unchanged", same(p, before));
const surface = extrudeMesh(p, [0], 1, false).object;
check(
  "Surface extrusion leaves four bottom edges open",
  surface.faces.length === 5 &&
    topology(surface).open === 4 &&
    topology(surface).manifold,
);
const negative = extrudeMesh(p, [0], -1).object;
check(
  "Negative plane extrusion keeps outward winding",
  topology(negative).manifold && Math.abs(topology(negative).volume - 4) < 1e-8,
);
check(
  "Zero distance does not duplicate faces or vertices",
  same(extrudeMesh(p, [0], 0).object, p),
);
check("Non-finite distances are rejected", !!extrudeMesh(p, [0], NaN).error);
const cube = box("Box", [2, 2, 2], [0, 0, 1]);
const raised = extrudeMesh(cube, [1], 1).object;
check(
  "Solid extrusion adds only four vertices and four faces",
  raised.vertices.length === 12 && raised.faces.length === 10,
);
check(
  "Solid extrusion has no internal bottom cap",
  topology(raised).open === 0 &&
    topology(raised).manifold &&
    Math.abs(topology(raised).volume - 12) < 1e-8,
);
check(
  "Top face retains its source face index",
  raised.faces[1].every((i) => raised.vertices[i][2] === 2),
);
const raisedAgain = extrudeMesh(raised, [1], 0.5).object;
check(
  "Consecutive extrusion remains a closed solid",
  raisedAgain.faces.length === 14 &&
    topology(raisedAgain).open === 0 &&
    topology(raisedAgain).manifold,
);
const patch = plane("Patch", [2, 2, 0], [0, 0, 0]);
patch.vertices = [
  [-1, -1, 0],
  [0, -1, 0],
  [1, -1, 0],
  [-1, 1, 0],
  [0, 1, 0],
  [1, 1, 0],
];
patch.faces = [
  [0, 1, 4, 3],
  [1, 2, 5, 4],
];
const patchSolid = extrudeMesh(patch, [0, 1], 1).object;
check(
  "Connected coplanar faces extrude as one boundary region",
  patchSolid.faces.length === 10 &&
    topology(patchSolid).manifold &&
    topology(patchSolid).open === 0,
);
check(
  "Shared region edge creates no internal wall",
  Math.abs(topology(patchSolid).volume - 4) < 1e-8 &&
    patchSolid.faces
      .slice(2, 8)
      .every((f) => !(f.includes(1) && f.includes(4))),
);
const fan = clone(p);
fan.vertices.push([0, 0, 0]);
fan.faces = [
  [0, 1, 4],
  [1, 2, 4],
  [2, 3, 4],
  [3, 0, 4],
];
for (const closed of [true, false]) {
  const result = extrudeMesh(fan, [0, 1, 2, 3], 1, closed).object;
  check(
    `Interior region vertices are owned correctly (${closed ? "closed" : "surface"})`,
    topology(result).loose === 0 &&
      topology(result).manifold &&
      topology(result).open === (closed ? 0 : 4),
  );
}
const folded = extrusionRegion(cube, [1, 2]);
const foldedResult = extrudeMesh(cube, [1, 2], 0.5).object;
check(
  "Connected folded faces extrude as one region without an internal wall",
  folded.groups.length === 1 &&
    !folded.isolated &&
    foldedResult.faces.length === cube.faces.length + 6 &&
    topology(foldedResult).open === 0 &&
    topology(foldedResult).manifold,
);
const disconnected = clone(patch);
disconnected.faces = [
  [0, 1, 4, 3],
  [2, 5, 4],
];
check(
  "Face islands with only a shared vertex are handled separately",
  extrusionRegion(disconnected, [0, 1]).groups.length === 2 &&
    !!extrudeMesh(disconnected, [0, 1], 1).object,
);
const islands = clone(p);
islands.vertices.push(...p.vertices.map(([x, y, z]) => [x + 4, y, z]));
islands.faces.push([4, 5, 6, 7]);
const islandsResult = extrudeMesh(islands, [0, 1], 1).object;
check(
  "Disconnected open face islands each become a closed solid",
  extrusionRegion(islands, [0, 1]).groups.length === 2 &&
    islandsResult.vertices.length === 16 &&
    islandsResult.faces.length === 12 &&
    topology(islandsResult).open === 0 &&
    topology(islandsResult).manifold &&
    topology(islandsResult).loose === 0,
);
check(
  "Closed shell offers Individual faces instead of a dead-end",
  !!extrusionRegion(cube, [0, 1, 2, 3, 4, 5]).error &&
    extrusionRegion(cube, [0, 1, 2, 3, 4, 5], "individual").groups.length ===
      6 &&
    extrudeMesh(cube, [0, 1, 2, 3, 4, 5], 0.4, true, "individual").object.faces
      .length === 30,
);
const patchIndividual = extrudeMesh(
  patch,
  [0, 1],
  1,
  true,
  "individual",
).object;
check(
  "Individual mode keeps the common edge as two separate sidewalls",
  patchIndividual.faces.length === 10 &&
    extrusionRegion(patch, [0, 1], "individual").groups.length === 2,
);
const lShape = clone(p);
lShape.vertices = [
  [0, 0, 0],
  [3, 0, 0],
  [3, 1, 0],
  [1, 1, 0],
  [1, 3, 0],
  [0, 3, 0],
];
lShape.faces = [[0, 1, 2, 3, 4, 5]];
const lSolid = extrudeMesh(lShape, [0], 1).object;
check(
  "Concave open face extrudes to a closed solid with the correct volume",
  lSolid.faces.length === 8 &&
    topology(lSolid).open === 0 &&
    topology(lSolid).manifold &&
    Math.abs(topology(lSolid).volume - 5) < 1e-8,
);
const ring = clone(p);
ring.vertices = Array.from({ length: 16 }, (_, i) => [
  i % 4,
  Math.floor(i / 4),
  0,
]);
ring.faces = [];
for (let y = 0; y < 3; y++)
  for (let x = 0; x < 3; x++) {
    if (x === 1 && y === 1) continue;
    const v = y * 4 + x;
    ring.faces.push([v, v + 1, v + 5, v + 4]);
  }
const ringResult = extrudeMesh(
  ring,
  ring.faces.map((_, i) => i),
  1,
).object;
check(
  "A region with an inner hole builds both perimeter walls",
  extrusionRegion(
    ring,
    ring.faces.map((_, i) => i),
  ).groups.length === 1 &&
    ringResult.faces.length === 32 &&
    topology(ringResult).open === 0 &&
    topology(ringResult).manifold &&
    Math.abs(topology(ringResult).volume - 8) < 1e-8,
);
const orthogonal = clone(islands);
orthogonal.vertices.splice(4, 4, [4, -1, 0], [4, 1, 0], [4, 1, 2], [4, -1, 2]);
const orthogonalRegion = extrusionRegion(orthogonal, [0, 1]);
const orthogonalResult = extrudeMesh(orthogonal, [0, 1], 1).object;
check(
  "Separate islands use their own normals for the same distance",
  orthogonalRegion.groups.length === 2 &&
    orthogonalRegion.groups[0].normal[2] > 0.999 &&
    Math.abs(orthogonalRegion.groups[1].normal[0]) > 0.999 &&
    orthogonalResult.faces.length === 12 &&
    topology(orthogonalResult).open === 0,
);
const transformed = clone(p);
transformed.rotation = [28, 37, 16];
transformed.scale = [2, 0.7, 3];
transformed.position = [10, -4, 2];
const transformedResult = extrudeMesh(transformed, [0], 1.25).object;
const displacement = worldPoint(
  transformedResult,
  transformedResult.vertices[transformedResult.faces[0][0]],
).sub(worldPoint(transformed, transformed.vertices[0]));
check(
  "Distance is in world meters despite object rotation and nonuniform scale",
  Math.abs(displacement.length() - 1.25) < 1e-8 &&
    displacement
      .clone()
      .normalize()
      .dot({
        x: extrusionRegion(transformed, [0]).groups[0].normal[0],
        y: extrusionRegion(transformed, [0]).groups[0].normal[1],
        z: extrusionRegion(transformed, [0]).groups[0].normal[2],
      }) > 0.999999,
);

const model = new ModelingDocument();
model.state = {
  objects: [clone(p)],
  selection: [p.id],
  active: p.id,
  mode: "modeling",
  domain: "face",
  elements: [0],
};
const initial = model.snapshot();
model.beginExtrusion();
model.previewExtrusion(1);
model.previewExtrusion(2);
model.cancel();
check(
  "Cancel restores geometry and selection with no undo record",
  same(model.state, initial) && model.past.length === 0,
);
model.beginExtrusion();
model.previewExtrusion(1);
model.commit();
const first = model.snapshot();
model.beginExtrusion(true);
model.previewExtrusion(2);
model.commit();
check(
  "Recent parameter changes replace the one operation",
  model.past.length === 1 &&
    model.active.faces.length === 6 &&
    Math.abs(topology(model.active).volume - 8) < 1e-8,
);
model.undo();
check(
  "Undo after adjustment restores original Plane",
  same(model.state, initial),
);
model.redo();
check(
  "Redo restores the adjusted solid",
  model.recentOperation("extrude").operation.distance === 2 &&
    model.active.faces.length === 6,
);
const adjusted = model.snapshot();
model.beginExtrusion(true);
model.previewExtrusion(3);
model.cancel();
check(
  "Cancelling recent adjustment restores the committed result",
  same(model.state, adjusted) && model.recentOperation("extrude").operation.distance === 2,
);
model.beginExtrusion(true);
model.previewExtrusion(1, false);
model.commit();
check(
  "Recent bottom toggle reevaluates the source Plane",
  model.past.length === 1 &&
    model.active.faces.length === 5 &&
    topology(model.active).open === 4,
);
model.beginExtrusion(true);
model.previewExtrusion(1, true);
model.commit();
check(
  "Closing the bottom restores the original completed extrusion",
  same(model.state, first),
);
model.beginExtrusion(true, "individual");
model.previewExtrusion(1, true, "individual");
model.commit();
check(
  "Recent style change replaces the extrusion from its original source",
  model.past.length === 1 &&
    model.recentOperation("extrude").operation.style === "individual" &&
    model.active.faces.length === 6,
);
model.beginExtrusion(true, "region");
model.previewExtrusion(1, true, "region");
model.commit();
check(
  "Switching back to Region does not accumulate geometry",
  model.past.length === 1 && same(model.state, first),
);
model.beginExtrusion(true);
model.previewExtrusion(0);
model.commit();
check(
  "Reducing the recent extrusion to zero removes its empty history entry",
  same(model.state, initial) && model.past.length === 0,
);
model.beginExtrusion();
model.previewExtrusion(1);
model.commit();
model.state.domain = "vertex";
model.state.elements = [0];
check(
  "A changed selection domain retains the last extrusion source",
  model.recentOperation("extrude") !== null,
);
const vertexSelection = model.snapshot();
check("Revising extrusion does not switch the user's domain", model.beginExtrusion(true) && model.state.domain === "vertex");
model.previewExtrusion(1.4);
check("Preview keeps the current domain without guessing a vertex mapping", model.state.domain === "vertex" && !model.componentCount);
model.cancel();
check("Cancelling revision restores the prior vertex selection", same(model.state, vertexSelection));
model.state.domain = "face";
model.execute("Rename", () => {
  model.active.name = "Renamed";
});
check(
  "A subsequent document edit retires recent extrusion parameters",
  model.recentOperation("extrude") === null,
);
console.log(`\n${checks} geometry/history checks passed.`);
