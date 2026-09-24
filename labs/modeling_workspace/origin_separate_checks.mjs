import assert from 'node:assert/strict';
import { ModelingDocument, box, worldPoint, setObjectOrigin, looseParts } from './document.js';
import { Vector3 } from './vendor/three.module.min.js';

const world = object => object.vertices.map(v => worldPoint(object, v).toArray());
const fixture = () => {
  const model = new ModelingDocument();
  const object = box('Box', [2,3,4], [3,-2,5]);
  object.rotation = [23,45,16]; object.scale = [-2,.5,3];
  model.state.objects = [object]; model.state.mode = 'object'; model.selectObject(object.id);
  return model;
};
for (const delta of [[0,0,0], [2,-5,1]]) {
  const model = fixture(), before = model.snapshot(), original = world(model.active);
  model.begin('Move origins'); model.moveOrigins(delta);
  world(model.active).forEach((p,i) => assert.ok(new Vector3(...p).distanceTo(new Vector3(...original[i])) < 1e-10, `Vertex ${i} moved`));
  assert.deepEqual(model.active.position, before.objects[0].position.map((v,i)=>v+delta[i]));
  model.cancel(); assert.deepEqual(model.state, before);
  model.begin('Move origins'); model.moveOrigins(delta); model.commit();
  assert.equal(model.past.length, delta.some(Boolean) ? 1 : 0);
  if (model.past.length) {
    const after = model.snapshot(); model.undo(); assert.deepEqual(model.state, before);
    model.redo(); assert.deepEqual(model.state, after);
  }
}
for (const bottom of [false,true]) {
  const model = fixture(), original = world(model.active);
  model.centerOrigins(bottom);
  for (let axis=0;axis<3;axis++) {
    const values=original.map(v=>v[axis]), min=Math.min(...values), max=Math.max(...values);
    assert.equal(model.active.position[axis], bottom && axis===2 ? min : (min+max)/2);
  }
  world(model.active).forEach((p,i)=>assert.ok(new Vector3(...p).distanceTo(new Vector3(...original[i]))<1e-10));
}
const model=fixture();
const source=box('Other',[1,2,3],[-4,2,7]); source.rotation=[0,30,10];
model.state.objects.push(source); model.selectObject(source.id,true); model.joinObjects();
assert.equal(looseParts(model.active).length,2);
// Further geometry editing does not depend on a hidden Join snapshot.
model.execute('Edit joined geometry',()=>{model.active.vertices[0][2]+=.25;});
const joined=model.snapshot(), allWorld=world(model.active).map(p=>p.map(n=>n.toFixed(8)).join(',')).sort();
const ids=model.separateObjects(); assert.equal(ids.length,1);
const separated=model.snapshot();
assert.deepEqual(model.state.objects.flatMap(world).map(p=>p.map(n=>n.toFixed(8)).join(',')).sort(),allWorld);
assert.deepEqual(model.state.selection, joined.selection);
assert.equal(new Set(model.state.objects.map(o=>o.id)).size,2);
model.undo(); assert.deepEqual(model.state,joined); model.redo(); assert.deepEqual(model.state,separated);
const count=model.past.length; assert.deepEqual(model.separateObjects(),[]); assert.equal(model.past.length,count);
const faces=fixture(); faces.state.mode='modeling'; faces.state.domain='face'; faces.state.elements=[0];
const original=faces.snapshot();
assert.equal(faces.separateObjects("selection").length,1);
assert.equal(faces.active.faces.length,5); assert.equal(faces.state.objects[1].faces.length,1);
assert.equal(faces.state.objects[1].vertices.length,4);
for(const o of faces.state.objects) for(const f of o.faces) for(const v of f) assert.ok(v>=0 && v<o.vertices.length);
faces.undo(); assert.deepEqual(faces.state,original);
faces.begin('Busy'); assert.deepEqual(faces.separateObjects(),[]); faces.cancel();
const singular=box('Zero',[1,1,1],[0,0,0]); singular.scale=[0,1,1];
const untouched=structuredClone(singular); assert.equal(setObjectOrigin(singular,[1,0,0]),false); assert.deepEqual(singular,untouched);
console.log('Origin world-space invariance, cancel/history, center/bottom, post-edit loose-part separation and selected-face separation passed.');
