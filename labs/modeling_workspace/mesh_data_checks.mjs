import assert from 'node:assert/strict';
import { ModelingDocument, box, edgesOf, worldPoint, extrudeMesh, loopCutMesh, loopCutPath, looseParts } from './document.js';
import { selectionParts, materialParts, assignMaterial, faceMaterial, appendMesh } from './mesh_data.js';
import { bevelMesh } from './bevel.js';

const red = {id:'red',name:'Red',color:'#ff0000'}, blue={id:'blue',name:'Blue',color:'#0000ff'};
const validate = object => {
  for (const face of object.faces) for (const index of face) assert.ok(index>=0 && index<object.vertices.length);
  for (const edge of object.looseEdges || []) for(const index of edge) assert.ok(index>=0 && index<object.vertices.length);
  if(object.faceMaterials) {
    assert.equal(object.faceMaterials.length,object.faces.length);
    for(const index of object.faceMaterials) assert.ok(index>=0 && index<object.materials.length);
  }
  if(object.faceUVs) {
    assert.equal(object.faceUVs.length,object.faces.length);
    object.faceUVs.forEach((uv,i)=>{if(uv)assert.equal(uv.length,object.faces[i].length);});
  }
};
const a=box('A',[2,2,2],[0,0,0]);assignMaterial(a,red);
a.faceUVs=a.faces.map(()=>[[0,0],[1,0],[1,1],[0,1]]);
const b=box('B',[2,2,2],[4,0,0]);assignMaterial(b,blue);b.scale=[-2,.5,1];
b.faceUVs=b.faces.map(()=>[[.1,.2],[.3,.4],[.5,.6],[.7,.8]]);
const model=new ModelingDocument();model.state.mode='object';model.state.objects=[a,b];
model.selectObject(b.id);model.selectObject(a.id,true);
const before=model.snapshot();model.joinObjects();validate(model.active);
assert.equal(faceMaterial(model.active,0).id,'red');assert.equal(faceMaterial(model.active,6).id,'blue');
assert.deepEqual(model.active.faceUVs[6],[...b.faceUVs[0]].reverse());
const joined=model.snapshot();model.separateObjects('material');assert.equal(model.state.objects.length,2);
assert.equal(model.state.objects[0].materials.length,1);assert.equal(model.state.objects[1].materials.length,1);
model.state.objects.forEach(validate);model.undo();assert.deepEqual(model.state,joined);
model.undo();assert.deepEqual(model.state,before);model.redo();assert.deepEqual(model.state,joined);

for(const domain of ['vertex','edge','face']) {
  const mesh=box('Source',[2,2,2],[0,0,0]);assignMaterial(mesh,red);
  const parts=selectionParts(mesh,domain,[0]);assert.equal(parts.length,2);
  for(const part of parts)validate(part);
  const detached=parts[1];
  assert.equal(detached.vertices.length,{vertex:1,edge:2,face:4}[domain]);
  assert.equal(detached.faces.length,domain==='face'?1:0);
  assert.equal(detached.looseEdges.length,domain==='edge'?1:0);
  const target={...structuredClone(mesh),...parts[0]};
  const count=target.vertices.length;appendMesh(target,detached);validate(target);
  assert.equal(target.vertices.length,count+detached.vertices.length);
  assert.ok(looseParts(target).length>=2,'Join must not weld the detached selection');
}

const mixed=box('Mixed',[2,2,2],[0,0,0]);assignMaterial(mixed,red);assignMaterial(mixed,blue,[1]);
mixed.vertices.push([5,0,0],[6,0,0],[7,0,0]);mixed.looseEdges=[[8,9]];
assert.equal(looseParts(mixed).length,3);
assert.equal(materialParts(mixed).length,3);
const bevel=bevelMesh(mixed,[0],.1,2);assert.equal(bevel.error,undefined);validate(bevel.object);
assert.equal(bevel.object.looseEdges.length,1);assert.ok(looseParts(bevel.object).length>=3);
assert.ok(bevel.object.faces.some((_,i)=>faceMaterial(bevel.object,i).id==='blue'));
const extruded=extrudeMesh(mixed,[1],.2);assert.equal(extruded.error,undefined);validate(extruded.object);
assert.equal(extruded.object.looseEdges.length,1);
for(let i=mixed.faces.length;i<extruded.object.faces.length;i++)assert.equal(faceMaterial(extruded.object,i).id,'blue');
const cut=loopCutMesh(mixed,loopCutPath(mixed,0),.5,2);assert.equal(cut.error,undefined);validate(cut.object);
assert.ok(cut.object.faces.some((_,i)=>faceMaterial(cut.object,i).id==='blue'));

// Coincident disconnected shells must not be implicitly welded by a later bevel.
const coincident=box('Shells',[2,2,2],[0,0,0]);appendMesh(coincident,box('Other',[2,2,2],[0,0,0]));
const beveled=bevelMesh(coincident,[0],.1,2);assert.equal(beveled.error,undefined);validate(beveled.object);
assert.equal(looseParts(beveled.object).length,2);
const wireModel=new ModelingDocument();wireModel.state.mode='modeling';wireModel.state.domain='vertex';
wireModel.state.objects=[{...box('Point',[1,1,1],[0,0,0]),vertices:[[1,2,3]],faces:[],looseEdges:[]}];
wireModel.state.active=wireModel.state.objects[0].id;wireModel.state.selection=[wireModel.state.active];wireModel.state.elements=[0];
assert.equal(wireModel.deleteSelectedElements(),true);assert.equal(wireModel.active.vertices.length,0);wireModel.undo();assert.equal(wireModel.active.vertices.length,1);
console.log('Material/UV preservation, mirrored Join, point/edge/face split, material/loose split, mixed geometry editing and undo passed.');
