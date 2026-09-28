// Input routing only. Keys are matched by event.code (physical key), so shortcuts work with any IME / layout.
// Order: open menu > modal transform > active tool > global keys > level keys. Actions live in commands/.
import { clone, edgeVerts, allEdges, faceCenter } from './geo/mesh.js';
import { csel, newObject, toWorld } from './doc.js';
import { clearEdit, edgeLoop, edgeRingKeys, faceLoop, nearestFaceEdge, selectHits } from './tools/select.js';
import { closeMenu, menuOpen, openMenu, renderHelp, sliderVal, toast } from './ui/chrome.js';
import { runCommand } from './commands/registry.js';
import { openContextMenu } from './commands/menus.js';
import * as A from './commands/actions.js';
import { installHeader } from './ui/header.js';
import { installFiles } from './ui/files.js';

// Key -> command, per level. Modifiers spelled out; checked in order.
const KEYS = {
  global: [
    ['Ctrl+KeyZ', () => 'undo'], ['Ctrl+KeyY', () => 'redo'], ['Ctrl+Shift+KeyZ', () => 'redo'],
    ['Tab', 'toggleLevel'], ['KeyF', 'frame'], ['Home', 'frameAll'], ['Slash', 'isolate'], ['NumpadDivide', 'isolate'],
    ['KeyA', 'all'], ['Alt+KeyA', 'none'], ['Ctrl+KeyI', 'invert'], ['Shift+KeyS', 'sculpt'], ['KeyC', 'clip'],
  ],
  object: [
    ['KeyB', 'block'], ['KeyH', 'hollow'], ['KeyO', 'opening'], ['Ctrl+KeyD', 'duplicate'], ['Ctrl+KeyJ', 'join'],
    ['Ctrl+Shift+KeyJ', 'split'], ['Ctrl+KeyM', 'mirror'], ['Ctrl+KeyA', 'apply'], ['End', 'drop'], ['Shift+KeyH', 'hide'],
    ['Alt+KeyH', 'unhide'], ['KeyX', 'delete'], ['Delete', 'delete'], ['Shift+KeyU', 'hotspotObject'],
  ],
  edit: [
    ['KeyE', 'extrude'], ['KeyI', 'inset'], ['Ctrl+KeyB', 'bevel'], ['Ctrl+KeyR', 'loopcut'], ['KeyK', 'knife'],
    ['KeyM', 'merge'], ['KeyJ', 'connect'], ['Shift+KeyF', 'fill'], ['Ctrl+KeyT', 'triangulate'], ['Shift+KeyD', 'dupfaces'],
    ['KeyP', 'separate'], ['KeyX', 'delete'], ['Delete', 'delete'], ['KeyU', 'uvEdit'], ['Shift+KeyU', 'hotspot'],
  ],
};

function chord(e) {
  return `${e.ctrlKey || e.metaKey ? 'Ctrl+' : ''}${e.shiftKey ? 'Shift+' : ''}${e.altKey ? 'Alt+' : ''}${e.code}`;
}

