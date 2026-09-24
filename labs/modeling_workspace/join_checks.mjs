import assert from 'node:assert/strict';
import { ModelingDocument, box, worldPoint, objectMatrix } from './document.js';

for (const targetScale of [[1, 1, 1], [2, .5, 3], [-2, .5, 3]]) {
  const model = new ModelingDocument();
  const source = box('Source', [2, 3, 4], [3, -2, 4], '#aa7354');
  source.rotation = [17, 46, -32]; source.scale = [-1, 2, .7];
  const target = box('Target', [1, 2, 3], [-4, 5, 2], '#535e67');
  target.rotation = [26, -15, 51]; target.scale = targetScale;
  const untouched = box('Unselected', [1, 1, 1], [9, 0, 0]);
  model.state.objects = [source, target, untouched];
  model.state.mode = 'object'; model.selectObject(source.id); model.selectObject(target.id, true);
  const before = model.snapshot();
  assert.equal(model.canJoinObjects, true);
  assert.equal(model.joinObjects(), null);
  const joined = model.active;
  assert.equal(joined.id, target.id);
  assert.equal(joined.name, 'Target');
  assert.equal(joined.color, '#535e67');
  assert.deepEqual(joined.position, before.objects[1].position);
  assert.deepEqual(joined.rotation, before.objects[1].rotation);
  assert.deepEqual(joined.scale, targetScale);
  assert.deepEqual(model.state.objects[1], untouched);
  assert.equal(joined.vertices.length, 16);
  assert.equal(joined.faces.length, 12);
  for (const [original, offset] of [[before.objects[1], 0], [source, 8]]) {
    for (let i = 0; i < original.vertices.length; i++) {
      const expected = worldPoint(original, original.vertices[i]);
      const actual = worldPoint(joined, joined.vertices[offset + i]);
      assert.ok(actual.distanceTo(expected) < 1e-10, `World vertex ${i}: ${actual.toArray()} != ${expected.toArray()}`);
    }
  }
  const reflected = objectMatrix(target).invert().multiply(objectMatrix(source)).determinant() < 0;
  assert.deepEqual(joined.faces[6], (reflected ? [...source.faces[0]].reverse() : source.faces[0]).map(i => i + 8));
  assert.deepEqual(model.state.selection, [target.id]);
  assert.equal(model.past.length, 1);
  assert.equal(model.canJoinObjects, false);
  const after = model.snapshot();
  model.joinObjects(); assert.equal(model.past.length, 1);
  model.undo(); assert.deepEqual(model.state, before);
  model.redo(); assert.deepEqual(model.state, after);
}
const model = new ModelingDocument();
model.state.mode = 'object';
const a = box('A', [1,1,1], [0,0,0]), b = box('B', [1,1,1], [0,0,0]);
model.state.objects = [a,b]; model.selectObject(a.id); model.selectObject(b.id,true);
model.joinObjects();
assert.equal(model.active.vertices.length, 16, 'Coincident vertices remain unwelded');
model.undo();
model.active.scale = [0,1,1];
const before = model.snapshot();
assert.match(model.joinObjects(), /zero scale/);
assert.deepEqual(model.state, before); assert.equal(model.past.length, 0);
model.active.scale = [1,1,1]; model.state.mode = 'modeling';
assert.equal(model.canJoinObjects, false);
model.joinObjects(); assert.equal(model.state.objects.length, 2);
model.state.mode = 'object'; model.begin('Move');
assert.equal(model.canJoinObjects, false);
model.joinObjects(); assert.equal(model.transaction.label, 'Move');
model.cancel();
console.log('Join: transformed/mirrored geometry, identity, selection, undo/redo, coincident shells, singular target and mode/transaction boundaries passed.');
