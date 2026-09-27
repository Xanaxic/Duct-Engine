// Input. Keys are matched by event.code (physical key), so shortcuts work with any IME / keyboard layout (X1).
// Order: open menu > modal tool/transform > global > current level. Only this file knows about levels.
import { clone, edgeVerts, allEdges, faceCenter } from './geo/mesh.js';
import { deleteComponents, dissolveEdges } from './geo/ops.js';
import { csel, editObjects, newObject, objectBounds, selectionPoints, toWorld, worldVerts } from './doc.js';
import { clearEdit, convert, edgeLoop, edgeRingKeys, faceLoop, fromVerts, grow, linked, nearestFaceEdge, selectHits } from './tools/select.js';
import { closeMenu, menuOpen, openMenu, renderHelp, toast } from './ui/chrome.js';
import { OBJECT_ACTIONS, separateFaces } from './tools/objectops.js';
import { dissolveFaces, dissolveVerts } from './tools/verbs.js';
import { bounds } from './geo/mesh.js';

export function installInput(app) {
  const canvas = app.r.canvas;
  const vp = document.querySelector('#viewport');
  let drag = null;          // { kind: 'orbit'|'pan'|'look'|'box'|'gizmo'|'click', ... }
  let helpOpen = false;
  const tools = app.tools, tf = tools.transform;

  const inView = e => { const r = canvas.getBoundingClientRect(); return e.clientX >= r.left && e.clientX <= r.right && e.clientY >= r.top && e.clientY <= r.bottom; };
  const typing = e => e.target.matches?.('input, textarea') && !e.target.readOnly;

  // ---------------- keyboard ----------------
  window.addEventListener('keydown', e => {
    if (e.repeat && !['KeyW', 'KeyA', 'KeyS', 'KeyD', 'KeyQ', 'KeyE'].includes(e.code)) { if (!typing(e)) e.preventDefault(); return; }
    if (typing(e)) return;
    if (menuOpen()) return; // menu handles its own keys (capture listener)
    const code = e.code, ctrl = e.ctrlKey || e.metaKey, shift = e.shiftKey, alt = e.altKey;

    if (drag?.kind === 'look') { app.rig.keys.add(code); e.preventDefault(); if (code === 'Escape') { tf.cancel(); tools.cancel(); } return; }
    if (tf.active) { e.preventDefault(); tf.key(e); return; }
    if (tools.t) { e.preventDefault(); tools.key(e); return; }

    if (helpOpen && (code === 'Escape' || code === 'Slash' && shift)) { helpOpen = false; renderHelp(false); e.preventDefault(); return; }
    // Global
    if (ctrl && code === 'KeyZ' && !shift) { e.preventDefault(); app.undo(); return; }
    if (ctrl && (code === 'KeyY' || (code === 'KeyZ' && shift))) { e.preventDefault(); app.redo(); return; }
    if (code === 'Tab') { e.preventDefault(); toggleLevel(); return; }
    if (code === 'Slash' && shift) { e.preventDefault(); helpOpen = !helpOpen; renderHelp(helpOpen); return; }
    if ((code === 'Slash' || code === 'NumpadDivide') && !ctrl) { e.preventDefault(); isolate(); return; }
    if (code === 'KeyF' && !ctrl) { e.preventDefault(); frame(); return; }
    if (code === 'KeyZ' && alt) { e.preventDefault(); app.state.view.xray = !app.state.view.xray; app.changed(); toast(`X-Ray <span class="k">${app.state.view.xray ? 'on' : 'off'}</span>`); return; }
    if (code === 'KeyP' && !ctrl && (app.state.level === 'object' || shift)) { e.preventDefault(); app.state.view.player = !app.state.view.player; app.changed(); return; }
    if (code === 'KeyZ' && shift && !ctrl) { e.preventDefault(); app.state.view.wire = !app.state.view.wire; app.changed(); return; }
    if (code === 'KeyT' && ctrl && shift) { e.preventDefault(); app.state.view.tris = !app.state.view.tris; app.changed(); return; }
    if (code === 'Home') { e.preventDefault(); frameAll(); return; }
    if (code === 'Escape') { e.preventDefault(); if (app.state.view.isolate) isolate(); return; }
    // Transform tools and free transforms (both levels)
    // Keymap (one meaning per key, both levels): Q W E T = gizmo tools (select / move / rotate / scale),
    // G R S = free move / rotate / scale that follow the mouse. In Edit mode E is Extrude, so Rotate tool = rail only.
    const railKey = { KeyQ: 'select', KeyW: 'move', KeyE: 'rotate', KeyT: 'scale' }[code];
    if (railKey && !ctrl && !alt && !(app.state.level === 'edit' && code === 'KeyE')) { e.preventDefault(); tools.tool = railKey; app.changed(); return; }
    const free = { KeyG: 'move', KeyR: 'rotate', KeyS: 'scale' }[code];
    if (free && !ctrl && !alt) {
      e.preventDefault();
      if (app.mouse.inView) tf.begin(free, app.mouse.x, app.mouse.y);
      else { const c = app.selectionScreenCenter(); if (c) tf.begin(free, c.x + 80, c.y); }
      return;
    }
    if (app.state.level === 'object') objectKey(e, code, ctrl, shift); else editKey(e, code, ctrl, shift, alt);
  });
  window.addEventListener('keyup', e => app.rig.keys.delete(e.code));
  window.addEventListener('blur', () => { app.rig.keys.clear(); drag = null; });

  function objectKey(e, code, ctrl) {
    const st = app.state;
    if (code === 'KeyB' && !ctrl) { e.preventDefault(); tools.start('block'); return; }
    if (code === 'KeyH' && !ctrl) { e.preventDefault(); tools.start('hollow'); return; }
    if (code === 'KeyO' && !ctrl) { e.preventDefault(); tools.start('opening'); return; }
    if (code === 'KeyA' && !ctrl) {
      e.preventDefault();
      const before = clone(st), next = clone(st);
      next.sel = next.sel.length === next.objects.filter(o => !o.hidden).length ? [] : next.objects.filter(o => !o.hidden).map(o => o.id);
      app.commitSelection(before, next); return;
    }
    if (ctrl && code === 'KeyD') { e.preventDefault(); duplicate(); return; }
    if (ctrl && code === 'KeyJ') { e.preventDefault(); objectAction('join'); return; }
    if (ctrl && code === 'KeyA') { e.preventDefault(); objectAction('apply'); return; }
    if ((code === 'Delete' || code === 'KeyX') && !ctrl) {
      e.preventDefault();
      if (!st.sel.length) { app.flash('Nothing selected'); return; }
      const before = clone(st), next = clone(st);
      next.objects = next.objects.filter(o => !next.sel.includes(o.id));
      for (const id of next.sel) delete next.csel[id];
      next.sel = [];
      if (next.view?.isolate) next.view.isolate = next.view.isolate.filter(id => next.objects.some(o => o.id === id));
      app.commit(before, next, 'Delete');
      toast(`<span class="k">Deleted</span> ${before.sel.length} object${before.sel.length > 1 ? 's' : ''}`);
    }
  }

  function editKey(e, code, ctrl, shift, alt) {
    const st = app.state;
    const comp = { Digit1: 'vert', Digit2: 'edge', Digit3: 'face', Numpad1: 'vert', Numpad2: 'edge', Numpad3: 'face' }[code];
    if (comp && !ctrl) { e.preventDefault(); setComp(comp); return; }
    if (code === 'KeyE' && !ctrl) { e.preventDefault(); tools.start('extrude'); return; }
    if (code === 'KeyI' && !ctrl) { e.preventDefault(); tools.start('inset'); return; }
    if (code === 'KeyB' && ctrl) { e.preventDefault(); tools.start('bevel'); return; }
    if (code === 'KeyR' && ctrl) { e.preventDefault(); tools.start('loopcut'); return; }
    if (code === 'KeyM' && !ctrl) { e.preventDefault(); mergeMenu(); return; }
    if (code === 'KeyJ' && !ctrl) { e.preventDefault(); tools.start('connect'); return; }
    if (code === 'KeyF' && !ctrl && app.state.level === 'edit' && shift) { e.preventDefault(); tools.start('fill'); return; }
    if (code === 'KeyT' && ctrl && !shift) { e.preventDefault(); tools.start('triangulate'); return; }
    if (code === 'KeyD' && shift && !ctrl) { e.preventDefault(); dupFacesThenMove(); return; }
    if (code === 'KeyP' && !ctrl) { e.preventDefault(); separate(); return; }
    if (code === 'KeyA' && !ctrl && !alt) { e.preventDefault(); selectAll(); return; }
    if (code === 'KeyA' && alt) { e.preventDefault(); selectNone(); return; }
    if (code === 'KeyI' && ctrl) { e.preventDefault(); invert(); return; }
    if (code === 'KeyL' && !ctrl) { e.preventDefault(); linkedUnderCursor(shift); return; }
    if (code === 'KeyL' && ctrl) { e.preventDefault(); linkedFromSelection(); return; }
    if (ctrl && (code === 'Equal' || code === 'NumpadAdd')) { e.preventDefault(); growSel(false); return; }
    if (ctrl && (code === 'Minus' || code === 'NumpadSubtract')) { e.preventDefault(); growSel(true); return; }
    if ((code === 'Delete' || code === 'KeyX') && !ctrl) { e.preventDefault(); deleteMenu(); return; }
    void st;
  }

  // ---------------- actions ----------------
  function toggleLevel() {
    const st = app.state;
    if (tools.modal) return;
    const before = clone(st), next = clone(st);
    if (st.level === 'object') {
      const meshes = st.objects.filter(o => st.sel.includes(o.id));
      if (!meshes.length) { app.flash('Select an object, then Tab to edit it'); return; }
      next.level = 'edit';
    } else next.level = 'object';
    app.hover = null; app.hoverExtra = null;
    if (st.level === 'object' && tools.tool === 'rotate') tools.tool = 'select';
    app.commit(before, next, next.level === 'edit' ? 'Edit Mode' : 'Object Mode');
  }

  function setComp(comp) {
    const st = app.state;
    if (st.comp === comp) return;
    const before = clone(st), next = clone(st);
    for (const o of editObjects(next)) next.csel[o.id] = convert(o.mesh, csel(next, o.id), st.comp, comp);
    next.comp = comp;
    app.hover = null; app.hoverExtra = null;
    app.commitSelection(before, next);
  }

  function frame() {
    const pts = selectionPoints(app.state);
    if (!pts.length) { frameAll(); return; }
    app.rig.frame(bounds(pts));
  }
  function frameAll() {
    const b = objectBounds(app.state.objects.filter(o => !o.hidden));
    app.rig.frame(b || { center: [0, 0, 1], size: [8, 8, 2] });
  }

  function isolate() {
    const v = app.state.view;
    if (v.isolate) {
      v.isolate = null;
      if (v.savedCam) { app.rig.target.copy(v.savedCam.target); app.rig.yaw = v.savedCam.yaw; app.rig.pitch = v.savedCam.pitch; app.rig.dist = v.savedCam.dist; app.rig.apply(); }
    } else {
      if (!app.state.sel.length) { app.flash('Select what to isolate'); return; }
      v.isolate = [...app.state.sel];
      v.savedCam = { target: app.rig.target.clone(), yaw: app.rig.yaw, pitch: app.rig.pitch, dist: app.rig.dist };
      frame();
    }
    app.changed();
  }

  function duplicate() {
    const st = app.state;
    if (!st.sel.length) { app.flash('Nothing selected'); return; }
    const before = clone(st), next = clone(st);
    const ids = [];
    for (const o of st.objects.filter(o => st.sel.includes(o.id))) {
      const copy = newObject(next, o.name.replace(/_\d+$/, ''), clone(o.mesh), o.pos);
      copy.rot = [...o.rot]; copy.scl = [...o.scl];
      ids.push(copy.id);
    }
    next.sel = ids;
    app.commit(before, next, 'Duplicate');
    tf.begin('move', app.mouse.x, app.mouse.y);
  }

  function editSelect(update) {
    const before = clone(app.state), next = clone(app.state);
    update(next);
    app.commitSelection(before, next);
  }
  function selectAll() {
    editSelect(next => {
      const f = { vert: 'verts', edge: 'edges', face: 'faces' }[next.comp];
      const all = editObjects(next).every(o => csel(next, o.id)[f].length === (next.comp === 'vert' ? o.mesh.v.length : next.comp === 'edge' ? allEdges(o.mesh).length : o.mesh.f.length));
      for (const o of editObjects(next)) {
        const s = { verts: [], edges: [], faces: [] };
        if (!all) s[f] = next.comp === 'vert' ? o.mesh.v.map((_, i) => i) : next.comp === 'edge' ? allEdges(o.mesh) : o.mesh.f.map((_, i) => i);
        next.csel[o.id] = s;
      }
    });
  }
  function selectNone() { editSelect(next => clearEdit(next)); }
  function invert() {
    editSelect(next => {
      const f = { vert: 'verts', edge: 'edges', face: 'faces' }[next.comp];
      for (const o of editObjects(next)) {
        const all = next.comp === 'vert' ? o.mesh.v.map((_, i) => i) : next.comp === 'edge' ? allEdges(o.mesh) : o.mesh.f.map((_, i) => i);
        const cur = new Set(csel(next, o.id)[f]);
        next.csel[o.id] = { verts: [], edges: [], faces: [], [f]: all.filter(x => !cur.has(x)) };
      }
    });
  }
  function linkedUnderCursor(add) {
    const h = app.pick.component(app.mouse.x, app.mouse.y);
    if (!h) { app.flash('Hover the part to select'); return; }
    editSelect(next => {
      if (!add) clearEdit(next);
      const o = next.objects.find(x => x.id === h.id);
      const f = { vert: 'verts', edge: 'edges', face: 'faces' }[next.comp];
      const seed = h.kind === 'edge' ? h.key : h.index;
      const s = csel(next, o.id);
      s[f] = [...new Set([...s[f], ...linked(o.mesh, [seed], next.comp)])];
    });
  }
  function linkedFromSelection() {
    editSelect(next => {
      const f = { vert: 'verts', edge: 'edges', face: 'faces' }[next.comp];
      for (const o of editObjects(next)) { const s = csel(next, o.id); if (s[f].length) s[f] = linked(o.mesh, s[f], next.comp); }
    });
  }
  function growSel(shrink) {
    editSelect(next => {
      const f = { vert: 'verts', edge: 'edges', face: 'faces' }[next.comp];
      for (const o of editObjects(next)) { const s = csel(next, o.id); if (s[f].length) s[f] = grow(o.mesh, s, next.comp, shrink); }
    });
  }
  function loopFromSelection(ring) {
    editSelect(next => {
      for (const o of editObjects(next)) {
        const s = csel(next, o.id);
        if (next.comp === 'edge') { const seed = s.edges[s.edges.length - 1]; if (seed) s.edges = [...new Set([...s.edges, ...(ring ? edgeRingKeys(o.mesh, seed) : edgeLoop(o.mesh, seed))])]; }
        if (next.comp === 'face' && s.faces.length >= 1) {
          const fi = s.faces[s.faces.length - 1];
          const edge = o.mesh.f[fi] && nearestFaceEdge(o, fi, toWorld(o, faceCenter(o.mesh, o.mesh.f[fi])), toWorld);
          if (edge) s.faces = [...new Set([...s.faces, ...faceLoop(o.mesh, edge)])];
        }
      }
    });
  }

  function objectAction(id) {
    const act = OBJECT_ACTIONS[id], st = app.state;
    const why = st.level !== 'object' ? 'Works in Object mode (Tab)' : act.reason(st);
    if (why) { app.flash(why); return; }
    const before = clone(st);
    app.commit(before, act.run(st), act.name);
    toast(`<span class="k">${act.name}</span>`);
  }

  function separate() {
    const next = separateFaces(app.state);
    if (!next) { app.flash('Select faces to separate'); return; }
    app.commit(clone(app.state), next, 'Separate');
    toast('<span class="k">Separated</span> into a new object');
  }

  function dupFacesThenMove() {
    if (!tools.start('dupfaces')) return;
    if (app.mouse.inView) tf.begin('move', app.mouse.x, app.mouse.y);
  }

  function componentMenuRect() { return app.selectionScreenRect(); }

  function deleteMenu() {
    const st = app.state;
    const any = editObjects(st).some(o => { const s = csel(st, o.id); return s.verts.length || s.edges.length || s.faces.length; });
    if (!any) { app.flash('Nothing selected'); return; }
    const items = [
      { label: 'Vertices', icon: 'vertex', key: '1', act: 'vert' },
      { label: 'Edges', icon: 'edge', key: '2', act: 'edge' },
      { label: 'Faces', icon: 'face', key: '3', act: 'face' },
      '-',
      { label: 'Dissolve Edges', icon: 'dissolve', key: '4', act: 'dissolve', disabled: st.comp === 'vert' },
      { label: 'Dissolve Faces', icon: 'dissolve', key: '5', act: 'dissolveF', disabled: st.comp !== 'face' },
      { label: 'Dissolve Vertices', icon: 'dissolve', key: '6', act: 'dissolveV', disabled: st.comp !== 'vert' },
    ];
    // Put the current mode first so a single click confirms the obvious choice.
    const order = { vert: 0, edge: 1, face: 2 }[st.comp];
    const first = items.splice(order, 1)[0];
    items.unshift(first);
    let n = 0;
    for (const it of items) if (it !== '-') it.key = String(++n);
    openMenu({ x: app.mouse.x, y: app.mouse.y, title: 'Delete', items, avoid: componentMenuRect(), onPick: it => {
      const before = clone(app.state), next = clone(app.state);
      for (const o of editObjects(next)) {
        const s = csel(next, o.id);
        const sets = { verts: new Set(s.verts), edges: new Set(s.edges), faces: new Set(s.faces) };
        // Delete uses the selection as it would be in the chosen mode.
        const conv = convert(o.mesh, s, next.comp, ['dissolve', 'dissolveF', 'dissolveV'].includes(it.act) ? next.comp : it.act);
        const use = { verts: new Set(conv.verts), edges: new Set(conv.edges), faces: new Set(conv.faces) };
        void sets;
        const r = it.act === 'dissolve' ? dissolveEdges(o.mesh, [...convert(o.mesh, s, next.comp, 'edge').edges])
          : it.act === 'dissolveF' ? dissolveFaces(o.mesh, s.faces)
          : it.act === 'dissolveV' ? dissolveVerts(o.mesh, s.verts)
          : deleteComponents(o.mesh, use, it.act);
        o.mesh = r.mesh;
        next.csel[o.id] = { verts: [], edges: [], faces: [] };
      }
      next.objects = next.objects.filter(o => o.mesh.f.length);
      next.sel = next.sel.filter(id => next.objects.some(o => o.id === id));
      if (!next.sel.length) next.level = 'object';
      app.commit(before, next, it.act.startsWith('dissolve') ? 'Dissolve' : 'Delete');
    } });
  }

  function mergeMenu() {
    const why = tools.reason('merge');
    if (why) { app.flash(why); return; }
    openMenu({ x: app.mouse.x, y: app.mouse.y, title: 'Merge', avoid: componentMenuRect(), items: [
      { label: 'At Center', icon: 'merge', key: '1', mode: 'center' },
      { label: 'At Last Selected', icon: 'vertex', key: '2', mode: 'last' },
    ], onPick: it => {
      tools.start('merge');
      if (tools.t) { tools.t.p.mode = it.mode; tools.confirm(); }
    } });
  }

  // ---------------- mouse ----------------
  canvas.addEventListener('contextmenu', e => e.preventDefault());

  canvas.addEventListener('mousedown', e => {
    closeMenu();
    canvas.focus();
    const alt = e.altKey;
    // Navigation first.
    if (e.button === 1 || (e.button === 0 && alt && !tools.modal && app.state.level === 'object')) {
      e.preventDefault();
      drag = { kind: e.shiftKey ? 'pan' : 'orbit', x: e.clientX, y: e.clientY };
      return;
    }
    if (e.button === 2) {
      // RMB: cancel a modal op on a click, fly on a drag.
      drag = { kind: 'rmb', x: e.clientX, y: e.clientY, moved: false };
      return;
    }
    if (e.button !== 0) return;
    if (tf.active) { tf.confirm(); drag = { kind: 'swallow' }; return; }
    if (tools.t) { tools.pointer('down', e); drag = { kind: 'tool' }; return; }
    const handle = app.gizmo.hit(e.clientX, e.clientY);
    if (handle) {
      const kind = handle.kind === 'ring' ? 'rotate' : handle.kind === 'uniform' ? 'scale' : app.gizmo.mode === 'scale' ? 'scale' : 'move';
      if (e.shiftKey && app.state.level === 'object' && kind === 'move') duplicateThen(e, handle);
      else tf.begin(kind, e.clientX, e.clientY, handle.kind === 'free' ? null : handle);
      drag = { kind: 'gizmo' };
      return;
    }
    drag = { kind: 'click', x: e.clientX, y: e.clientY, shift: e.shiftKey, ctrl: e.ctrlKey, alt };
  });

  function duplicateThen(e, handle) {
    const st = app.state;
    const before = clone(st), next = clone(st);
    const ids = [];
    for (const o of st.objects.filter(o => st.sel.includes(o.id))) {
      const copy = newObject(next, o.name.replace(/_\d+$/, ''), clone(o.mesh), o.pos);
      copy.rot = [...o.rot]; copy.scl = [...o.scl]; ids.push(copy.id);
    }
    next.sel = ids;
    app.commit(before, next, 'Duplicate');
    tf.begin('move', e.clientX, e.clientY, handle);
  }

  window.addEventListener('mousemove', e => {
    app.mouse = { x: e.clientX, y: e.clientY, inView: inView(e) };
    if (drag?.kind === 'orbit') { app.rig.orbit(e.clientX - drag.x, e.clientY - drag.y); drag.x = e.clientX; drag.y = e.clientY; app.dirty.overlay = true; return; }
    if (drag?.kind === 'pan') { app.rig.pan(e.clientX - drag.x, e.clientY - drag.y, canvas.clientHeight); drag.x = e.clientX; drag.y = e.clientY; app.dirty.overlay = true; return; }
    if (drag?.kind === 'rmb') {
      if (Math.hypot(e.clientX - drag.x, e.clientY - drag.y) > 3) drag = { kind: 'look', x: e.clientX, y: e.clientY };
      else return;
    }
    if (drag?.kind === 'look') { app.rig.look(e.clientX - drag.x, e.clientY - drag.y); drag.x = e.clientX; drag.y = e.clientY; app.dirty.overlay = true; return; }
    if (tf.active) { if (app.mouse.inView || drag) tf.update(e.clientX, e.clientY, e.ctrlKey); return; }
    if (tools.t) { if (app.mouse.inView || drag?.kind === 'tool') tools.pointer('move', e); return; }
    if (drag?.kind === 'click' && Math.hypot(e.clientX - drag.x, e.clientY - drag.y) > 4) drag.kind = 'box';
    if (drag?.kind === 'box') { showBox(drag, e); return; }
    if (!app.mouse.inView) { if (app.hover) { app.hover = null; app.hoverExtra = null; } return; }
    hover(e);
  });

  window.addEventListener('mouseup', e => {
    const d = drag;
    drag = null;
    if (!d) return;
    if (d.kind === 'rmb') { if (tf.active) tf.cancel(); else if (tools.t) tools.cancel(); return; }
    if (d.kind === 'look') { app.rig.keys.clear(); return; }
    if (d.kind === 'tool') { tools.pointer('up', e); return; }
    if (d.kind === 'gizmo') { if (tf.active) tf.confirm(); return; }
    if (d.kind === 'box') { document.querySelector('#marquee').classList.add('hidden'); boxSelect(d, e); return; }
    if (d.kind === 'click') click(d, e);
  });

  canvas.addEventListener('wheel', e => {
    e.preventDefault();
    if (drag?.kind === 'look') { app.rig.speed = Math.max(0.5, Math.min(60, app.rig.speed * (e.deltaY < 0 ? 1.2 : 1 / 1.2))); toast(`Fly speed <span class="k">${app.rig.speed.toFixed(1)}</span>`); return; }
    if (tools.t && tools.wheel(e.deltaY)) return;
    app.rig.dolly(e.deltaY > 0 ? 1 : -1);
    app.dirty.overlay = true;
  }, { passive: false });

  function showBox(d, e) {
    const el = document.querySelector('#marquee'), r = canvas.getBoundingClientRect();
    el.classList.remove('hidden');
    Object.assign(el.style, { left: `${Math.min(d.x, e.clientX) - r.left}px`, top: `${Math.min(d.y, e.clientY) - r.top}px`,
      width: `${Math.abs(e.clientX - d.x)}px`, height: `${Math.abs(e.clientY - d.y)}px` });
  }

  function boxSelect(d, e) {
    const st = app.state;
    const found = app.pick.box(d.x, d.y, e.clientX, e.clientY);
    const before = clone(st);
    let next;
    if (st.level === 'object') {
      next = clone(st);
      next.sel = d.ctrl ? next.sel.filter(id => !found.includes(id)) : d.shift ? [...new Set([...next.sel, ...found])] : found;
    } else next = selectHits(st, found, d.ctrl ? 'sub' : d.shift ? 'add' : 'set');
    app.commitSelection(before, next);
  }

  function click(d, e) {
    const st = app.state;
    const before = clone(st);
    if (st.level === 'object') {
      const id = app.pick.object(e.clientX, e.clientY);
      const next = clone(st);
      if (!id) { if (!next.sel.length) return; next.sel = []; }
      else if (d.shift) next.sel = next.sel.includes(id) && next.sel[next.sel.length - 1] === id ? next.sel.filter(x => x !== id) : [...next.sel.filter(x => x !== id), id];
      else next.sel = [id];
      app.commitSelection(before, next);
      return;
    }
    // Edit level.
    const h = app.pick.component(e.clientX, e.clientY);
    if (!h) {
      const other = app.pick.object(e.clientX, e.clientY);
      if (other && !st.sel.includes(other) && d.shift) {
        // Shift+click another object adds it to the edit set (multi-object editing, D11).
        const next = clone(st); next.sel = [...next.sel, other]; app.commitSelection(before, next); return;
      }
      if (!d.shift) app.commitSelection(before, (() => { const n = clone(st); clearEdit(n); return n; })());
      return;
    }
    if (d.alt) {
      const o = st.objects.find(x => x.id === h.id);
      let hits;
      if (h.kind === 'edge') hits = (d.ctrl ? edgeRingKeys(o.mesh, h.key) : edgeLoop(o.mesh, h.key)).map(key => ({ kind: 'edge', id: o.id, key }));
      else if (h.kind === 'face') {
        const hitPt = app.pick.face(e.clientX, e.clientY)?.point;
        const edge = nearestFaceEdge(o, h.index, hitPt, toWorld);
        hits = faceLoop(o.mesh, edge).map(index => ({ kind: 'face', id: o.id, index }));
        if (!hits.length) hits = [h];
      } else hits = [h];
      app.commitSelection(before, selectHits(st, hits, d.shift ? 'add' : 'set'));
      return;
    }
    app.commitSelection(before, selectHits(st, [h], d.shift ? 'toggle' : 'set'));
  }

  function hover(e) {
    const st = app.state;
    const handle = app.gizmo.hit(e.clientX, e.clientY);
    app.gizmo.setHot(handle);
    canvas.style.cursor = handle ? 'grab' : '';
    if (handle) { app.hover = null; app.hoverExtra = null; return; }
    if (st.level === 'object') {
      const id = app.pick.object(e.clientX, e.clientY);
      app.hover = id && !st.sel.includes(id) ? { kind: 'object', id } : null;
      app.hoverExtra = null;
      return;
    }
    const h = app.pick.component(e.clientX, e.clientY);
    app.hover = h;
    app.hoverExtra = null;
    // Loop preview while Alt is held (X3): show exactly what the click will select.
    if (h && e.altKey) {
      const o = st.objects.find(x => x.id === h.id);
      if (h.kind === 'edge') {
        const keys = e.ctrlKey ? edgeRingKeys(o.mesh, h.key) : edgeLoop(o.mesh, h.key);
        app.hoverExtra = { edges: keys };
        app.hint = `${e.ctrlKey ? 'Ring' : 'Loop'} · ${keys.length} edge${keys.length > 1 ? 's' : ''}`;
      }
      if (h.kind === 'face') {
        const pt = app.pick.face(e.clientX, e.clientY)?.point;
        const edge = pt && nearestFaceEdge(o, h.index, pt, toWorld);
        const faces = edge ? faceLoop(o.mesh, edge) : [];
        app.hoverExtra = { faces };
        app.hint = `Face loop · ${faces.length} faces`;
      }
      app.dirty.ui = true;
    } else if (app.hint) { app.hint = null; app.dirty.ui = true; }
  }

  // Alt pressed/released while hovering refreshes the loop preview.
  window.addEventListener('keydown', e => { if ((e.key === 'Alt') && app.mouse.inView && !tools.modal) { e.preventDefault(); hover({ clientX: app.mouse.x, clientY: app.mouse.y, altKey: true, ctrlKey: e.ctrlKey }); } });
  window.addEventListener('keyup', e => { if (e.key === 'Alt' && app.mouse.inView && !tools.modal) { app.hoverExtra = null; app.hint = null; app.dirty.ui = true; } });

  // ---------------- UI clicks ----------------
  document.addEventListener('click', e => {
    const act = e.target.closest('[data-act]')?.dataset.act;
    if (act) {
      if (e.target.closest('.tool.off')) { app.flash(app.actionReason(act)); return; }
      if (OBJECT_ACTIONS[act]) return objectAction(act);
      if (act === 'duplicate') return duplicate();
      if (act === 'separate') return separate();
      if (act === 'dupfaces') return dupFacesThenMove();
      if (tools.def(act) && act !== 'merge') {
        if (tools.t?.id === act) tools.confirm(); else tools.start(act);
        return;
      }
      if (act === 'merge') return mergeMenu();
      if (act === 'delete' || act === 'dissolve') return deleteMenu();
      if (act === 'all') return selectAll();
      if (act === 'loop' || act === 'ring') return loopFromSelection(act === 'ring');
      if (act === 'linked') return linkedFromSelection();
      if (act === 'grow' || act === 'shrink') return growSel(act === 'shrink');
    }
    const lvl = e.target.closest('[data-level]')?.dataset.level;
    if (lvl && lvl !== app.state.level) return toggleLevel();
    const comp = e.target.closest('[data-comp]')?.dataset.comp;
    if (comp && app.state.level === 'edit') return setComp(comp);
    const tool = e.target.closest('[data-tool]')?.dataset.tool;
    if (tool) { tools.tool = tool; app.changed(); return; }
    if (e.target.closest('#frame-btn')) return frame();
    if (e.target.closest('#focus-btn')) return isolate();
    if (e.target.closest('#snap-btn')) { app.state.view.snap = !app.state.view.snap; app.changed(); return; }
    if (e.target.closest('#grid-btn')) return gridMenu(e.target.closest('#grid-btn'));
    if (e.target.closest('#space-btn')) { app.state.view.space = app.state.view.space === 'world' ? 'local' : 'world'; app.changed(); return; }
    if (e.target.closest('#xray-btn')) { app.state.view.xray = !app.state.view.xray; app.changed(); return; }
    if (e.target.closest('#player-btn')) { app.state.view.player = !app.state.view.player; app.changed(); return; }
    if (e.target.closest('#wire-btn')) { app.state.view.wire = !app.state.view.wire; app.changed(); return; }
    if (e.target.closest('#tris-btn')) { app.state.view.tris = !app.state.view.tris; app.changed(); return; }
    if (e.target.closest('#help-btn')) { helpOpen = !helpOpen; renderHelp(helpOpen); return; }
    const axis = e.target.closest('[data-axis]')?.dataset.axis;
    if (axis) { app.rig.viewAlong(axis); app.dirty.overlay = true; return; }
    const vis = e.target.closest('[data-vis]')?.dataset.vis;
    if (vis) {
      const before = clone(app.state), next = clone(app.state);
      const o = next.objects.find(x => x.id === vis); o.hidden = !o.hidden;
      if (o.hidden) next.sel = next.sel.filter(id => id !== vis);
      app.commit(before, next, o.hidden ? 'Hide' : 'Show'); return;
    }
    const row = e.target.closest('[data-obj]')?.dataset.obj;
    if (row && !tools.modal) {
      const before = clone(app.state), next = clone(app.state);
      next.sel = e.shiftKey ? (next.sel.includes(row) ? next.sel.filter(x => x !== row) : [...next.sel, row]) : [row];
      app.commitSelection(before, next);
      return;
    }
    const opt = e.target.closest('[data-opt]')?.dataset.opt;
    if (opt) { const [k, v] = opt.split(':'); tools.redoLast(k, v); return; }
    const menu = e.target.closest('[data-menu]');
    if (menu) return mainMenu(menu);
  });

  document.querySelector('#outliner').addEventListener('dblclick', e => {
    const row = e.target.closest('[data-obj]');
    if (row) { app.state.sel = [row.dataset.obj]; frame(); app.changed(); }
  });
  document.querySelector('#outliner-filter').addEventListener('input', e => { app.filter = e.target.value; app.dirty.ui = true; });

  function gridMenu(anchor) {
    const r = anchor.getBoundingClientRect();
    const sizes = [0.01, 0.02, 0.04, 0.08, 0.16, 0.32, 0.64, 1, 2];
    openMenu({ x: r.left, y: r.bottom + 4, align: 'below', title: 'Grid', items: sizes.map(s => ({
      label: s < 1 ? `${Math.round(s * 100)} cm` : `${s} m`, icon: Math.abs(s - app.state.view.grid) < 1e-9 ? 'check' : null, size: s })),
      onPick: it => { app.state.view.grid = it.size; app.r.grid.material.uniforms.uMinor.value = it.size; app.changed(); } });
  }

  function mainMenu(btn) {
    const r = btn.getBoundingClientRect();
    const st = app.state;
    const items = {
      file: [{ label: 'New Scene', icon: 'plus', do: () => { const b = clone(st); const n = clone(st); n.objects = []; n.sel = []; n.level = 'object'; n.csel = {}; app.commit(b, n, 'New Scene'); } },
        { label: 'Load Example Level', icon: 'scene', do: () => app.loadExample() }],
      edit: [{ label: 'Undo', icon: 'undo', key: 'Ctrl+Z', do: () => app.undo() }, { label: 'Redo', icon: 'redo', key: 'Ctrl+Y', do: () => app.redo() }, '-',
        { label: 'Duplicate', icon: 'copy', key: 'Ctrl+D', do: duplicate }],
      create: [{ label: 'Block', icon: 'block', key: 'B', do: () => tools.start('block') }, { label: 'Cylinder', icon: 'cylinder', do: () => tools.start('cylinder') }],
      select: [{ label: 'All', icon: 'select', key: 'A', do: () => {
        if (st.level === 'edit') return selectAll();
        const before = clone(st), next = clone(st); next.sel = next.objects.filter(o => !o.hidden).map(o => o.id); app.commitSelection(before, next);
      } },
        { label: 'Linked', icon: 'linked', key: 'Ctrl+L', do: linkedFromSelection }, { label: 'Grow', icon: 'grow', key: 'Ctrl +', do: () => growSel(false) }],
      mesh: [{ label: 'Extrude', icon: 'extrude', key: 'E', do: () => tools.start('extrude') }, { label: 'Inset', icon: 'inset', key: 'I', do: () => tools.start('inset') },
        { label: 'Bevel', icon: 'bevel', key: 'Ctrl+B', do: () => tools.start('bevel') }, { label: 'Loop Cut', icon: 'loopcut', key: 'Ctrl+R', do: () => tools.start('loopcut') }],
      view: [{ label: 'Frame Selection', icon: 'frame', key: 'F', do: frame }, { label: 'Frame All', icon: 'view', key: 'Home', do: frameAll },
        { label: 'Isolate', icon: 'focus', key: '/', do: isolate }, { label: 'X-Ray', icon: 'xray', key: 'Alt+Z', do: () => { st.view.xray = !st.view.xray; app.changed(); } }],
      help: [{ label: 'Keyboard Shortcuts', icon: 'keyboard', key: '?', do: () => { helpOpen = true; renderHelp(true); } }],
    }[btn.dataset.menu];
    btn.classList.add('open');
    openMenu({ x: r.left, y: r.bottom + 2, align: 'below', items, onPick: it => it.do?.() });
    const clear = () => { btn.classList.remove('open'); window.removeEventListener('mousedown', clear, true); };
    setTimeout(() => window.addEventListener('mousedown', clear, true));
  }

  // ---------------- material drag & drop ----------------
  let matDrag = null;
  document.querySelector('#materials').addEventListener('mousedown', e => {
    const m = e.target.closest('[data-mat]');
    if (!m || e.button !== 0) return;
    e.preventDefault();
    const ghost = document.createElement('canvas');
    ghost.className = 'drag-ghost'; ghost.width = ghost.height = 80;
    ghost.getContext('2d').drawImage(m.querySelector('canvas'), 0, 0, 80, 80);
    document.body.appendChild(ghost);
    matDrag = { name: m.dataset.mat, ghost, el: m };
    m.classList.add('dragging');
  });
  window.addEventListener('mousemove', e => {
    if (!matDrag) return;
    Object.assign(matDrag.ghost.style, { left: `${e.clientX}px`, top: `${e.clientY}px` });
    const hit = inView(e) ? app.pick.face(e.clientX, e.clientY) : null;
    app.hover = hit ? { kind: 'face', id: hit.id, index: hit.fi } : null;
  });
  window.addEventListener('mouseup', e => {
    if (!matDrag) return;
    const { name, ghost, el } = matDrag;
    matDrag = null; ghost.remove(); el.classList.remove('dragging');
    app.hover = null;
    if (!inView(e)) return;
    const hit = app.pick.face(e.clientX, e.clientY);
    if (!hit) return;
    const st = app.state, before = clone(st), next = clone(st);
    const o = next.objects.find(x => x.id === hit.id);
    const s = st.level === 'edit' && st.comp === 'face' ? csel(st, hit.id) : null;
    const targets = s && s.faces.includes(hit.fi) ? s.faces : [hit.fi];
    for (const fi of targets) o.mesh.f[fi].m = name;
    app.commit(before, next, 'Material');
    toast(`<span class="k">${name}</span> → ${targets.length} face${targets.length > 1 ? 's' : ''}`);
  });

  // ---------------- inspector fields ----------------
  const inspector = document.querySelector('#inspector');
  inspector.addEventListener('change', e => {
    const f = e.target.dataset.field;
    if (!f) return;
    const [key, i] = f.split(':');
    const v = Number(e.target.value);
    if (!Number.isFinite(v)) { app.dirty.ui = true; return; }
    const before = clone(app.state), next = clone(app.state);
    const o = next.objects.find(x => x.id === next.sel[next.sel.length - 1]);
    if (!o) return;
    o[key][Number(i)] = key === 'scl' && Math.abs(v) < 0.001 ? 0.001 : v;
    app.commit(before, next, 'Transform');
  });
  inspector.addEventListener('keydown', e => {
    if (e.target.dataset.field && (e.code === 'Enter' || e.code === 'NumpadEnter')) { e.target.blur(); canvas.focus(); }
    if (e.target.dataset.field && e.code === 'Escape') { app.dirty.ui = true; e.target.blur(); canvas.focus(); }
  });
  // Scrub: drag on the axis letter (or the field before focusing) to change the value.
  let scrub = null;
  inspector.addEventListener('mousedown', e => {
    const ax = e.target.closest('[data-scrub]');
    if (!ax) return;
    e.preventDefault();
    const [key, i] = ax.dataset.scrub.split(':');
    const o = app.state.objects.find(x => x.id === app.state.sel[app.state.sel.length - 1]);
    if (!o) return;
    scrub = { key, i: Number(i), x: e.clientX, start: o[key][Number(i)], step: Number(ax.dataset.step), before: clone(app.state) };
    document.body.style.cursor = 'ew-resize';
  });
  window.addEventListener('mousemove', e => {
    if (!scrub) return;
    const next = clone(scrub.before);
    const o = next.objects.find(x => x.id === next.sel[next.sel.length - 1]);
    let v = scrub.start + (e.clientX - scrub.x) * scrub.step * (e.shiftKey ? 0.1 : 1);
    if (next.view.snap !== e.ctrlKey && scrub.key === 'pos') v = Math.round(v / next.view.grid) * next.view.grid;
    if (next.view.snap !== e.ctrlKey && scrub.key === 'rot') v = Math.round(v / 5) * 5;
    o[scrub.key][scrub.i] = scrub.key === 'scl' ? Math.max(0.001, v) : v;
    app.state = next; app.changed();
  });
  window.addEventListener('mouseup', () => {
    if (!scrub) return;
    const s = scrub; scrub = null; document.body.style.cursor = '';
    app.commit(s.before, app.state, 'Transform');
  });

  // Op panel: edit a finished op's parameters, re-runs against the same "before" (amends history).
  const panel = document.querySelector('#op-panel');
  panel.addEventListener('change', e => {
    const k = e.target.dataset.op;
    if (!k) return;
    const v = Number(e.target.value);
    if (Number.isFinite(v)) tools.redoLast(k, e.target.dataset.int ? Math.round(v) : v);
    app.dirty.ui = true;
  });
  panel.addEventListener('keydown', e => { if (e.code === 'Enter') { e.target.blur(); canvas.focus(); } e.stopPropagation(); });
  panel.addEventListener('wheel', e => {
    const input = e.target.closest('[data-op]');
    if (!input || tools.t) return;
    e.preventDefault();
    const step = Number(input.dataset.step) * (e.deltaY < 0 ? 1 : -1);
    const v = Number(input.value) + step;
    tools.redoLast(input.dataset.op, input.dataset.int ? Math.round(v) : v);
    app.dirty.ui = true;
  }, { passive: false });

  void worldVerts; void edgeVerts; void fromVerts; void faceCenter;
}
