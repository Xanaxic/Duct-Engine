import { clone } from './mesh.js';
import { edgeKey, edges, parts, participating } from './selection.js';
import { toWorld } from './transform.js';

const field = { vertex: 'vertices', edge: 'edges', face: 'faces' };
const value = hit => hit.key ?? hit.index;

function commit(app, update) {
  const before = clone(app.scene);
  update();
  if (!app.history.push(before, app.scene, 'selection', 'Select', app.level)) return false;
  app.freezeLastOperation();
  app.setStatus(app.input.active.idleStatus);
  app.refresh();
  return true;
}

function targets(scene) { return participating(scene).map(object => object.id); }

function updateHits(app, hits, additive = false, toggle = false) {
  const mode = app.scene.componentSelection.mode;
  const key = field[mode];
  const ids = targets(app.scene);
  return commit(app, () => {
    if (!additive) for (const id of ids) parts(app.scene, id)[key] = [];
    for (const hit of hits) {
      const selected = parts(app.scene, hit.objectId)[key];
      const element = value(hit);
      if (toggle && selected.includes(element)) selected.splice(selected.indexOf(element), 1);
      else if (!selected.includes(element)) selected.push(element);
    }
    app.scene.componentSelection.activeObjectId = hits.at(-1)?.objectId ||
      (additive ? app.scene.componentSelection.activeObjectId : null);
  });
}

export function selectClick(app, hit, shift = false) {
  return updateHits(app, hit ? [hit] : [], shift, shift);
}

export function selectBox(app, hits, shift = false) { return updateHits(app, hits, shift); }

function selectedVertices(mesh, selection, mode) {
  if (mode === 'vertex') return new Set(selection.vertices);
  if (mode === 'edge') return new Set(selection.edges.flatMap(key => key.split(':').map(Number)));
  return new Set(selection.faces.flatMap(index => mesh.faces[index]?.verts || []));
}

export function switchComponentMode(app, mode) {
  const current = app.scene.componentSelection.mode;
  if (current === mode) return false;
  return commit(app, () => {
    for (const object of participating(app.scene)) {
      const selection = parts(app.scene, object.id);
      const vertices = selectedVertices(object.mesh, selection, current);
      if (mode === 'vertex') selection.vertices = [...vertices];
      if (mode === 'edge') {
        selection.edges = current === 'face'
          ? [...new Set(selection.faces.flatMap(index => {
            const face = object.mesh.faces[index];
            return face ? face.verts.map((a, i) => edgeKey(a, face.verts[(i + 1) % face.verts.length])) : [];
          }))] : edges(object.mesh).filter(key => key.split(':').every(index => vertices.has(Number(index))));
      }
      if (mode === 'face') selection.faces = object.mesh.faces.flatMap((face, index) =>
        face.verts.every(vertex => vertices.has(vertex)) ? [index] : []);
    }
    app.scene.componentSelection.mode = mode;
    app.hover = null;
  });
}

export function selectAllComponents(app, invert = false) {
  const mode = app.scene.componentSelection.mode;
  const key = field[mode];
  return commit(app, () => {
    for (const object of participating(app.scene)) {
      const selection = parts(app.scene, object.id);
      const all = mode === 'vertex' ? object.mesh.vertices.map((_, index) => index) :
        mode === 'edge' ? edges(object.mesh) : object.mesh.faces.map((_, index) => index);
      selection[key] = invert ? all.filter(item => !selection[key].includes(item)) : all;
    }
  });
}

function neighbors(mesh, mode, element) {
  if (mode === 'vertex') return edges(mesh).flatMap(key => {
    const [a, b] = key.split(':').map(Number);
    return a === element ? [b] : b === element ? [a] : [];
  });
  if (mode === 'edge') {
    const ends = element.split(':').map(Number);
    return edges(mesh).filter(key => key !== element && key.split(':').some(index => ends.includes(Number(index))));
  }
  const current = mesh.faces[element];
  if (!current) return [];
  const perimeter = new Set(current.verts.map((a, i) => edgeKey(a,
    current.verts[(i + 1) % current.verts.length])));
  return mesh.faces.flatMap((face, index) => index !== element && face.verts.some((a, i) =>
    perimeter.has(edgeKey(a, face.verts[(i + 1) % face.verts.length]))) ? [index] : []);
}

function growSet(mesh, mode, seeds) {
  const result = new Set(seeds);
  for (const item of seeds) for (const other of neighbors(mesh, mode, item)) result.add(other);
  return result;
}

export function growComponents(app, shrink = false) {
  const mode = app.scene.componentSelection.mode;
  const key = field[mode];
  return commit(app, () => {
    for (const object of participating(app.scene)) {
      const selection = parts(app.scene, object.id);
      const chosen = new Set(selection[key]);
      selection[key] = shrink ? [...chosen].filter(item => neighbors(object.mesh, mode, item)
        .every(other => chosen.has(other))) : [...growSet(object.mesh, mode, chosen)];
    }
  });
}

