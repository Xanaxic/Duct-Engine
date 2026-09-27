import { edges, participating } from './selection.js';
import { worldMesh } from './transform.js';

function screen(view, point) {
  const rect = view.canvas.getBoundingClientRect();
  const projected = view.project(point);
  return { x: rect.left + projected.x, y: rect.top + projected.y };
}

function distanceSegment(x, y, a, b) {
  const dx = b.x - a.x, dy = b.y - a.y;
  const t = Math.max(0, Math.min(1, ((x - a.x) * dx + (y - a.y) * dy) / (dx * dx + dy * dy || 1)));
  return Math.hypot(x - a.x - t * dx, y - a.y - t * dy);
}

export function visiblePoint(view, point) {
  const projected = screen(view, point);
  const hit = view.pick(projected.x, projected.y);
  if (!hit) return true;
  const eye = view.camera.position.toArray();
  const distance = p => Math.hypot(...p.map((value, axis) => value - eye[axis]));
  return distance(point) <= distance(hit.point) + 1e-4;
}

export function pickComponent(app, x, y) {
  const objects = participating(app.scene).filter(object => app.arrange.pickable(object));
  const mode = app.scene.componentSelection.mode;
  if (mode === 'face') {
    const hit = app.view.pick(x, y);
    return hit && objects.some(object => object.id === hit.objectId)
      ? { kind: 'face', objectId: hit.objectId, index: hit.faceIndex } : null;
  }
  let best = null, bestDistance = mode === 'vertex' ? 12 : 10;
  for (const object of objects) {
    const mesh = worldMesh(object);
    if (mode === 'vertex') {
      mesh.vertices.forEach((point, index) => {
        const p = screen(app.view, point);
        const distance = Math.hypot(x - p.x, y - p.y);
        if (distance < bestDistance && visiblePoint(app.view, point)) {
          bestDistance = distance; best = { kind: 'vertex', objectId: object.id, index };
        }
      });
    } else for (const key of edges(mesh)) {
      const [a, b] = key.split(':').map(Number);
      const distance = distanceSegment(x, y, screen(app.view, mesh.vertices[a]),
        screen(app.view, mesh.vertices[b]));
      if (distance < bestDistance && visiblePoint(app.view, mesh.vertices[a]) &&
          visiblePoint(app.view, mesh.vertices[b])) {
        bestDistance = distance; best = { kind: 'edge', objectId: object.id, key };
      }
    }
  }
  return best;
}

export function boxComponents(app, from, to) {
  const rect = { left: Math.min(from.x, to.x), right: Math.max(from.x, to.x),
    top: Math.min(from.y, to.y), bottom: Math.max(from.y, to.y) };
  const inside = point => {
    const p = screen(app.view, point);
    return p.x >= rect.left && p.x <= rect.right && p.y >= rect.top && p.y <= rect.bottom &&
      visiblePoint(app.view, point);
  };
  const hits = [];
  for (const object of participating(app.scene).filter(item => app.arrange.pickable(item))) {
    const mesh = worldMesh(object);
    const mode = app.scene.componentSelection.mode;
    if (mode === 'vertex') mesh.vertices.forEach((point, index) => {
      if (inside(point)) hits.push({ kind: 'vertex', objectId: object.id, index });
    });
    if (mode === 'edge') for (const key of edges(mesh)) {
      const [a, b] = key.split(':').map(Number);
      if (inside(mesh.vertices[a]) && inside(mesh.vertices[b])) hits.push({ kind: 'edge', objectId: object.id, key });
    }
    if (mode === 'face') mesh.faces.forEach((face, index) => {
      if (face.verts.every(vertex => inside(mesh.vertices[vertex]))) {
        hits.push({ kind: 'face', objectId: object.id, index });
      }
    });
  }
  return hits;
}
