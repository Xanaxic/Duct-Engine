// Scene drawing: document -> renderer groups. Rebuilt on change; hover/preview layers rebuilt cheaply.
import * as THREE from 'three';
import { allEdges, edgeVerts, faceCenter } from '../geo/mesh.js';
import { csel, editObjects, toWorld, worldVerts } from '../doc.js';
import { triangulateFace } from '../geo/triangulate.js';

const C = {
  outline: '#f58020', outlineSoft: '#9a5a22', edge: '#141414', objEdge: '#1b1d1f',
  cage: '#0a0b0c', cageSel: '#ffae52', vert: '#050505', vertSel: '#ffb35c', active: '#ffffff',
  hover: '#ffd24a', faceSel: '#f58020', preview: '#ffd24a', ghost: '#6a6f75',
};

export class Draw {
  constructor(app) { this.app = app; this.solids = []; this.hoverKey = ''; this.preview = null; }

  isVisible(o) {
    const iso = this.app.state.view.isolate;
    return !o.hidden && (!iso || iso.includes(o.id));
  }

  rebuild() {
    const { r, state } = this.app;
    const doc = this.app.previewState || state;
    r.clear(r.world); r.clear(r.lines); r.clear(r.overlay);
    this.solids = [];
    this.edgeLines = new Map();
    this.playerLabel = null;
    const editing = new Set(editObjects(doc).map(o => o.id));
    const iso = state.view.isolate;
    const selected = [];
    for (const o of doc.objects) {
      if (o.hidden) continue;
      const W = worldVerts(o);
      const ghost = Boolean(iso && !iso.includes(o.id)) && state.view.ghost;
      const cutaway = this.app.tools.t?.id === 'hollow' && doc.sel.includes(o.id);
      if (iso && !iso.includes(o.id) && !state.view.ghost) continue;
      const shade = state.view.shade;
      const mesh = r.buildObject(o, W, ghost, shade);
      mesh.userData.ghost = ghost;
      if (cutaway) {
        // Section view: clip the room with a plane through its middle, facing the camera, so you look into it
        // and read the wall thickness in the cut, like an architectural section.
        const pts = W, lo = [0, 1, 2].map(k => Math.min(...pts.map(p => p[k]))), hi = [0, 1, 2].map(k => Math.max(...pts.map(p => p[k])));
        const c = new THREE.Vector3(...lo.map((x, k) => (x + hi[k]) / 2));
        const toCam = r.camera.position.clone().sub(c); toCam.z = 0;
        if (toCam.lengthSq() < 1e-6) toCam.set(0, -1, 0);
        toCam.normalize();
        const plane = new THREE.Plane(toCam.clone().negate(), toCam.dot(c));
        const mats = (Array.isArray(mesh.material) ? mesh.material : [mesh.material]).map(m0 => {
          const m1 = m0.clone(); m1.clippingPlanes = [plane]; m1.side = THREE.DoubleSide; return m1;
        });
        mesh.material = mats;
        r.gl.localClippingEnabled = true;
        // Cap outline along the cut so the wall section reads as a band.
        const cut = [];
        for (const k of allEdges(o.mesh)) {
          const [a, b2] = edgeVerts(k).map(i => new THREE.Vector3(...W[i]));
          const da = plane.distanceToPoint(a), db = plane.distanceToPoint(b2);
          if (da * db < 0) { const t = da / (da - db); cut.push(a.clone().lerp(b2, t).toArray()); }
        }
        this.cutSegments = cut;
        const section = [];
        for (const f of o.mesh.f) {
          const hits = [];
          f.v.forEach((a, i) => {
            const b2 = f.v[(i + 1) % f.v.length];
            const A = new THREE.Vector3(...W[a]), B = new THREE.Vector3(...W[b2]);
            const da = plane.distanceToPoint(A), db = plane.distanceToPoint(B);
            if (da * db < 0) hits.push(A.clone().lerp(B, da / (da - db)).toArray());
          });
          if (hits.length === 2) section.push(hits);
        }
        const line = r.segments(section, '#ffb35c', 2.4, { order: 6, depthTest: false });
        if (line) r.overlay.add(line);
      }
      if (!ghost) mesh.layers.enable(1); // occluder for overlay depth pre-pass
      r.world.add(mesh);
      this.solids.push(mesh);
      if (ghost) continue;
      const pairs = allEdges(o.mesh).map(k => edgeVerts(k).map(i => W[i]));
      if (state.view.tris) {
        const real = new Set(allEdges(o.mesh));
        const diag = [];
        for (const f of o.mesh.f) for (const t of triangulateFace(o.mesh, f)) {
          for (let i = 0; i < 3; i++) {
            const a = t[i], b = t[(i + 1) % 3], k = a < b ? `${a}:${b}` : `${b}:${a}`;
            if (!real.has(k)) { diag.push([W[a], W[b]]); real.add(k); }
          }
        }
        const tri = r.segments(diag, '#5fb3ff', 1, { opacity: 0.85, order: 3 });
        if (tri) r.lines.add(tri);
      }
      if (editing.has(o.id)) {
        // Edit cage: every edge, always, on top of the surface.
        const cage = r.segments(pairs, C.cage, 1.6, { opacity: 1 });
        if (cage) r.lines.add(cage);
        if (state.view.xray) {
          const back = r.segments(pairs, C.cage, 1, { opacity: 0.35, depthTest: false, order: 1 });
          if (back) r.overlay.add(back);
        }
      } else {
        // Subtle object edges so blockouts read as volumes; Wireframe shading makes them explicit.
        const wire = state.view.shade === 'wire';
        // Dense organic meshes (terrain) would turn into a wire carpet: skip their edges unless in Wireframe.
        const dense = o.mesh.f.length > 200 && /Terrain|Sphere/.test(o.name);
        if ((!state.view.edges || dense) && !wire) { if (doc.level === 'object' && doc.sel.includes(o.id)) selected.push(mesh); continue; }
        const soft = r.segments(pairs, wire ? '#c9cdd1' : C.objEdge, wire ? 1.1 : 1, { opacity: wire ? 0.7 : 0.55 });
        if (soft) this.edgeLines.set(o.id, soft);
        if (soft) r.lines.add(soft);
        if (doc.level === 'object' && doc.sel.includes(o.id)) selected.push(mesh);
      }
    }
    r.outline.selectedObjects = selected;
    if (state.view.player) this.drawPlayer(doc);
    if (doc.level === 'edit') this.drawEditSelection(doc);
    this.drawPreview();
    this.drawHover(true);
    this.app.gizmo.sync();
  }

