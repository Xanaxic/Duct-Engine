import assert from "node:assert/strict";
import {
  cylinder,
  edgesOf,
  edgeLoop,
  edgeRing,
  faceBoundary,
  ModelingDocument,
  plane,
} from "./document.js";

let checks = 0;
function check(name, condition) {
  assert.ok(condition, name);
  checks++;
  console.log(`PASS: ${name}`);
}

for (const segments of [4, 8, 16, 32]) {
  const object = cylinder("Column", [2, 2, 3], [0, 0, 1.5], segments);
  const edges = edgesOf(object);
  const bottom = edges.findIndex(([a, b]) => a < segments && b < segments);
  const upright = edges.findIndex(([a, b]) => a < segments && b >= segments);
  check(
    `${segments} sides keep two source n-gons and quad walls`,
    object.vertices.length === segments * 2 &&
      object.faces.length === segments + 2 &&
      object.faces[0].length === segments &&
      object.faces[1].length === segments &&
      object.faces.slice(2).every((face) => face.length === 4) &&
      edges.length === segments * 3,
  );
  check(
    `${segments} side cap Loop follows the complete source perimeter`,
    edgeLoop(object, bottom, 0).length === segments &&
      edgeLoop(object, bottom, 0).every((index) =>
        edges[index].every((vertex) => vertex < segments),
      ),
  );
  check(
    `${segments} side Ring crosses opposite quad edges`,
    edgeRing(object, upright).length === segments &&
      edgeRing(object, upright).every(
        (index) => edges[index][0] < segments && edges[index][1] >= segments,
      ),
  );
  check(
    `${segments} cap boundary selects only its real polygon edges`,
    faceBoundary(object, [1]).length === segments &&
      faceBoundary(object, [1]).every((index) =>
        edges[index].every((vertex) => vertex >= segments),
      ),
  );
  check(
    `${segments} adjacent faces omit their common edge from the boundary`,
    faceBoundary(object, [2, 3]).length === 6,
  );
}

const flat = plane("Sheet", [2, 2, 0], [0, 0, 0]);
check(
  "An open quad Loop follows its four boundary edges",
  edgeLoop(flat, 0).length === 4,
);

const document = new ModelingDocument();
const column = cylinder("Column", [2, 2, 3], [0, 0, 1.5], 16);
document.state.objects = [column];
document.state.selection = [column.id];
document.state.active = column.id;
document.state.mode = "modeling";
document.state.domain = "edge";
document.state.elements = [
  edgesOf(column).findIndex(([a, b]) => a < 16 && b >= 16),
];
check(
  "Ring expands a selected edge without creating a geometry edit",
  document.selectTopology("ring", document.state.elements) &&
    document.state.elements.length === 16 &&
    document.past.length === 0,
);
document.state.domain = "face";
document.state.elements = [1];
check(
  "Face boundary moves into edge selection without a geometry edit",
  document.selectBoundaryEdges() &&
    document.state.domain === "edge" &&
    document.state.elements.length === 16 &&
    document.past.length === 0,
);


document.state.domain = "face";
document.state.elements = [];
check("Empty selection has no boundary command or domain change",
  document.selectedBoundaryEdges().length === 0 && !document.selectBoundaryEdges() &&
  document.state.domain === "face");
document.state.elements = column.faces.map((_, index) => index);
check("Closed shell has no boundary command and retains its face selection",
  document.selectedBoundaryEdges().length === 0 && !document.selectBoundaryEdges() &&
  document.state.elements.length === column.faces.length);
document.state.elements = [2, 3];
check("Adjacent face conversion excludes the shared interior edge",
  document.selectedBoundaryEdges().length === 6 && document.selectBoundaryEdges() &&
  document.state.elements.length === 6);
document.state.domain = "face";
document.state.elements = [1];
check("A pending geometry operation does not expose selection conversion",
  document.beginExtrusion() && document.selectedBoundaryEdges().length === 0 &&
  !document.selectBoundaryEdges());
document.cancel();

console.log(`\n${checks} topology selection checks passed.`);