export function installInput(app) {
  const canvas = app.r.canvas;
  let drag = null;
  let helpOpen = false;
  const tools = app.tools, tf = tools.transform;
  const inView = e => { const r = canvas.getBoundingClientRect(); return e.clientX >= r.left && e.clientX <= r.right && e.clientY >= r.top && e.clientY <= r.bottom; };
  const typing = e => e.target.matches?.('input, textarea') && !e.target.readOnly && e.target.type !== 'range';

  installHeader(app);
  installFiles(app);

  // ---------------- keyboard ----------------
  window.addEventListener('keydown', e => {
    const flyKeys = ['KeyW', 'KeyA', 'KeyS', 'KeyD', 'KeyQ', 'KeyE', 'ShiftLeft', 'ShiftRight'];
    if (e.repeat && !(drag?.kind === 'look' && flyKeys.includes(e.code))) { if (!typing(e)) e.preventDefault(); return; }
    if (typing(e) || menuOpen()) return;
    const code = e.code, c = chord(e);
    if (drag?.kind === 'look') { app.rig.keys.add(code); e.preventDefault(); if (code === 'Escape') { tf.cancel(); tools.cancel(); } return; }
    if (tf.active) { e.preventDefault(); tf.key(e); return; }
    if (tools.t) { e.preventDefault(); tools.key(e); return; }
    if (helpOpen && (code === 'Escape' || c === 'Shift+Slash')) { helpOpen = false; renderHelp(false); e.preventDefault(); return; }
    if (c === 'Shift+Slash') { e.preventDefault(); helpOpen = !helpOpen; renderHelp(helpOpen); return; }
    if (code === 'Escape') { e.preventDefault(); if (app.pivotEdit) app.togglePivotEdit(false); else if (app.state.view.isolate) A.isolate(app); return; }
    // View toggles and header settings.
    const v = app.state.view;
    if (c === 'Alt+KeyZ') { e.preventDefault(); v.xray = !v.xray; app.changed(); toast(`X-Ray <span class="k">${v.xray ? 'on' : 'off'}</span>`); return; }
    if (c === 'KeyZ') { e.preventDefault(); app.cycleShading(); return; }
    if (c === 'Ctrl+Shift+KeyT') { e.preventDefault(); v.tris = !v.tris; app.changed(); return; }
    if (c === 'KeyO' && app.state.level === 'edit') { e.preventDefault(); v.soft = !v.soft; app.changed(); toast(`Soft selection <span class="k">${v.soft ? 'on' : 'off'}</span>`); return; }
    if (c === 'KeyP' && app.state.level === 'object') { e.preventDefault(); v.player = !v.player; app.changed(); return; }
    if (c === 'KeyD' && app.state.level === 'object') { e.preventDefault(); runCommand(app, 'pivotEdit'); return; }
    // Gizmo tools (Q W E T) and free transforms (G R S), both levels. In Edit mode E is Extrude.
    const rail = { KeyQ: 'select', KeyW: 'move', KeyE: 'rotate', KeyT: 'scale' }[code];
    if (rail && c === code && !(app.state.level === 'edit' && code === 'KeyE')) { e.preventDefault(); tools.tool = rail; app.changed(); return; }
    const free = { KeyG: 'move', KeyR: 'rotate', KeyS: 'scale' }[code];
    if (free && c === code) {
      e.preventDefault();
      if (app.mouse.inView) tf.begin(free, app.mouse.x, app.mouse.y);
      else { const ctr = app.selectionScreenCenter(); if (ctr) tf.begin(free, ctr.x + 80, ctr.y); }
      return;
    }
    if (app.state.level === 'edit') {
      const comp = { Digit1: 'vert', Digit2: 'edge', Digit3: 'face', Numpad1: 'vert', Numpad2: 'edge', Numpad3: 'face' }[code];
      if (comp && c === code) { e.preventDefault(); A.setComp(app, comp); return; }
      if (c === 'KeyL' || c === 'Shift+KeyL') { e.preventDefault(); A.linkedUnderCursor(app, e.shiftKey); return; }
      if (c === 'Ctrl+KeyL') { e.preventDefault(); A.linkedFromSelection(app); return; }
      if (c === 'Ctrl+Equal' || c === 'Ctrl+NumpadAdd') { e.preventDefault(); A.growSel(app); return; }
      if (c === 'Ctrl+Minus' || c === 'Ctrl+NumpadSubtract') { e.preventDefault(); A.growSel(app, true); return; }
    }
    for (const table of [KEYS[app.state.level], KEYS.global]) {
      const hit = table.find(([k]) => k === c);
      if (!hit) continue;
      e.preventDefault();
      const id = typeof hit[1] === 'function' ? hit[1]() : hit[1];
      if (id === 'undo') app.undo(); else if (id === 'redo') app.redo(); else runCommand(app, id, { x: app.mouse.x, y: app.mouse.y });
      return;
    }
  });
  window.addEventListener('keyup', e => app.rig.keys.delete(e.code));
  window.addEventListener('blur', () => { app.rig.keys.clear(); drag = null; });

  // ---------------- mouse ----------------
  canvas.addEventListener('contextmenu', e => e.preventDefault());

  canvas.addEventListener('mousedown', e => {
    closeMenu();
    canvas.focus();
    if (e.button === 1 || (e.button === 0 && e.altKey && !tools.modal && app.state.level === 'object')) {
      e.preventDefault();
      drag = { kind: e.shiftKey ? 'pan' : 'orbit', x: e.clientX, y: e.clientY };
      return;
    }
    // RMB: a click opens the context menu (or cancels a running tool); a drag flies (Unreal-style).
    if (e.button === 2) { drag = { kind: 'rmb', x: e.clientX, y: e.clientY }; return; }
    if (e.button !== 0) return;
    if (tf.active) { tf.confirm(); drag = { kind: 'swallow' }; return; }
    if (tools.t) { tools.pointer('down', e); drag = { kind: 'tool' }; return; }
    const handle = app.gizmo.hit(e.clientX, e.clientY);
    if (handle) {
      const kind = handle.kind === 'ring' ? 'rotate' : handle.kind === 'uniform' ? 'scale' : app.gizmo.mode === 'scale' ? 'scale' : 'move';
      if (e.shiftKey && app.state.level === 'object' && kind === 'move' && !app.pivotEdit) { duplicateOnDrag(e, handle); }
      else tf.begin(kind, e.clientX, e.clientY, handle.kind === 'free' ? null : handle);
      drag = { kind: 'gizmo' };
      return;
    }
    drag = { kind: 'click', x: e.clientX, y: e.clientY, shift: e.shiftKey, ctrl: e.ctrlKey, alt: e.altKey };
  });

  function duplicateOnDrag(e, handle) {
    const st = app.state, before = clone(st), next = clone(st), ids = [];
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
      if (Math.hypot(e.clientX - drag.x, e.clientY - drag.y) > 4) drag = { kind: 'look', x: e.clientX, y: e.clientY };
      else return;
    }
    if (drag?.kind === 'look') { app.rig.look(e.clientX - drag.x, e.clientY - drag.y); drag.x = e.clientX; drag.y = e.clientY; app.dirty.overlay = true; return; }
    if (tf.active) { if (app.mouse.inView || drag) tf.update(e.clientX, e.clientY, e.ctrlKey); return; }
    if (tools.t) { if (app.mouse.inView || drag?.kind === 'tool') { tools.pointer('move', e); app.dirty.overlay = true; } return; }
    if (drag?.kind === 'click' && Math.hypot(e.clientX - drag.x, e.clientY - drag.y) > 4) drag.kind = 'box';
    if (drag?.kind === 'box') { showBox(drag, e); return; }
    if (!app.mouse.inView) { if (app.hover) { app.hover = null; app.hoverExtra = null; } return; }
    hover(e);
  });

  window.addEventListener('mouseup', e => {
    const d = drag;
    drag = null;
    if (!d) return;
    if (d.kind === 'rmb') {
      if (tf.active) tf.cancel();
      else if (tools.t?.d.menu && inView(e)) {
        // Sticky tools (sculpt) keep running: right-click opens their settings instead of cancelling.
        const { title, items } = tools.t.d.menu(tools.t);
        openMenu({ x: e.clientX, y: e.clientY, title, items, align: 'context', onPick: it => it.run?.() });
      } else if (tools.t) tools.cancel();
      else if (inView(e)) { maybeSelectUnder(e); openContextMenu(app, e.clientX, e.clientY); }
      return;
    }
    if (d.kind === 'look') { app.rig.keys.clear(); return; }
    if (d.kind === 'tool') { tools.pointer('up', e); return; }
    if (d.kind === 'gizmo') { if (tf.active) tf.confirm(); return; }
    if (d.kind === 'box') { document.querySelector('#marquee').classList.add('hidden'); boxSelect(d, e); return; }
    if (d.kind === 'click') click(d, e);
  });

  // Right-clicking an unselected object selects it first (like every editor), so the menu is about what you clicked.
  function maybeSelectUnder(e) {
    const st = app.state;
    if (st.level !== 'object') return;
    const id = app.pick.object(e.clientX, e.clientY);
    if (id && !st.sel.includes(id)) { const b = clone(st), n = clone(st); n.sel = [id]; app.commitSelection(b, n); }
  }

  canvas.addEventListener('wheel', e => {
    e.preventDefault();
    if (drag?.kind === 'look') { app.rig.speed = Math.max(0.5, Math.min(60, app.rig.speed * (e.deltaY < 0 ? 1.2 : 1 / 1.2))); toast(`Fly speed <span class="k">${app.rig.speed.toFixed(1)}</span>`); return; }
    if (tf.active && tf.wheel(e.deltaY)) { app.dirty.ui = true; return; }
    if (tools.t && tools.wheel(e.deltaY || e.deltaX, e)) return; // Shift+wheel arrives as deltaX in Chrome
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
    const st = app.state, found = app.pick.box(d.x, d.y, e.clientX, e.clientY), before = clone(st);
    let next;
    if (st.level === 'object') {
      next = clone(st);
      next.sel = d.ctrl ? next.sel.filter(id => !found.includes(id)) : d.shift ? [...new Set([...next.sel, ...found])] : found;
    } else next = selectHits(st, found, d.ctrl ? 'sub' : d.shift ? 'add' : 'set');
    app.commitSelection(before, next);
  }

  function click(d, e) {
    const st = app.state, before = clone(st);
    if (st.level === 'object') {
      const id = app.pick.object(e.clientX, e.clientY), next = clone(st);
      if (!id) { if (!next.sel.length) return; next.sel = []; }
      else if (d.shift) next.sel = next.sel.includes(id) && next.sel[next.sel.length - 1] === id ? next.sel.filter(x => x !== id) : [...next.sel.filter(x => x !== id), id];
      else next.sel = [id];
      app.commitSelection(before, next);
      return;
    }
    const h = app.pick.component(e.clientX, e.clientY);
    if (!h) {
      const other = app.pick.object(e.clientX, e.clientY);
      if (other && !st.sel.includes(other) && d.shift) { const next = clone(st); next.sel = [...next.sel, other]; app.commitSelection(before, next); return; }
      if (!d.shift) { const n = clone(st); clearEdit(n); app.commitSelection(before, n); }
      return;
    }
    if (d.alt) {
      const o = st.objects.find(x => x.id === h.id);
      let hits;
      if (h.kind === 'edge') hits = (d.ctrl ? edgeRingKeys(o.mesh, h.key) : edgeLoop(o.mesh, h.key)).map(key => ({ kind: 'edge', id: o.id, key }));
      else if (h.kind === 'face') {
        const edge = nearestFaceEdge(o, h.index, app.pick.face(e.clientX, e.clientY)?.point, toWorld);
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

  window.addEventListener('keydown', e => { if (e.key === 'Alt' && app.mouse.inView && !tools.modal) { e.preventDefault(); hover({ clientX: app.mouse.x, clientY: app.mouse.y, altKey: true, ctrlKey: e.ctrlKey }); } });
  window.addEventListener('keyup', e => { if (e.key === 'Alt' && app.mouse.inView && !tools.modal) { app.hoverExtra = null; app.hint = null; app.dirty.ui = true; } });

  // ---------------- UI clicks ----------------
  document.addEventListener('click', e => {
    const act = e.target.closest('[data-act]')?.dataset.act;
    if (act) {
      const r = e.target.closest('[data-act]').getBoundingClientRect();
      runCommand(app, act, { x: r.right + 4, y: r.top });
      return;
    }
    const lvl = e.target.closest('[data-level]')?.dataset.level;
    if (lvl && lvl !== app.state.level) return A.toggleLevel(app);
    const comp = e.target.closest('[data-comp]')?.dataset.comp;
    if (comp && app.state.level === 'edit') return A.setComp(app, comp);
    const tool = e.target.closest('[data-tool]')?.dataset.tool;
    if (tool) { tools.tool = tool; app.changed(); return; }
    if (e.target.closest('#frame-btn')) return A.frame(app);
    if (e.target.closest('#focus-btn')) return A.isolate(app);
    if (e.target.closest('[data-pivot-edit]')) return runCommand(app, 'pivotEdit');
    if (e.target.closest('#help-btn')) { helpOpen = !helpOpen; renderHelp(helpOpen); return; }
    const axis = e.target.closest('[data-axis]')?.dataset.axis;
    if (axis) { app.rig.viewAlong(axis); app.dirty.overlay = true; return; }
    const vis = e.target.closest('[data-vis]')?.dataset.vis;
    if (vis) {
      const before = clone(app.state), next = clone(app.state), o = next.objects.find(x => x.id === vis);
      o.hidden = !o.hidden;
      if (o.hidden) next.sel = next.sel.filter(id => id !== vis);
      app.commit(before, next, o.hidden ? 'Hide' : 'Show');
      return;
    }
    const row = e.target.closest('[data-obj]')?.dataset.obj;
    if (row && !tools.modal) {
      const before = clone(app.state), next = clone(app.state);
      next.sel = e.shiftKey ? (next.sel.includes(row) ? next.sel.filter(x => x !== row) : [...next.sel, row]) : [row];
      app.commitSelection(before, next);
      return;
    }
    const opt = e.target.closest('[data-opt]')?.dataset.opt;
    if (opt) {
      const [k, val] = opt.split(':');
      if (tools.t) { tools.t.p[k] = val; tools.preview(); app.dirty.ui = true; } else tools.redoLast(k, val);
      return;
    }
    const popt = e.target.closest('[data-popt]')?.dataset.popt;
    if (popt && tools.t) { const [k, val] = popt.split(':'); tools.t.p[k] = val; tools.preview(); return; }
  });

  document.querySelector('#outliner').addEventListener('dblclick', e => {
    const row = e.target.closest('[data-obj]');
    if (row) { app.state.sel = [row.dataset.obj]; A.frame(app); app.changed(); }
  });
  document.querySelector('#outliner').addEventListener('contextmenu', e => {
    const row = e.target.closest('[data-obj]');
    e.preventDefault();
    if (row && !app.state.sel.includes(row.dataset.obj)) { const b = clone(app.state), n = clone(app.state); n.sel = [row.dataset.obj]; app.commitSelection(b, n); }
    openContextMenu(app, e.clientX, e.clientY);
  });
  document.querySelector('#outliner-filter').addEventListener('input', e => { app.filter = e.target.value; app.dirty.ui = true; });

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
    const st = app.state, before = clone(st), next = clone(st), o = next.objects.find(x => x.id === hit.id);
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
    if (key === 'pivot') { const p = [...o.pos]; p[Number(i)] = v; import('./tools/objectops.js').then(m => { m.setPivot(o, p); app.commit(before, next, 'Origin'); }); return; }
    o[key][Number(i)] = key === 'scl' && Math.abs(v) < 0.001 ? 0.001 : v;
    app.commit(before, next, 'Transform');
  });
  inspector.addEventListener('keydown', e => {
    if (e.target.dataset.field && (e.code === 'Enter' || e.code === 'NumpadEnter')) { e.target.blur(); canvas.focus(); }
    if (e.target.dataset.field && e.code === 'Escape') { app.dirty.ui = true; e.target.blur(); canvas.focus(); }
  });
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
    const next = clone(scrub.before), o = next.objects.find(x => x.id === next.sel[next.sel.length - 1]);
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

  // Op panel: live params for a running tool, or re-run the finished op (amends the same undo step).
  const panel = document.querySelector('#op-panel');
  panel.addEventListener('change', e => {
    const k = e.target.dataset.op;
    if (!k) return;
    const v = Number(e.target.value);
    if (!Number.isFinite(v)) return;
    if (tools.t) { tools.t.p[k] = e.target.dataset.int ? Math.round(v) : v; tools.t.typed[k] = String(v); tools.preview(); }
    else tools.redoLast(k, e.target.dataset.int ? Math.round(v) : v);
    app.dirty.ui = true;
  });
  // Slider rows (sculpt brush): live while dragging, focus goes back to the viewport on release.
  panel.addEventListener('input', e => {
    const k = e.target.dataset.oprange;
    if (!k || !tools.t) return;
    const p = tools.t.d.params.find(x => x.key === k), v = sliderVal(p, Number(e.target.value));
    tools.t.p[k] = v;
    e.target.nextElementSibling.textContent = p.fmt ? p.fmt(v) : v.toFixed(2);
    tools.t.d.changed?.(tools.t);
    app.changedOverlay();
  });
  panel.addEventListener('change', e => { if (e.target.dataset.oprange) { e.target.blur(); canvas.focus(); app.dirty.ui = true; } });
  panel.addEventListener('keydown', e => { if (e.code === 'Enter') { e.target.blur(); canvas.focus(); } e.stopPropagation(); });
  panel.addEventListener('wheel', e => {
    const input = e.target.closest('[data-op]');
    if (!input) return;
    e.preventDefault();
    const v = Number(input.value) + Number(input.dataset.step) * (e.deltaY < 0 ? 1 : -1);
    const val = input.dataset.int ? Math.round(v) : v;
    if (tools.t) { tools.t.p[input.dataset.op] = val; tools.preview(); } else tools.redoLast(input.dataset.op, val);
    app.dirty.ui = true;
  }, { passive: false });

  void edgeVerts; void allEdges; void faceCenter;
}
