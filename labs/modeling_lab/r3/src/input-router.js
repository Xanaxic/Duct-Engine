import { openingCandidate } from './verbs/opening.js';
import { hollowHandle, projectedThickness } from './hollow-handle.js';
import { faceNormal } from './mesh.js';
import { toLocal, toWorld, worldMesh } from './transform.js';
import { createGlobal } from './handlers/global.js';
import { createObject } from './handlers/object.js';
import { createModeling } from './handlers/modeling.js';

const hollowPointerGain = 0.2;

export function installInput(app) {
  const canvas = app.view.canvas;
  const global = createGlobal(app);
  const handlers = { object: createObject(app), modeling: createModeling(app) };
  const router = {
    get active() { return handlers[app.level]; },
    otherLevel: () => app.level === 'object' ? 'modeling' : 'object',
    setLevel(level, force = false) {
      if (app.verb.active || !force && router.active.modalActive?.() || app.level === level) return false;
      if (!force && level === 'modeling' && !app.scene.objectSelection.ids.some(id =>
        app.scene.objects.some(object => object.id === id && object.mesh))) {
        app.setStatus('Modeling · select a mesh first'); return false;
      }
      app.freezeLastOperation();
      router.active.leave?.();
      app.hover = null;
      document.querySelector('.component-delete-menu')?.remove();
      app.level = level;
      app.setStatus(handlers[level].idleStatus || (level === 'object' ? 'Object mode' : 'Modeling · Face selection'));
      app.refresh();
      return true;
    },
  };
  app.input = router;
  let confirmedOnDown = false;
  let handleDrag = null;
  let followContext = null, followAnchor = null;

  function insideCanvas(x, y) {
    const rect = canvas.getBoundingClientRect();
    return x >= rect.left && x <= rect.right && y >= rect.top && y <= rect.bottom;
  }

  function clearDragCursor() {
    document.body.style.cursor = '';
    canvas.style.cursor = 'default';
    document.querySelector('.hollow-handle')?.classList.remove('dragging');
  }

  function candidateHit(x, y) {
    const hit = app.view.pick(x, y);
    if (!hit) return null;
    const object = (app.preview || app.scene).objects.find(item => item.id === hit.objectId);
    if (!object) return null;
    const source = app.verb.active?.before.objects.find(item => item.id === hit.objectId) || object;
    hit.candidate = openingCandidate(source.mesh, hit.faceIndex);
    hit.point = toLocal(source, hit.point);
    return hit;
  }

  function verbEvent(type, event) {
    const ctx = app.verb.active;
    const hit = candidateHit(event.clientX, event.clientY);
    const target = ctx?.target && ctx.before.objects.find(object => object.id === ctx.target.objectId);
    const front = target && worldMesh(target);
    const wallWorld = front && app.view.wall(event.clientX, event.clientY,
      faceNormal(front, front.faces[ctx.target.faceIndex]), toWorld(target, ctx.candidate.front.point));
    const wall = wallWorld && toLocal(target, wallWorld);
    return { type, x: event.clientX, y: event.clientY, hit, wallPoint: wall,
      ground: app.view.ground(event.clientX, event.clientY), snap: app.snap !== event.ctrlKey,
      grid: app.snapSize,
      ctrl: event.ctrlKey };
  }

  canvas.addEventListener('mousedown', event => {
    event.preventDefault();
    canvas.focus({ preventScroll: true });
    if (global.pointerDown(event)) { followAnchor = null; router.active.navigationStart?.(); return; }
    if (event.button !== 0) return;
    if (app.verb.active) {
      if (app.verb.canConfirm()) { confirmedOnDown = app.verb.confirm(); }
      else app.verb.pointer(verbEvent('down', event));
    } else {
      if (app.completedHollow) app.freezeLastOperation();
      router.active.pointerDown(event);
    }
  });

  document.addEventListener('mousedown', event => {
    if (event.button === 0 && !confirmedOnDown && app.handleHit(event.clientX, event.clientY)) {
      handleDrag = { geometry: app.handle, start: app.completedHollow.params.thickness,
        rawStart: projectedThickness(app.view.camera, canvas, event.clientX, event.clientY, app.handle) };
      document.body.style.cursor = 'grabbing';
      canvas.style.cursor = 'grabbing';
      event.preventDefault();
      event.target.closest('.hollow-handle')?.classList.add('dragging');
      return;
    }
    if (!router.active.modalActive?.() && event.target.closest('[data-material]')) global.pointerDown(event);
  });

  window.addEventListener('mousemove', event => {
    if (global.pointerMove(event)) { followAnchor = null; return; }
    if (handleDrag) {
      if (!insideCanvas(event.clientX, event.clientY)) return;
      const raw = projectedThickness(app.view.camera, canvas, event.clientX, event.clientY,
        handleDrag.geometry);
      if (raw === null) return;
      if (handleDrag.rawStart === null) handleDrag.rawStart = raw;
      const thickness = handleDrag.start + (raw - handleDrag.rawStart) * hollowPointerGain;
      const snapped = app.snap !== event.ctrlKey ? Math.round(thickness / app.snapSize) * app.snapSize : thickness;
      app.verb.editLast('thickness', Math.max(0.01, snapped), false, false);
      canvas.style.cursor = 'grabbing';
      document.querySelector('.hollow-handle')?.classList.add('dragging');
      return;
    }
    if (app.verb.active?.def.id === 'hollow') {
      if (followContext !== app.verb.active) { followContext = app.verb.active; followAnchor = null; }
      if (event.target !== canvas) { followAnchor = null; return; }
      const ctx = app.verb.active;
      const geometry = hollowHandle(ctx.before, app.view.camera, ctx.params.thickness);
      if (!geometry) return;
      const raw = projectedThickness(app.view.camera, canvas, event.clientX, event.clientY, geometry);
      if (raw === null) return;
      if (!followAnchor) { followAnchor = { raw, thickness: ctx.params.thickness }; return; }
      const thickness = followAnchor.thickness + (raw - followAnchor.raw) * hollowPointerGain;
      app.verb.pointer({ type: 'move', thickness,
        snap: app.snap !== event.ctrlKey, grid: app.snapSize });
      return;
    }
    if (!app.verb.active && router.active.pointerMove(event)) return;
    if (!app.verb.active && router.active.hover(event)) return;
    followContext = null;
    followAnchor = null;
    if (app.verb.active) {
      const ev = verbEvent('move', event);
      app.verb.pointer(ev);
      if (app.verb.active?.def.id === 'opening' && app.verb.active.phase === 'hover') {
        app.hover = ev.hit && { ...ev.hit, invalid: !ev.hit.candidate };
        app.redrawScene();
        if (ev.hit && !ev.hit.candidate) app.setStatus('Opening: needs a vertical wall with a back face');
      }
    } else if (event.target === canvas) {
      app.hover = app.view.pick(event.clientX, event.clientY);
      app.redrawScene();
    }
  });

  window.addEventListener('mouseup', event => {
    if (global.pointerUp(event)) { router.active.navigationEnd?.(event); return; }
    if (event.button !== 0) return;
    if (handleDrag) {
      app.verb.editLast('thickness', app.completedHollow.params.thickness, false, true);
      handleDrag = null;
      clearDragCursor();
      return;
    }
    if (confirmedOnDown) { confirmedOnDown = false; return; }
    if (app.verb.active?.def.id === 'hollow') return;
    if (app.verb.active) {
      app.verb.pointer(verbEvent('up', event));
      return;
    }
    if (router.active.pointerUp(event)) return;
  });

  canvas.addEventListener('contextmenu', event => event.preventDefault());
  canvas.addEventListener('wheel', event => {
    followAnchor = null;
    router.active.navigationStart?.();
    global.wheel(event);
    if (!global.flying()) router.active.navigationEnd?.(event);
  }, { passive: false });

  function frame(now) { global.frame(now); app.updateOverlay(); requestAnimationFrame(frame); }
  requestAnimationFrame(frame);

  document.addEventListener('keydown', event => {
    if (event.key === 'Escape' && handleDrag) {
      event.preventDefault();
      app.verb.editLast('thickness', handleDrag.start);
      handleDrag = null;
      confirmedOnDown = true;
      clearDragCursor();
      return;
    }
    if (event.key === 'Escape' && app.completedHollow && !app.verb.active) {
      event.preventDefault();
      app.freezeLastOperation();
      app.refresh();
      canvas.focus();
      return;
    }
    if (event.target.matches('[data-param]')) {
      if (app.verb.active?.def.id === 'hollow') {
        if (event.key === 'Escape') { event.preventDefault(); app.verb.cancel(); canvas.focus(); }
        if (event.key === 'Enter') { event.preventDefault(); app.verb.confirm(); canvas.focus(); }
        return;
      }
      if (event.key === 'Escape') {
        event.preventDefault();
        const original = Number(event.target.dataset.original);
        if (Number.isFinite(original)) app.verb.editLast(event.target.dataset.param, original);
        app.view.canvas.focus();
      } else if (event.key === 'Enter') {
        event.preventDefault();
        app.refresh();
        app.view.canvas.focus();
      }
      return;
    }
    if (event.target.matches('input')) return;
    if (global.flying()) {
      event.preventDefault();
      if (event.key === 'Escape') {
        if (app.verb.active) app.verb.key(event);
        else if (router.active.modalActive?.()) router.active.keyDown(event);
      } else global.keyDown(event);
      return;
    }
    if (app.verb.active) { event.preventDefault(); app.verb.key(event); return; }
    if (router.active.modalActive?.()) { event.preventDefault(); router.active.keyDown(event); return; }
    if (router.active.menuActive?.()) { event.preventDefault(); router.active.keyDown(event); return; }
    if (global.keyDown(event) || router.active.keyDown(event)) { event.preventDefault(); return; }
  });
  document.addEventListener('keyup', event => global.keyUp(event));
  window.addEventListener('blur', () => { global.stop(); router.active.cancelInteraction?.(); });

  document.addEventListener('mouseup', event => {
    if (event.button !== 0) return;
    if (router.active.modalActive?.()) return;
    const verb = event.target.closest('[data-verb]');
    if (verb) {
      if (verb.getAttribute('aria-disabled') === 'true' || verb.dataset.unavailable === 'true') {
        app.flashStatus(verb.title);
        return;
      }
      if (app.verb.active) {
        if (app.verb.active.def.id === verb.dataset.verb) app.verb.confirm();
        else app.verb.cancel();
        return;
      }
      app.verb.begin(verb.dataset.verb);
      return;
    }
  });

  document.addEventListener('click', event => {
    if (router.active.modalActive?.()) return;
    if (router.active.menuActive?.()) { router.active.click(event); return; }
    if (event.target.closest('[data-verb]')) return;
    const unavailable = event.target.closest('[aria-disabled="true"], [data-unavailable="true"]');
    if (unavailable?.title) { app.flashStatus(unavailable.title); return; }
    if (app.verb.active) return;
    if (global.click(event) || router.active.click?.(event)) return;
    const mode = event.target.closest('[data-mode]');
    if (mode) { router.setLevel(mode.dataset.mode); return; }
    const action = event.target.closest('[data-action]');
    if (action?.dataset.action === 'snap') { app.freezeLastOperation(); app.snap = !app.snap; app.refresh(); return; }
    if (action?.dataset.action === 'tris') { app.freezeLastOperation(); app.tris = !app.tris; app.refresh(); return; }
    if (event.target.closest('#snap-btn')) {
      app.freezeLastOperation(); app.snap = !app.snap; app.refresh(); return;
    }
  });

  document.addEventListener('focusin', event => {
    if (event.target.matches('[data-param]')) {
      const operation = app.verb.active?.def.id === 'hollow' ? app.verb.active : app.lastOperation;
      if (operation) event.target.dataset.original = String(operation.params[event.target.dataset.param]);
    }
  });
  document.addEventListener('input', event => {
    if (event.target.id === 'hierarchy-filter') {
      app.hierarchyFilter = event.target.value;
      app.refresh();
      return;
    }
    if (!event.target.matches('[data-param]')) return;
    const raw = event.target.value.trim();
    if (!raw || !/^-?(?:\d+\.?\d*|\.\d+)$/.test(raw)) return;
    const value = Number(raw);
    if (Number.isFinite(value)) {
      if (app.verb.active?.def.id === 'hollow') app.verb.editPreview(event.target.dataset.param, value);
      else app.verb.editLast(event.target.dataset.param, value, true);
    }
  });
  document.querySelector('#snap-size').addEventListener('change', event => {
    app.snapSize = Number(event.target.value);
    app.freezeLastOperation();
    app.view.drawGrid(app.snapSize);
    app.refresh();
  });
  return router;
}
