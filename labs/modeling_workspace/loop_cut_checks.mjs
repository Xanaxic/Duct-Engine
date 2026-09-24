import assert from "node:assert/strict";
import {
  box,
  cylinder,
  edgesOf,
  edgeLoop,
  loopCutPath,
  loopCutMesh,
  loopCutFactorRange,
  loopCutPositions,
  ModelingDocument,
  clone,
} from "./document.js";

let passed = 0;
const check = (name, condition) => {
  assert.ok(condition, name);
  passed++;
  console.log(`PASS: ${name}`);
};
const edgeIndex = (mesh, a, b) =>
  edgesOf(mesh).findIndex((edge) => edge.includes(a) && edge.includes(b));
const edgeUses = (mesh) => {
  const uses = new Map();
  for (const face of mesh.faces)
    face.forEach((a, i) => {
      const b = face[(i + 1) % face.length];
      const key = [a, b].sort((x, y) => x - y).join(":");
      uses.set(key, [...(uses.get(key) || []), a < b ? 1 : -1]);
    });
  return [...uses.values()];
};

for (const segments of [4, 8, 16, 32]) {
  const mesh = cylinder("Cylinder", [2, 2, 2], [0, 0, 0], segments);
  const seed = edgeIndex(mesh, 0, segments);
  const path = loopCutPath(mesh, seed);
  const result = loopCutMesh(mesh, path, 0.25);
  check(
    `${segments} sides produce a complete side band`,
    path.faces.length === segments,
  );
  check(
    `${segments} sides split source quads, retain cap n-gons`,
    result.object.vertices.length === segments * 3 &&
      result.object.faces.length === segments * 2 + 2 &&
      result.object.faces.slice(0, 2).every((face) => face.length === segments),
  );
  check(
    `${segments} sides select the created edge loop`,
    result.edges.length === segments &&
      edgeLoop(result.object, result.edges[0]).length === segments,
  );
  check(
    `${segments} sides preserve a closed, consistently wound manifold`,
    edgeUses(result.object).every(
      (uses) => uses.length === 2 && uses[0] !== uses[1],
    ),
  );
  const triple = loopCutMesh(mesh, path, 0.5, 3);
  check(
    `${segments} sides produce three complete selected loops`,
    triple.object.vertices.length === segments * 5 &&
      triple.object.faces.length === segments * 4 + 2 &&
      triple.edges.length === segments * 3 &&
      triple.edges.every(Number.isInteger),
  );
  check(
    `${segments} sides keep shared edges manifold across three cuts`,
    edgeUses(triple.object).every(
      (uses) => uses.length === 2 && uses[0] !== uses[1],
    ),
  );
  if (segments === 32) {
    const dense = loopCutMesh(mesh, path, 0.5, 32);
    check("Thirty-two cuts on a dense cylinder stay manifold and selectable",
      dense.object.vertices.length === 32 * 34 &&
      dense.edges.length === 32 * 32 &&
      dense.edges.every(Number.isInteger) &&
      edgeUses(dense.object).every(
        (uses) => uses.length === 2 && uses[0] !== uses[1],
      ));
  }
}

check("Multiple cuts have one valid, evenly spaced center range",
  loopCutPositions(3, 0.5).join(",") === "0.25,0.5,0.75" &&
  loopCutFactorRange(1)[0] === 0.02 &&
  loopCutPositions(3, 0.1) === null &&
  loopCutPositions(0, 0.5) === null);

const block = box("Block", [2, 2, 2], [0, 0, 0]);
const blockSeed = edgeIndex(block, 0, 4);
const blockPath = loopCutPath(block, blockSeed);
const blockResult = loopCutMesh(block, blockPath, 0.5);
check(
  "Block G-9 changes 8 vertices / 6 faces to 12 / 10",
  blockResult.object.vertices.length === 12 &&
    blockResult.object.faces.length === 10,
);
check(
  "Block creates four selected edges and no seams",
  blockResult.edges.length === 4 &&
    edgeUses(blockResult.object).every(
      (uses) => uses.length === 2 && uses[0] !== uses[1],
    ),
);

const strip = {
  ...box("Strip", [2, 2, 2], [0, 0, 0]),
  vertices: [
    [0, 0, 0],
    [1, 0, 0],
    [2, 0, 0],
    [0, 0, 1],
    [1, 0, 1],
    [2, 0, 1],
  ],
  faces: [
    [0, 1, 4, 3],
    [1, 2, 5, 4],
  ],
};
const stripPath = loopCutPath(strip, edgeIndex(strip, 0, 3));
const stripResult = loopCutMesh(strip, stripPath, 0.4);
check(
  "Open quad strip terminates at its boundaries",
  stripPath.faces.length === 2 &&
    stripResult.object.vertices.length === 9 &&
    stripResult.object.faces.length === 4,
);
check(
  "Open strip has no T-junction or non-manifold edge",
  edgeUses(stripResult.object).every((uses) => uses.length <= 2),
);
const tripleStrip = loopCutMesh(strip, stripPath, 0.5, 3);
check("Open strip splits into four bands without a T-junction",
  tripleStrip.object.vertices.length === 15 &&
  tripleStrip.object.faces.length === 8 &&
  edgeUses(tripleStrip.object).every((uses) => uses.length <= 2));

