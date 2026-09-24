import assert from "node:assert/strict";
import {
  box, cylinder, edgesOf, loopCutPath, loopCutMesh,
  ModelingDocument,
} from "./document.js";
import { bevelMesh } from "./bevel.js";

let checks = 0;
const check = (condition, message) => {
  assert.ok(condition, message);
  checks++;
};
const edgeIndex = (object, predicate) =>
  edgesOf(object).flatMap(([a, b], index) =>
    predicate(object.vertices[a], object.vertices[b]) ? [index] : []);
const countEdgeUses = (object) => {
  const uses = new Map();
  for (const face of object.faces)
    face.forEach((a, index) => {
      const b = face[(index + 1) % face.length];
      const key = [a, b].sort((x, y) => x - y).join(":");
      uses.set(key, (uses.get(key) || 0) + 1);
    });
  return [...uses.values()];
};

const block = box("Block", [2, 2, 2], [0, 0, 0]);
for (const [label, indices, width, segments] of [
  ["single", [0], 0.1, 2],
  ["adjacent", [0, 1], 0.1, 3],
  ["all", edgesOf(block).map((_, index) => index), 0.1, 4],
]) {
  const result = bevelMesh(block, indices, width, segments);
  check(!result.error, `${label}: ${result.error}`);
  check(result.object.faces.length > block.faces.length, `${label}: adds faces`);
  check(countEdgeUses(result.object).every((uses) => uses === 2),
    `${label}: closed manifold`);
}
const capped = bevelMesh(block, [0], 5, 2);
check(!capped.error && capped.clamped && capped.width < 5,
  "width is limited before adjacent edges collapse");

for (const sides of [4, 8, 16, 32]) {
  const source = cylinder("Cylinder", [2, 2, 2], [0, 0, 0], sides);
  const rim = edgeIndex(source, (a, b) => a[2] === 1 && b[2] === 1);
  const result = bevelMesh(source, rim, 0.12, 3);
  check(rim.length === sides && !result.error,
    `${sides}-side cap: ${result.error}`);
  check(result.object.faces.length > source.faces.length &&
    countEdgeUses(result.object).every((uses) => uses === 2),
    `${sides}-side cap remains closed`);
}

const outline = [[0, 0], [3, 0], [3, 1], [1, 1], [1, 3], [0, 3]];
const step = box("L shape", [1, 1, 1], [0, 0, 0]);
const corners = outline.length;
step.vertices = [
  ...outline.map(([x, y]) => [x, y, 0]),
  ...outline.map(([x, y]) => [x, y, 1]),
];
step.faces = [
  outline.map((_, index) => corners - index - 1),
  outline.map((_, index) => corners + index),
  ...outline.map((_, index) => [index, (index + 1) % corners,
    corners + (index + 1) % corners, corners + index]),
];
const convex = edgeIndex(step, (a, b) =>
  a[2] === 1 && b[2] === 1 && a[0] === 3 && b[0] === 3);
const local = bevelMesh(step, convex, 0.08, 2);
check(!local.error && countEdgeUses(local.object).every((uses) => uses === 2),
  `local convex edge on a true L shape: ${local.error}`);
check(local.object.vertices.some((point) =>
  point.every((value, axis) => value === [1, 1, 0][axis])),
  "remote concave corner does not move when one convex edge is beveled");
const wholeStep = bevelMesh(step, edgesOf(step).map((_, index) => index), 0.08, 2);
check(!wholeStep.error && countEdgeUses(wholeStep.object).every((uses) => uses === 2),
  `whole L-shape mesh remains closed: ${wholeStep.error}`);

const cylinderMesh = cylinder("Cylinder", [2, 2, 2], [0, 0, 0], 8);
const vertical = edgeIndex(cylinderMesh,
  (a, b) => Math.abs(a[2] - b[2]) > 1.5)[0];
const path = loopCutPath(cylinderMesh, vertical);
check(path?.faces.length === 8, "cut path traverses cylinder side quads");
const cut = loopCutMesh(cylinderMesh, path, 0.5);
check(!cut.error && cut.edges.length === 8, "cut selects a new ring");
const document = new ModelingDocument();
document.state.objects = [cut.object];
document.state.active = cut.object.id;
document.state.selection = [cut.object.id];
document.state.mode = "modeling";
document.state.domain = "edge";
document.state.elements = cut.edges;
const selected = document.selectedVertices();
check(selected.length === 8, "new ring maps to its eight vertices");
document.begin("Scale ring");
document.transform("scale", [0.7, 0.7, 1],
  { x: 0, y: 0, z: 0 });
document.commit();
check(selected.every((index) =>
  Math.hypot(...document.active.vertices[index].slice(0, 2)) < 1),
  "cut ring scales without altering the rest of the cylinder");
check(document.past.length === 1, "ring transform creates one undo step");

console.log(`${checks} bevel and modeling-chain checks passed`);
