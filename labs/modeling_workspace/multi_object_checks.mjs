import assert from "node:assert/strict";
import { ModelingDocument, box, plane, edgesOf } from "./document.js";
import { editMesh, meshTopology } from "./mesh_operations.js";
import { OperationSession } from "./operation_session.js";
import { convertSelection } from "./component_selection.js";
import { Vector3 } from "./vendor/three.module.min.js";

const doc = new ModelingDocument();
const a = box("Lower", [2, 2, 2], [0, 0, 0]),
  b = box("Upper", [2, 2, 2], [0, 0, 4]);
doc.state = {
  objects: [a, b],
  selection: [a.id],
  active: a.id,
  mode: "modeling",
  domain: "face",
  elements: [],
};
doc.selectElement(1, "replace", a.id);
doc.selectElement(0, "toggle", b.id);
assert.equal(doc.componentGroups.length, 2);
doc.deleteSelectedElements();
assert.equal(a.faces.length, 5);
assert.equal(b.faces.length, 5);
doc.state.domain = "edge";
const boundary = (o) =>
  meshTopology(o).uses.flatMap((u, i) => (u.length === 1 ? [i] : []));
for (const i of boundary(a)) doc.selectElement(i, "toggle", a.id);
doc.begin("Rotate opening");
doc.transform("rotate", [0, 0, 15], new Vector3(0, 0, 1));
doc.commit();
for (const i of boundary(b)) doc.selectElement(i, "toggle", b.id);
const before = doc.snapshot(),
  count = doc.past.length;
const session = new OperationSession(doc);
session.arm("bridge");
assert.ok(session.begin("bridge"));
assert.ok(session.preview({ cuts: 2 }), session.error);
assert.equal(doc.state.objects.length, 1);
assert.equal(doc.active.id, b.id);
assert.deepEqual(Object.keys(doc.state.components), [b.id]);
assert.equal(doc.state.components[b.id].length, 8);
assert.ok(meshTopology(doc.active).uses.every((u) => u.length === 2));
session.cancel();
assert.deepEqual(doc.snapshot(), before);
session.arm("bridge");
assert.ok(session.begin("bridge"));
assert.ok(session.preview({ cuts: 2 }));
session.commit();
assert.equal(doc.past.length, count + 1);
assert.equal(doc.state.components[b.id].length, 8);
assert.ok(session.changeParameter("cuts", 3, true), session.error);
session.commit();
assert.equal(doc.past.length, count + 1);
assert.equal(doc.state.components[b.id].length, 8);
doc.undo();
assert.deepEqual(doc.state.objects, before.objects);
assert.deepEqual(doc.state.components, before.components);
doc.redo();
assert.equal(doc.state.objects.length, 1);
assert.equal(doc.state.components[b.id].length, 8);

const c = plane("A", [2, 2, 0], [0, 0, 0]),
  d = plane("B", [2, 2, 0], [4, 0, 0]);
doc.state = {
  objects: [c, d],
  selection: [c.id, d.id],
  active: d.id,
  mode: "modeling",
  domain: "face",
  components: { [c.id]: [0], [d.id]: [0] },
};
doc.past = [];
doc.future = [];
doc.begin("Move both");
doc.move([0, 0, 1]);
doc.commit();
assert.ok(doc.state.objects.every((o) => o.vertices.every((v) => v[2] === 1)));
doc.undo();
assert.ok(doc.state.objects.every((o) => o.vertices.every((v) => v[2] === 0)));
session.arm("extrude");
assert.ok(session.begin("extrude"));
assert.ok(session.preview({ distance: 1 }));
session.commit();
assert.equal(doc.state.objects.length, 2);
assert.ok(doc.state.objects.every((o) => o.faces.length === 6));
doc.undo();
convertSelection(doc.state, "edge");
assert.equal(doc.componentCount, 8);
doc.selectBoundaryEdges();
session.arm("merge");
session.configure({ method: "distance" });
assert.ok(session.begin("merge"));
const beforeDistance = JSON.stringify(doc.state);
const historyBeforeDistance = doc.past.length;
assert.equal(session.preview({ threshold: 0 }), true);
assert.equal(JSON.stringify(doc.state), beforeDistance);
assert.equal(doc.transaction.mergedVertices, 0);
assert.equal(session.commit(), true);
assert.equal(doc.past.length, historyBeforeDistance + 1);
doc.undo();
assert.equal(JSON.stringify(doc.state), beforeDistance);
assert.equal(doc.state.objects.length, 2);

const splitBridge = new ModelingDocument();
const platform = splitBridge.state.objects.find((o) => o.name === "Loading platform");
const step = splitBridge.state.objects.find((o) => o.name === "Step 01");
splitBridge.state = {
  objects: [platform, step],
  selection: [platform.id, step.id],
  active: step.id,
  mode: "modeling",
  domain: "face",
  components: { [platform.id]: [5], [step.id]: [3] },
};
step.position[0] = -5.6;
assert.ok(splitBridge.deleteSelectedElements());
splitBridge.state.domain = "edge";
for (const object of [platform, step])
  for (const edge of boundary(object))
    splitBridge.selectElement(edge, "toggle", object.id);
const splitBefore = splitBridge.snapshot();
const splitSession = new OperationSession(splitBridge);
splitSession.arm("bridge");
assert.ok(splitSession.begin("bridge"));
assert.ok(splitSession.preview({}), splitSession.error);
const input = splitBridge.transaction.inputs[0];
const raw = editMesh(input.object, {
  ...splitBridge.transaction.operation,
  elements: input.elements,
});
assert.equal(raw.error, undefined);
const sourceEdges = edgesOf(input.object);
const descendantKeys = input.elements.flatMap((index) =>
  raw.edgeDescendants[sourceEdges[index].slice().sort((a, b) => a - b).join(":")]
    .map((edge) => edge.slice().sort((a, b) => a - b).join(":")),
);
const outputEdges = edgesOf(splitBridge.active);
const selectedKeys = splitBridge.state.components[step.id].map((index) =>
  outputEdges[index].slice().sort((a, b) => a - b).join(":"),
);
assert.deepEqual([...selectedKeys].sort(), [...descendantKeys].sort());
assert.ok(selectedKeys.length > 8);
splitSession.commit();
splitBridge.undo();
assert.deepEqual(splitBridge.state.components, splitBefore.components);
assert.equal(splitBridge.state.domain, "edge");
console.log(
  "Multi-object opening rotation, bridge/cancel/revision/undo/redo, transforms, extrusion and domain mapping passed.",
);