  // Replace one object's solid + edge lines in place (sculpt fast path).
  refreshObject(id) {
    const { r } = this.app;
    const doc = this.app.previewState || this.app.state;
    const o = doc.objects.find(x => x.id === id);
    const old = this.solids.find(m => m.userData.id === id);
    if (!o || !old) { this.rebuild(); return; }
    const W = worldVerts(o);
    const mesh = r.buildObject(o, W, false, this.app.state.view.shade);
    mesh.layers.enable(1);
    r.world.remove(old); old.geometry.dispose();
    r.world.add(mesh);
    this.solids[this.solids.indexOf(old)] = mesh;
    const line = this.edgeLines?.get(id);
    if (line) { r.lines.remove(line); line.geometry.dispose(); }
    const dense = o.mesh.f.length > 200 && /Terrain|Sphere/.test(o.name);
    if (!dense || this.app.state.view.shade === 'wire') {
      const pairs = allEdges(o.mesh).map(k => edgeVerts(k).map(i => W[i]));
      const soft = r.segments(pairs, C.objEdge, 1, { opacity: 0.55 });
      if (soft) { soft.userData.id = id; r.lines.add(soft); this.edgeLines.set(id, soft); }
    }
    r.outline.selectedObjects = r.outline.selectedObjects.map(m => (m === old ? mesh : m));
  }

