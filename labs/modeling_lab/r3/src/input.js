import * as THREE from '/vendor/three.module.js';
import { openingCandidate } from './verbs/opening.js';
import { hollowHandle, projectedThickness } from './hollow-handle.js';
import { faceNormal } from './mesh.js';
import { toLocal, toWorld, worldMesh } from './transform.js';
import { installArrangeInput } from './arrange-input.js';

const hollowPointerGain = 0.2;

export function installInput(app) {
  const canvas = app.view.canvas;
  const arrange = installArrangeInput(app, canvas);
  const movement = new Set();
  let flying = false, panning = false, orbiting = false, dragMaterial = null, confirmedOnDown = false, lastX = 0, lastY = 0;
  let handleDrag = null, selectionDown = null;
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

  function cameraDrag(event) {
    const view = app.view;
    const dx = event.clientX - lastX, dy = event.clientY - lastY;
    if (flying) {
      const forward = view.target.clone().sub(view.camera.position);
      const radius = forward.length();
      let yaw = Math.atan2(forward.y, forward.x) - dx * 0.005;
      let pitch = Math.asin(forward.z / radius) - dy * 0.005;
      pitch = Math.max(-1.45, Math.min(1.45, pitch));
      view.target.copy(view.camera.position).add(new THREE.Vector3(
        radius * Math.cos(pitch) * Math.cos(yaw), radius * Math.cos(pitch) * Math.sin(yaw),
        radius * Math.sin(pitch)));
      view.camera.lookAt(view.target);
    } else if (orbiting) {
      // D82: middle drag orbits around the focus centre when focused, otherwise around the view target.
      const pivot = app.arrange.focusCenter() || view.target;
      const offset = view.camera.position.clone().sub(pivot);
      const radius = offset.length();
      const yaw = Math.atan2(offset.y, offset.x) - dx * 0.005;
      const pitch = Math.max(-1.45, Math.min(1.45, Math.asin(offset.z / radius) + dy * 0.005));
      view.target.copy(pivot);
      view.camera.position.copy(pivot).add(new THREE.Vector3(
        radius * Math.cos(pitch) * Math.cos(yaw), radius * Math.cos(pitch) * Math.sin(yaw), radius * Math.sin(pitch)));
      view.camera.lookAt(view.target);
    } else if (panning) {
      const right = new THREE.Vector3(1, 0, 0).applyQuaternion(view.camera.quaternion);
      const up = new THREE.Vector3(0, 1, 0).applyQuaternion(view.camera.quaternion);
      const delta = right.multiplyScalar(-dx * 0.012).add(up.multiplyScalar(dy * 0.012));
      view.camera.position.add(delta);
      view.target.add(delta);
    }
    lastX = event.clientX; lastY = event.clientY;
    view.draw();
  }

  canvas.addEventListener('mousedown', event => {
    event.preventDefault();
    canvas.focus({ preventScroll: true });
    lastX = event.clientX; lastY = event.clientY;
    if (event.button === 2) { flying = true; followAnchor = null; return; }
    if (event.button === 1) { if (event.shiftKey) panning = true; else orbiting = true; followAnchor = null; return; }
    if (event.button !== 0) return;
    if (app.verb.active) {
      if (app.verb.canConfirm()) { confirmedOnDown = app.verb.confirm(); }
      else app.verb.pointer(verbEvent('down', event));
    } else {
      if (app.completedHollow) app.freezeLastOperation();
      if (!arrange.mouseDown(event)) selectionDown = [event.clientX, event.clientY];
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
    const material = event.target.closest('[data-material]');
    if (event.button === 0 && material && !app.verb.active) {
      dragMaterial = material.dataset.material;
      event.preventDefault();
    }
  });

  window.addEventListener('mousemove', event => {
    if (flying || panning || orbiting) { followAnchor = null; cameraDrag(event); return; }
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
    if (arrange.mouseMove(event)) return;
    followContext = null;
    followAnchor = null;
    if (app.verb.active) {
      const ev = verbEvent('move', event);
      app.verb.pointer(ev);
      if (app.verb.active?.def.id === 'opening' && app.verb.active.phase === 'hover') {
        app.hover = ev.hit && { ...ev.hit, invalid: !ev.hit.candidate };
        app.view.show(app.preview || app.scene, { hover: app.hover, tris: app.tris, level: app.level });
        if (ev.hit && !ev.hit.candidate) app.setStatus('Opening: needs a vertical wall with a back face');
      }
    } else if (dragMaterial) {
      app.hover = event.target === canvas ? app.view.pick(event.clientX, event.clientY) : null;
      app.view.show(app.scene, { hover: app.hover, tris: app.tris, level: app.level,
        innerLines: app.completedHollow?.ctx.before.selectedObjectIds || [] });
    } else if (event.target === canvas) {
      app.hover = app.view.pick(event.clientX, event.clientY);
      app.view.show(app.scene, { hover: app.hover, tris: app.tris, level: app.level,
        innerLines: app.completedHollow?.ctx.before.selectedObjectIds || [] });
    }
  });

  window.addEventListener('mouseup', event => {
    if (event.button === 2) { flying = false; movement.clear(); return; }
    if (event.button === 1) { panning = false; orbiting = false; return; }
    if (event.button !== 0) return;
    if (handleDrag) {
      app.verb.editLast('thickness', app.completedHollow.params.thickness, false, true);
      handleDrag = null;
      clearDragCursor();
      return;
    }
    if (confirmedOnDown) { confirmedOnDown = false; return; }
    if (dragMaterial) {
      if (event.target === canvas) app.applyMaterial(dragMaterial, app.view.pick(event.clientX, event.clientY));
      dragMaterial = null; app.hover = null; app.refresh();
      return;
    }
    if (app.verb.active?.def.id === 'hollow') return;
    if (app.verb.active) {
      app.verb.pointer(verbEvent('up', event));
      return;
    }
    if (arrange.mouseUp(event)) return;
    if (selectionDown) {
      const distance = Math.hypot(event.clientX - selectionDown[0], event.clientY - selectionDown[1]);
      selectionDown = null;
      if (distance > 4) return;
    }
    if (event.target === canvas) {
      const hit = app.view.pick(event.clientX, event.clientY);
      if (app.level === 'object') app.selectObject(hit?.objectId, event.shiftKey);
      else app.selectFace(hit, event.shiftKey);
    }
  });

  canvas.addEventListener('contextmenu', event => event.preventDefault());
  canvas.addEventListener('wheel', event => {
    event.preventDefault();
    followAnchor = null;
    const view = app.view;
    if (flying) { view.speed = Math.max(0.1, Math.min(10, view.speed * (event.deltaY > 0 ? 0.85 : 1.15))); return; }
    const focusCenter = app.arrange.focusCenter();
    if (focusCenter) {
      // D82: while focused the wheel dollies toward the focus centre, it does not rotate.
      const offset = view.camera.position.clone().sub(focusCenter);
      view.target.copy(focusCenter);
      view.camera.position.copy(focusCenter).addScaledVector(offset, event.deltaY > 0 ? 1.1 : 0.9);
      view.camera.lookAt(view.target);
      view.draw();
      return;
    }
    const offset = view.camera.position.clone().sub(view.target);
    view.camera.position.addScaledVector(offset, event.deltaY > 0 ? 0.1 : -0.1);
    view.draw();
  }, { passive: false });

  let previousFrame = null;
  function flyStep(now) {
    const elapsed = previousFrame === null ? 0 : Math.min((now - previousFrame) / 1000, 0.1);
    previousFrame = now;
    if (flying && movement.size) {
      const view = app.view;
      const forward = new THREE.Vector3();
      view.camera.getWorldDirection(forward);
      const right = new THREE.Vector3().crossVectors(forward, new THREE.Vector3(0, 0, 1)).normalize();
      const delta = new THREE.Vector3();
      if (movement.has('w')) delta.add(forward);
      if (movement.has('s')) delta.sub(forward);
      if (movement.has('d')) delta.add(right);
      if (movement.has('a')) delta.sub(right);
      if (movement.has('e')) delta.z += 1;
      if (movement.has('q')) delta.z -= 1;
      if (delta.length()) delta.normalize().multiplyScalar(4.8 * elapsed * view.speed *
        (movement.has('shift') ? 4 : 1));
      view.camera.position.add(delta); view.target.add(delta); view.draw();
    }
    app.updateOverlay();
    requestAnimationFrame(flyStep);
  }
  requestAnimationFrame(flyStep);

  document.addEventListener('keydown', event => {
    const key = event.key.toLowerCase();
    if (flying) {
      if (['w', 'a', 's', 'd', 'q', 'e', 'shift'].includes(key)) movement.add(key);
      if (key !== 'escape') { event.preventDefault(); return; }
    }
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
    if (app.verb.active) { event.preventDefault(); app.verb.key(event); return; }
    if (arrange.key(event)) { event.preventDefault(); return; }
    if (event.ctrlKey && key === 'z' && !event.shiftKey) { event.preventDefault(); app.undo(); return; }
    if (event.ctrlKey && (key === 'y' || key === 'z' && event.shiftKey)) {
      event.preventDefault(); app.redo(); return;
    }
    if (event.ctrlKey && key === 'a') { event.preventDefault(); app.selectAll(); return; }
    if (event.key === 'Tab') { event.preventDefault(); app.toggleMode(app.level === 'object' ? 'modeling' : 'object'); return; }
    if (key === 'b' && !event.ctrlKey) { event.preventDefault(); app.verb.begin('block'); return; }
    if (key === 'h' && !event.ctrlKey) {
      event.preventDefault();
      app.verb.begin('hollow');
      return;
    }
    if (key === 'o' && !event.ctrlKey) { event.preventDefault(); app.verb.begin('opening'); return; }
    if (key === 'f') {
      event.preventDefault();
      if (!app.scene.selectedObjectIds.length) app.setStatus('F · nothing selected');
      else app.view.frame(app.scene);
      return;
    }
    if (key === '3' && app.level === 'modeling') app.setStatus('Face selection');
  });
  document.addEventListener('keyup', event => movement.delete(event.key.toLowerCase()));
  window.addEventListener('blur', () => { flying = false; panning = false; orbiting = false; movement.clear(); });

  document.addEventListener('mouseup', event => {
    if (event.button !== 0) return;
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
    if (event.target.closest('[data-verb]')) return;
    if (arrange.click(event)) return;
    const mode = event.target.closest('[data-mode]');
    if (mode) { app.toggleMode(mode.dataset.mode); return; }
    const action = event.target.closest('[data-action]');
    if (action?.dataset.action === 'snap') { app.freezeLastOperation(); app.snap = !app.snap; app.refresh(); return; }
    if (action?.dataset.action === 'tris') { app.freezeLastOperation(); app.tris = !app.tris; app.refresh(); return; }
    if (event.target.closest('#snap-btn')) {
      app.freezeLastOperation(); app.snap = !app.snap; app.refresh(); return;
    }
    if (event.target.closest('#undo-btn')) { app.undo(); return; }
    if (event.target.closest('#redo-btn')) { app.redo(); return; }
    const object = event.target.closest('[data-object]');
    if (object && !app.verb.active) app.selectObject(object.dataset.object, event.shiftKey);
    const unavailable = event.target.closest('[aria-disabled="true"], [data-unavailable="true"]');
    if (unavailable?.title) app.flashStatus(unavailable.title);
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
}
