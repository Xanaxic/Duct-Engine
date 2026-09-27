import { clone, faceNormal } from './mesh.js';
import { normalizeMesh } from './component-mesh.js';
import { edgeKey, parts, participating } from './selection.js';
import { validateMesh } from './validate.js';

function faceEdges(face) {
  return face.verts.map((a, index) => edgeKey(a, face.verts[(index + 1) % face.verts.length]));
}

function coplanar(mesh, indices) {
  const first = mesh.faces[indices[0]];
  if (!first) return false;
  const normal = faceNormal(mesh, first), point = mesh.vertices[first.verts[0]];
  return indices.every(index => {
    const face = mesh.faces[index];
    if (!face) return false;
    const other = faceNormal(mesh, face);
    return Math.abs(normal.reduce((sum, value, axis) => sum + value * other[axis], 0)) > 1 - 1e-5 &&
      face.verts.every(vertex => Math.abs(normal.reduce((sum, value, axis) =>
        sum + value * (mesh.vertices[vertex][axis] - point[axis]), 0)) < 1e-5);
  });
}

function mergedFace(mesh, indices) {
  if (!coplanar(mesh, indices)) return null;
  const boundary = new Map();
  for (const index of indices) {
    const face = mesh.faces[index];
    for (let i = 0; i < face.verts.length; i++) {
      const a = face.verts[i], b = face.verts[(i + 1) % face.verts.length];
      const key = edgeKey(a, b);
      if (boundary.has(key)) boundary.delete(key);
      else boundary.set(key, [a, b]);
    }
  }
  if (boundary.size < 3) return null;
  const links = [...boundary.values()];
  const ordered = [links[0][0], links[0][1]];
  links.splice(0, 1);
  while (links.length) {
    const next = links.findIndex(([a]) => a === ordered.at(-1));
    if (next < 0) return null;
    ordered.push(links[next][1]);
    links.splice(next, 1);
  }
  if (ordered.at(-1) !== ordered[0]) return null;
  ordered.pop();
  return { verts: ordered, material: mesh.faces[indices[0]].material };
}

function removeFaces(mesh, indices) {
  const removed = new Set(indices);
  mesh.faces = mesh.faces.filter((_, index) => !removed.has(index));
  normalizeMesh(mesh);
}

function dissolveVertex(mesh, index) {
  const adjacent = mesh.faces.map((face, faceIndex) => face.verts.includes(index) ? faceIndex : -1)
    .filter(faceIndex => faceIndex >= 0);
  const neighbors = new Set(adjacent.flatMap(faceIndex => {
    const face = mesh.faces[faceIndex], at = face.verts.indexOf(index);
    return [face.verts[(at + face.verts.length - 1) % face.verts.length],
      face.verts[(at + 1) % face.verts.length]];
  }));
  if (neighbors.size === 2) {
    for (const face of mesh.faces) face.verts = face.verts.filter(vertex => vertex !== index);
    mesh.faces = mesh.faces.filter(face => new Set(face.verts).size >= 3);
  } else {
    if (adjacent.length < 2 || !coplanar(mesh, adjacent)) return false;
    const merged = mergedFace(mesh, adjacent);
    if (!merged) return false;
    merged.verts = merged.verts.filter(vertex => vertex !== index);
    if (new Set(merged.verts).size < 3) return false;
    mesh.faces = mesh.faces.filter((_, faceIndex) => !adjacent.includes(faceIndex));
    mesh.faces.push(merged);
  }
  normalizeMesh(mesh);
  return true;
}

