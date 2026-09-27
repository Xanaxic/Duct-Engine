// Edit-mode selection: click / shift-toggle / box / loop / ring / linked / grow / shrink / all / invert.
import { allEdges, edgeKey, edgeVerts, faceEdges, topology, clone, dist } from '../geo/mesh.js';
import { csel, editObjects } from '../doc.js';

const FIELD = { vert: 'verts', edge: 'edges', face: 'faces' };
const val = h => h.kind === 'edge' ? h.key : h.index;

export function clearEdit(st) { for (const o of editObjects(st)) st.csel[o.id] = { verts: [], edges: [], faces: [] }; }

export function selectHits(st, hits, mode = 'set') {
  const next = clone(st);
  const f = FIELD[next.comp];
  if (mode === 'set') clearEdit(next);
  for (const h of hits) {
    const s = csel(next, h.id);
    const v = val(h);
    const i = s[f].indexOf(v);
    if (mode === 'toggle' && i >= 0) s[f].splice(i, 1);
    else if (mode === 'sub') { if (i >= 0) s[f].splice(i, 1); }
    else if (i < 0) s[f].push(v);
    else if (mode === 'toggle' || mode === 'add') { s[f].splice(i, 1); s[f].push(v); } // re-activate
  }
  if (hits.length) next.sel = [...next.sel.filter(id => id !== hits[hits.length - 1].id), hits[hits.length - 1].id];
  return next;
}

// Edge loop (Blender semantics D87): walk straight through 4-valent vertices.
export function edgeLoop(mesh, start) {
  const topo = topology(mesh);
  const out = new Set([start]);
  for (const origin of edgeVerts(start)) {
    let incoming = start, v = origin;
    for (let guard = 0; guard < 4096; guard++) {
      const around = topo.vertEdges.get(v);
      if (!around || around.size !== 4) break;
      const inFaces = new Set(topo.edgeFaces.get(incoming) || []);
      const next = [...around].find(k => k !== incoming && !(topo.edgeFaces.get(k) || []).some(f => inFaces.has(f)));
      if (!next || out.has(next)) break;
      out.add(next);
      incoming = next;
      v = edgeVerts(next).find(x => x !== v);
    }
  }
  return [...out];
}

// Edge ring: across quads to the opposite edge.
export function edgeRingKeys(mesh, start) {
  const topo = topology(mesh);
  const out = new Set([start]);
  const queue = [start];
  while (queue.length) {
    const k = queue.shift();
    for (const fi of topo.edgeFaces.get(k) || []) {
      const face = mesh.f[fi];
      if (face.v.length !== 4) continue;
      const ek = faceEdges(face);
      const opp = ek[(ek.indexOf(k) + 2) % 4];
      if (!out.has(opp)) { out.add(opp); queue.push(opp); }
    }
  }
  return [...out];
}

// Face loop: the strip of quads crossed by an edge ring.
export function faceLoop(mesh, edge) {
  const topo = topology(mesh);
  const ring = edgeRingKeys(mesh, edge);
  const faces = new Set();
  for (const k of ring) for (const fi of topo.edgeFaces.get(k) || []) if (mesh.f[fi].v.length === 4) faces.add(fi);
  return [...faces];
}

// Nearest edge of a face to a world point (to choose the face-loop direction).
export function nearestFaceEdge(o, fi, worldPoint, toWorld) {
  const face = o.mesh.f[fi];
  let best = null;
  for (const k of faceEdges(face)) {
    const [a, b] = edgeVerts(k).map(i => toWorld(o, o.mesh.v[i]));
    const mid = a.map((x, i) => (x + b[i]) / 2);
    const d = dist(mid, worldPoint);
    if (!best || d < best.d) best = { k, d };
  }
  return best?.k;
}

export function linked(mesh, seedsByMode, comp) {
  const topo = topology(mesh);
  const faceSeeds = new Set();
  if (comp === 'face') seedsByMode.forEach(f => faceSeeds.add(f));
  if (comp === 'edge') seedsByMode.forEach(k => (topo.edgeFaces.get(k) || []).forEach(f => faceSeeds.add(f)));
  if (comp === 'vert') seedsByMode.forEach(v => (topo.vertFaces.get(v) || []).forEach(f => faceSeeds.add(f)));
  const seen = new Set(faceSeeds), queue = [...faceSeeds];
  while (queue.length) {
    const fi = queue.shift();
    for (const k of faceEdges(mesh.f[fi])) for (const g of topo.edgeFaces.get(k) || []) if (!seen.has(g)) { seen.add(g); queue.push(g); }
  }
  const faces = [...seen];
  if (comp === 'face') return faces;
  if (comp === 'edge') return [...new Set(faces.flatMap(fi => faceEdges(mesh.f[fi])))];
  return [...new Set(faces.flatMap(fi => mesh.f[fi].v))];
}

export function grow(mesh, s, comp, shrink = false) {
  const topo = topology(mesh);
  const verts = new Set(comp === 'vert' ? s.verts : comp === 'edge' ? s.edges.flatMap(edgeVerts) : s.faces.flatMap(fi => mesh.f[fi].v));
  if (!shrink) {
    const faces = new Set([...verts].flatMap(v => topo.vertFaces.get(v) || []));
    const vs = new Set([...faces].flatMap(fi => mesh.f[fi].v));
    return fromVerts(mesh, vs, comp);
  }
  // Shrink: drop vertices on the selection boundary.
  const keep = new Set([...verts].filter(v => (topo.vertFaces.get(v) || []).every(fi => mesh.f[fi].v.every(x => verts.has(x)))));
  return fromVerts(mesh, keep, comp);
}

export function fromVerts(mesh, vs, comp) {
  if (comp === 'vert') return [...vs];
  if (comp === 'edge') return allEdges(mesh).filter(k => edgeVerts(k).every(v => vs.has(v)));
  return mesh.f.map((f, i) => f.v.every(v => vs.has(v)) ? i : -1).filter(i => i >= 0);
}

// Convert selection between component modes (keeps what is meaningful).
export function convert(mesh, s, from, to) {
  if (from === to) return s;
  const verts = new Set(from === 'vert' ? s.verts : from === 'edge' ? s.edges.flatMap(edgeVerts) : s.faces.flatMap(fi => mesh.f[fi]?.v || []));
  const out = { verts: [], edges: [], faces: [] };
  if (to === 'vert') out.verts = [...verts];
  if (to === 'edge') out.edges = from === 'face' ? [...new Set(s.faces.flatMap(fi => mesh.f[fi] ? faceEdges(mesh.f[fi]) : []))]
    : allEdges(mesh).filter(k => edgeVerts(k).every(v => verts.has(v)));
  if (to === 'face') out.faces = fromVerts(mesh, verts, 'face');
  return out;
}

void edgeKey;