const capSeed = edgeIndex(cylinder("Cap", [2, 2, 2], [0, 0, 0], 8), 0, 1);
const capMesh = cylinder("Cap", [2, 2, 2], [0, 0, 0], 8);
const capPath = loopCutPath(capMesh, capSeed);
const capResult = loopCutMesh(capMesh, capPath, 0.5);
check(
  "A quad strip ends at n-gons without splitting their interior",
  capPath.faces.length === 1 &&
    capResult.object.faces.slice(0, 2).every((face) => face.length === 9),
);
check(
  "Its n-gon boundary vertices prevent a T-junction",
  edgeUses(capResult.object).every(
    (uses) => uses.length === 2 && uses[0] !== uses[1],
  ),
);
const tripleCap = loopCutMesh(capMesh, capPath, 0.5, 3);
check("Three cuts insert ordered vertices into neighboring n-gons",
  tripleCap.object.faces.slice(0, 2).every((face) => face.length === 11) &&
  edgeUses(tripleCap.object).every(
    (uses) => uses.length === 2 && uses[0] !== uses[1],
  ));

const nonmanifold = clone(strip);
nonmanifold.vertices.push([0, 1, 0], [0, -1, 0]);
nonmanifold.faces.push([0, 3, 6], [3, 0, 7]);
check(
  "A non-manifold seed does not preview a false path",
  loopCutPath(nonmanifold, edgeIndex(nonmanifold, 0, 3)) === null,
);

const document = new ModelingDocument();
document.state = {
  objects: [block],
  selection: [block.id],
  active: block.id,
  mode: "modeling",
  domain: "edge",
  elements: [],
};
check(
  "Document previews a cut before history changes",
  document.beginLoopCut(blockSeed) &&
    document.previewLoopCut(0.5) &&
    document.past.length === 0,
);
document.cancel();
check(
  "Cancel restores source geometry without an undo entry",
  document.active.vertices.length === 8 && document.past.length === 0,
);
document.beginLoopCut(blockSeed);
document.previewLoopCut(0.5);
const previewed = clone(document.active);
document.commit();
check(
  "Commit creates one operation and selects the new ring",
  document.past.length === 1 && document.state.elements.length === 4,
);
check(
  "Committed source mesh exactly matches the visible preview",
  JSON.stringify(document.active) === JSON.stringify(previewed),
);
document.beginLoopCut(blockSeed, true);
document.previewLoopCut(0.5, 3);
document.commit();
check(
  "Recent count adjustment rebuilds from source in one history entry",
  document.past.length === 1 &&
    document.active.vertices.length === 20 &&
    document.recentOperation("loopCut").operation.count === 3 &&
    document.state.elements.length === 12,
);
document.undo();
check(
  "Undo after adjustment restores the original block",
  document.active.vertices.length === 8 && document.active.faces.length === 6,
);

const other = box("Other", [2, 2, 2], [4, 0, 0]);
for (const [domain, selected, expected] of [
  ["face", [1], edgesOf(other).flatMap(([a, b], index) =>
    other.faces[1].includes(a) && other.faces[1].includes(b) ? [index] : [])],
  ["vertex", [0, 4], [edgeIndex(other, 0, 4)]],
  ["edge", [edgeIndex(other, 0, 4)], [edgeIndex(other, 0, 4)]],
]) {
  const multi = new ModelingDocument();
  multi.state = {
    objects: [clone(block), clone(other)],
    selection: [block.id, other.id],
    active: block.id,
    mode: "modeling",
    domain,
    components: { [block.id]: [1], [other.id]: selected },
    elements: [],
  };
  const before = multi.snapshot();
  check(
    `${domain} selection on another object converts with Loop Cut`,
    multi.beginLoopCut(blockSeed, false, block.id) &&
      multi.previewLoopCut(0.5) &&
      multi.commit() &&
      multi.state.domain === "edge" &&
      JSON.stringify(multi.state.components[other.id]) === JSON.stringify(expected) &&
      multi.state.components[block.id].length === 4,
  );
  multi.undo();
  check(
    `Undo Loop Cut restores ${domain} selection on both objects`,
    multi.state.domain === domain &&
      JSON.stringify(multi.state.components) === JSON.stringify(before.components),
  );
}
console.log(`${passed} loop-cut checks passed.`);