export function editComponents(app, dissolve = false) {
  const mode = app.scene.componentSelection.mode;
  const before = clone(app.scene);
  let skipped = 0, changed = false;
  for (const object of participating(app.scene)) {
    const selected = parts(app.scene, object.id);
    const mesh = object.mesh;
    if (mode === 'face') {
      if (!selected.faces.length) continue;
      if (dissolve) {
        const remaining = new Set(selected.faces), groups = [];
        while (remaining.size) {
          const group = [remaining.values().next().value];
          remaining.delete(group[0]);
          for (let at = 0; at < group.length; at++) {
            const perimeter = new Set(faceEdges(mesh.faces[group[at]]));
            for (const candidate of [...remaining]) {
              if (faceEdges(mesh.faces[candidate]).some(key => perimeter.has(key))) {
                remaining.delete(candidate); group.push(candidate);
              }
            }
          }
          groups.push(group);
        }
        const removed = new Set(), merged = [];
        for (const group of groups) {
          const face = group.length > 1 ? mergedFace(mesh, group) : null;
          if (!face) { skipped += group.length; continue; }
          group.forEach(index => removed.add(index)); merged.push(face);
        }
        if (!merged.length) continue;
        mesh.faces = mesh.faces.filter((_, index) => !removed.has(index)).concat(merged);
        normalizeMesh(mesh);
      } else removeFaces(mesh, selected.faces);
      changed = true;
    } else if (mode === 'edge') {
      if (!selected.edges.length) continue;
      const related = selected.edges.map(key => mesh.faces.flatMap((face, index) =>
        faceEdges(face).includes(key) ? [index] : []));
      if (dissolve) {
        const removed = new Set(), mergedFaces = [];
        for (const indices of related) {
          if (indices.length !== 2 || indices.some(index => removed.has(index))) { skipped++; continue; }
          const merged = mergedFace(mesh, indices);
          if (!merged) { skipped++; continue; }
          indices.forEach(index => removed.add(index));
          mergedFaces.push(merged);
        }
        if (mergedFaces.length) {
          mesh.faces = mesh.faces.filter((_, index) => !removed.has(index)).concat(mergedFaces);
          normalizeMesh(mesh); changed = true;
        }
      } else { removeFaces(mesh, related.flat()); changed = true; }
    } else {
      if (!selected.vertices.length) continue;
      if (dissolve) {
        for (const index of [...selected.vertices].sort((a, b) => b - a)) {
          if (dissolveVertex(mesh, index)) changed = true;
          else skipped++;
        }
      } else {
        removeFaces(mesh, mesh.faces.flatMap((face, index) =>
          face.verts.some(vertex => selected.vertices.includes(vertex)) ? [index] : []));
        changed = true;
      }
    }
    selected.vertices = []; selected.edges = []; selected.faces = [];
  }
  if (!changed) {
    app.scene = before;
    if (skipped) app.setStatus(`${skipped} ${mode === 'vertex' ? 'vertices' :
      mode === 'edge' ? 'edges' : 'faces'} skipped`);
    return false;
  }
  for (const object of participating(app.scene)) {
    const reason = validateMesh(object.mesh, false);
    if (reason) { app.scene = before; app.setStatus(`${dissolve ? 'Dissolve' : 'Delete'}: ${reason}`); return false; }
  }
  app.freezeLastOperation();
  app.history.push(before, app.scene, 'component', dissolve ? 'Dissolve' : 'Delete', app.level);
  app.setStatus(skipped ? `${skipped} ${mode === 'vertex' ? 'vertices' :
    mode === 'edge' ? 'edges' : 'faces'} skipped` : dissolve ? 'Dissolve' : 'Delete');
  app.refresh();
  return true;
}

export function createDeleteMenu(app, pointer) {
  document.querySelector('.component-delete-menu')?.remove();
  if (!app.input.active.selectionCount()) { app.setStatus('Delete · nothing selected'); return null; }
  const mode = app.scene.componentSelection.mode;
  const label = { vertex: 'Vertices', edge: 'Edges', face: 'Faces' }[mode];
  const menu = document.createElement('div');
  menu.className = 'popover component-delete-menu';
  menu.style.left = `${pointer.x}px`;
  menu.style.top = `${pointer.y}px`;
  menu.innerHTML = `<div class="popover-head">Delete</div><div class="popover-body">
    <button data-component-delete="delete">${label}</button>
    <button data-component-delete="dissolve">Dissolve ${label}</button></div>`;
  document.body.append(menu);
  return menu;
}