  // Sculpt brush rings: inner (full strength) and outer (falloff edge) on the surface under the cursor.
  drawBrush() {
    const { r } = this.app;
    if (!this.brushGroup) { this.brushGroup = new THREE.Group(); r.overlayScene.add(this.brushGroup); }
    const ring = this.app.tools.t?.id === 'sculpt' ? this.app.tools.t.d.ring(this.app.tools.t) : null;
    const key = ring ? `${ring.center.map(x => x.toFixed(3))}|${ring.inner}|${ring.outer}|${ring.hot}` : '';
    if (key === this.brushKey) return;
    this.brushKey = key;
    r.clear(this.brushGroup);
    if (!ring) return;
    const circle = (rad, color, width, opacity) => {
      const pts = [];
      for (let i = 0; i < 64; i++) {
        const a0 = i / 64 * Math.PI * 2, a1 = (i + 1) / 64 * Math.PI * 2;
        const z = ring.center[2] + 0.02;
        pts.push([[ring.center[0] + Math.cos(a0) * rad, ring.center[1] + Math.sin(a0) * rad, z], [ring.center[0] + Math.cos(a1) * rad, ring.center[1] + Math.sin(a1) * rad, z]]);
      }
      return r.segments(pts, color, width, { depthTest: false, order: 9, opacity });
    };
    // The ring being sized (F / Ctrl+F) is drawn bright and thick, the other one dims back.
    const hot = ring.hot;
    const outer = circle(ring.outer, '#ffffff', hot === 'radius' ? 2.6 : 1.4, hot && hot !== 'radius' ? 0.45 : 0.9);
    const inner = circle(Math.max(0.02, ring.inner), '#ffb35c', hot === 'hardness' ? 2.8 : 2, hot && hot !== 'hardness' ? 0.5 : 1);
    const dot = circle(Math.min(0.06, ring.outer * 0.03), '#ffffff', 2, hot ? 1 : 0.7);
    for (const l of [outer, inner, dot]) if (l) this.brushGroup.add(l);
  }

  // Player scale reference (D42): 1.80 m capsule, 0.60 m wide, standing next to the selection (or at the origin).
  drawPlayer(doc) {
    const { r } = this.app;
    const sel = doc.objects.filter(o => doc.sel.includes(o.id));
    let at = [0, 0, 0];
    if (sel.length) {
      const pts = sel.flatMap(worldVerts);
      const lo = [Math.min(...pts.map(p => p[0])), Math.min(...pts.map(p => p[1]))];
      at = [lo[0] - 0.7, lo[1] - 0.7, 0];
    }
    const body = new THREE.Mesh(new THREE.CapsuleGeometry(0.3, 1.2, 6, 16),
      new THREE.MeshStandardMaterial({ color: '#3d8fd6', roughness: 0.6, transparent: true, opacity: 0.85 }));
    body.rotation.x = Math.PI / 2;
    body.position.set(at[0], at[1], 0.9);
    r.world.add(body);
    const eye = [[at[0] - 0.35, at[1], 1.62], [at[0] + 0.35, at[1], 1.62]];
    const top = [[at[0] - 0.45, at[1], 1.8], [at[0] + 0.45, at[1], 1.8]];
    const lines = r.segments([eye, top, [[at[0], at[1], 0], [at[0], at[1], 1.8]]], '#9fd0ff', 1.2, { opacity: 0.9, order: 3 });
    if (lines) r.overlay.add(lines);
    this.playerLabel = { at: [at[0] + 0.5, at[1], 1.8], text: '1.80 m' };
  }

  drawEditSelection(doc) {
    const { r } = this.app;
    const xray = doc.view?.xray ?? this.app.state.view.xray;
    for (const o of editObjects(doc)) {
      const W = worldVerts(o);
      const s = csel(doc, o.id);
      const activeObj = doc.sel[doc.sel.length - 1] === o.id;
      if (doc.comp === 'vert') {
        const all = W.filter((_, i) => !s.verts.includes(i));
        const halo = r.points(all, '#c8ccd0', 8, { depthTest: !xray, order: 4 });
        if (halo) r.overlay.add(halo);
        const dots = r.points(all, C.vert, 5, { depthTest: !xray, order: 4 });
        if (dots) r.overlay.add(dots);
        const sel = r.points(s.verts.map(i => W[i]), C.vertSel, 9, { depthTest: !xray, order: 5 });
        if (sel) r.overlay.add(sel);
        const last = s.verts[s.verts.length - 1];
        if (activeObj && last !== undefined) { const a = r.points([W[last]], C.active, 7, { depthTest: !xray, order: 6 }); if (a) r.overlay.add(a); }
      }
      if (doc.comp === 'edge') {
        const sel = r.segments(s.edges.map(k => edgeVerts(k).map(i => W[i])), C.cageSel, 2.6, { order: 5, depthTest: !xray });
        if (sel) r.overlay.add(sel);
        const last = s.edges[s.edges.length - 1];
        if (activeObj && last) { const a = r.segments([edgeVerts(last).map(i => W[i])], C.active, 2.6, { order: 6, depthTest: !xray }); if (a) r.overlay.add(a); }
      }
      if (doc.comp === 'face') {
        this.faceFill(o, W, s.faces, C.faceSel, 0.32, 5);
        const edges = [...new Set(s.faces.flatMap(fi => o.mesh.f[fi] ? o.mesh.f[fi].v.map((a, i, v) => [a, v[(i + 1) % v.length]].sort().join(':')) : []))];
        const sel = r.segments(edges.map(k => edgeVerts(k).map(i => W[i])), C.cageSel, 2, { order: 5, depthTest: !xray });
        if (sel) r.overlay.add(sel);
        // Face dots help clicking small faces.
        const dots = r.points(o.mesh.f.map((f, fi) => s.faces.includes(fi) ? null : toWorld(o, faceCenter(o.mesh, f))).filter(Boolean), '#2a2d30', 3, { order: 4 });
        if (dots) r.overlay.add(dots);
      }
    }
  }