export function selectLinked(app, hit, fromSelection = false) {
  const mode = app.scene.componentSelection.mode;
  const key = field[mode];
  if (!hit && !fromSelection) return false;
  return commit(app, () => {
    for (const object of participating(app.scene)) {
      const selection = parts(app.scene, object.id);
      const seeds = fromSelection ? selection[key] : object.id === hit.objectId ? [value(hit)] : [];
      if (!seeds.length) { if (!fromSelection) selection[key] = []; continue; }
      const connected = new Set(seeds);
      const queue = [...seeds];
      while (queue.length) for (const other of neighbors(object.mesh, mode, queue.shift())) {
        if (!connected.has(other)) { connected.add(other); queue.push(other); }
      }
      selection[key] = [...connected];
    }
    if (hit) app.scene.componentSelection.activeObjectId = hit.objectId;
  });
}

function oppositeEdge(face, key) {
  if (face.verts.length !== 4) return null;
  const index = face.verts.findIndex((a, i) => edgeKey(a, face.verts[(i + 1) % 4]) === key);
  return index < 0 ? null : edgeKey(face.verts[(index + 2) % 4], face.verts[(index + 3) % 4]);
}

// D87 (Blender semantics). Edge loop: from each end vertex, continue straight through vertices that have
// exactly four edges, taking the edge that shares no face with the incoming edge; stop at poles, borders,
// or when the loop closes.
function edgeFaces(mesh, key) {
  return mesh.faces.map((face, index) => ({ face, index })).filter(({ face }) =>
    face.verts.some((a, i) => edgeKey(a, face.verts[(i + 1) % face.verts.length]) === key)).map(item => item.index);
}

function vertexEdges(mesh, vertex) {
  return edges(mesh).filter(key => key.split(':').map(Number).includes(vertex));
}

function edgeLoop(mesh, start) {
  const result = new Set([start]);
  for (const origin of start.split(':').map(Number)) {
    let incoming = start, vertex = origin;
    for (let guard = 0; guard < 10000; guard++) {
      const around = vertexEdges(mesh, vertex);
      if (around.length !== 4) break;
      const incomingFaces = new Set(edgeFaces(mesh, incoming));
      const next = around.find(key => key !== incoming && !edgeFaces(mesh, key).some(face => incomingFaces.has(face)));
      if (!next || result.has(next)) break;
      result.add(next);
      incoming = next;
      vertex = next.split(':').map(Number).find(item => item !== vertex);
    }
  }
  return [...result];
}

// D87. Edge ring: step across each quad to the opposite edge, in both directions, until a non-quad,
// a border, or the start edge is reached.
function edgeRing(mesh, start) {
  const result = new Set([start]);
  const queue = [start];
  while (queue.length) {
    const current = queue.shift();
    for (const face of mesh.faces) {
      const opposite = oppositeEdge(face, current);
      if (opposite && !result.has(opposite)) { result.add(opposite); queue.push(opposite); }
    }
  }
  return [...result];
}

function faceRing(app, object, faceIndex, pointer) {
  const face = object.mesh.faces[faceIndex];
  if (!face || face.verts.length !== 4) return [faceIndex];
  const rect = app.view.canvas.getBoundingClientRect();
  const screen = vertex => {
    const point = app.view.project(toWorld(object, object.mesh.vertices[vertex]));
    return { x: rect.left + point.x, y: rect.top + point.y };
  };
  const distance = (a, b) => {
    const dx = b.x - a.x, dy = b.y - a.y;
    const t = Math.max(0, Math.min(1, ((pointer.x - a.x) * dx + (pointer.y - a.y) * dy) /
      (dx * dx + dy * dy || 1)));
    return Math.hypot(pointer.x - a.x - t * dx, pointer.y - a.y - t * dy);
  };
  const edgesOf = faceEdgesForRing(face);
  const nearest = edgesOf.map(([key, a, b]) => ({ key, distance: distance(screen(a), screen(b)) }))
    .sort((a, b) => a.distance - b.distance)[0].key;
  const result = new Set([faceIndex]);
  const queue = [nearest, oppositeEdge(face, nearest)];
  const seenEdges = new Set();
  while (queue.length) {
    const crossing = queue.shift();
    if (!crossing || seenEdges.has(crossing)) continue;
    seenEdges.add(crossing);
    const next = object.mesh.faces.findIndex((candidate, index) => !result.has(index) &&
      candidate.verts.some((a, i) => edgeKey(a, candidate.verts[(i + 1) % candidate.verts.length]) === crossing));
    if (next < 0) continue;
    result.add(next);
    queue.push(oppositeEdge(object.mesh.faces[next], crossing));
  }
  return [...result];
}

function faceEdgesForRing(face) {
  return face.verts.map((a, index) => [edgeKey(a, face.verts[(index + 1) % face.verts.length]),
    a, face.verts[(index + 1) % face.verts.length]]);
}

export function selectLoop(app, hit, ring = false, pointer = null) {
  if (!hit) return false;
  const object = app.scene.objects.find(item => item.id === hit.objectId);
  if (!object) return false;
  const mode = app.scene.componentSelection.mode;
  if (mode === 'edge') {
    const keys = ring ? edgeRing(object.mesh, hit.key) : edgeLoop(object.mesh, hit.key);
    return updateHits(app, keys.map(key => ({ kind: 'edge', objectId: hit.objectId, key })));
  }
  if (mode === 'face') {
    const indices = pointer ? faceRing(app, object, hit.index, pointer) : [hit.index];
    return updateHits(app, indices.map(index => ({ kind: 'face', objectId: hit.objectId, index })));
  }
  return false;
}