  faceFill(o, W, faces, color, opacity, order, into = this.app.r.overlay, depthTest = true) {
    const pos = [];
    for (const fi of faces) {
      const f = o.mesh.f[fi];
      if (!f) continue;
      for (const t of triangulateFace(o.mesh, f)) for (const i of t) pos.push(...W[i]);
    }
    if (!pos.length) return;
    const geo = new THREE.BufferGeometry();
    geo.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
    const mat = new THREE.MeshBasicMaterial({ color, transparent: true, opacity, depthTest, depthWrite: false, side: THREE.DoubleSide,
      polygonOffset: true, polygonOffsetFactor: -2, polygonOffsetUnits: -2 });
    const mesh = new THREE.Mesh(geo, mat);
    mesh.renderOrder = order;
    into.add(mesh);
  }

  // Hover layer: separate group so moving the mouse never rebuilds the scene.
  drawHover(force = false) {
    const { r } = this.app;
    const h = this.app.hover;
    const key = JSON.stringify(h) + JSON.stringify(this.app.hoverExtra || null);
    if (!force && key === this.hoverKey) return;
    this.hoverKey = key;
    if (!this.hoverGroup) { this.hoverGroup = new THREE.Group(); r.overlayScene.add(this.hoverGroup); }
    r.clear(this.hoverGroup);
    if (!h) return;
    const doc = this.app.previewState || this.app.state;
    const o = doc.objects.find(x => x.id === h.id);
    if (!o) return;
    const W = worldVerts(o);
    const xray = this.app.state.view.xray;
    if (h.kind === 'object') {
      const pairs = allEdges(o.mesh).map(k => edgeVerts(k).map(i => W[i]));
      const line = r.segments(pairs, C.hover, 1.4, { opacity: 0.8, order: 4 });
      if (line) this.hoverGroup.add(line);
    }
    if (h.kind === 'face' || h.kind === 'wall') this.faceFill(o, W, [h.index], h.invalid ? '#e0524c' : C.hover, 0.22, 6, this.hoverGroup);
    if (h.kind === 'edge') {
      const loop = this.app.hoverExtra?.edges;
      const keys = loop?.length ? loop : [h.key];
      const line = r.segments(keys.map(k => edgeVerts(k).map(i => W[i])), C.hover, 2.6, { order: 7, depthTest: !xray });
      if (line) this.hoverGroup.add(line);
    }
    if (h.kind === 'vert') { const p = r.points([W[h.index]], C.hover, 9, { order: 7, depthTest: !xray }); if (p) this.hoverGroup.add(p); }
    if (this.app.hoverExtra?.faces?.length) this.faceFill(o, W, this.app.hoverExtra.faces, C.hover, 0.16, 6, this.hoverGroup);
  }

  // Preview lines from the active tool (loop cut guide, block base, opening rectangle).
  drawPreview() {
    const { r } = this.app;
    if (!this.previewGroup) { this.previewGroup = new THREE.Group(); r.overlayScene.add(this.previewGroup); }
    r.clear(this.previewGroup);
    const p = this.app.toolPreview;
    if (!p) return;
    if (p.lines?.length) {
      const line = r.segments(p.lines, p.color || C.preview, p.width || 2, { order: 8, depthTest: p.depthTest ?? false });
      if (line) this.previewGroup.add(line);
    }
    if (p.dots?.length) { const d = r.points(p.dots, p.color || C.preview, 8, { order: 9, depthTest: false }); if (d) this.previewGroup.add(d); }
  }
}
