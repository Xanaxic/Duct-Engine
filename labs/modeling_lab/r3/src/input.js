import * as THREE from '/vendor/three.module.js';
import { openingCandidate } from './verbs/opening.js';

export function installInput(app) {
  const canvas = app.view.canvas;
  const movement = new Set();
  let flying = false, panning = false, dragMaterial = null, confirmedOnDown = false, lastX = 0, lastY = 0;

  function candidateHit(x, y) {
    const hit = app.view.pick(x, y);
    if (!hit) return null;
    const object = (app.preview || app.scene).objects.find(item => item.id === hit.objectId);
    if (!object) return null;
    const source = app.verb.active?.before.objects.find(item => item.id === hit.objectId) || object;
    hit.candidate = openingCandidate(source.mesh, hit.faceIndex);
    return hit;
  }

  function verbEvent(type, event) {
    const ctx = app.verb.active;
    const hit = candidateHit(event.clientX, event.clientY);
    const wall = ctx?.candidate && app.view.wall(event.clientX, event.clientY,
      ctx.candidate.front.normal, ctx.candidate.front.point);
    return { type, x: event.clientX, y: event.clientY, hit, wallPoint: wall,
      ground: app.view.ground(event.clientX, event.clientY), snap: app.snap !== event.ctrlKey,
      ctrl: event.ctrlKey };
  }

  function cameraDrag(event) {
    const view = app.view;
    const dx = event.clientX - lastX, dy = event.clientY - lastY;
    if (flying) {
      const offset = view.camera.position.clone().sub(view.target);
      const radius = offset.length();
      let yaw = Math.atan2(offset.y, offset.x) - dx * 0.005;
      let pitch = Math.asin(offset.z / radius) + dy * 0.005;
      pitch = Math.max(-1.45, Math.min(1.45, pitch));
      view.camera.position.copy(view.target).add(new THREE.Vector3(
        radius * Math.cos(pitch) * Math.cos(yaw), radius * Math.cos(pitch) * Math.sin(yaw),
        radius * Math.sin(pitch)));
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
    lastX = event.clientX; lastY = event.clientY;
    if (event.button === 2) { flying = true; return; }
    if (event.button === 1) { panning = true; return; }
    if (event.button !== 0) return;
    if (app.verb.active) {
      if (app.verb.canConfirm()) { confirmedOnDown = app.verb.confirm(); }
      else app.verb.pointer(verbEvent('down', event));
    }
  });

  document.addEventListener('mousedown', event => {
    const material = event.target.closest('[data-material]');
    if (event.button === 0 && material && !app.verb.active) {
      dragMaterial = material.dataset.material;
      event.preventDefault();
    }
  });

  window.addEventListener('mousemove', event => {
    if (flying || panning) { cameraDrag(event); return; }
    if (app.verb.active) {
      const ev = verbEvent('move', event);
      app.verb.pointer(ev);
      if (app.verb.active?.def.id === 'opening' && app.verb.active.phase === 'hover') {
        app.hover = ev.hit && { ...ev.hit, invalid: !ev.hit.candidate };
        app.view.show(app.preview || app.scene, { hover: app.hover, tris: app.tris });
        if (ev.hit && !ev.hit.candidate) app.setStatus('Opening: needs a vertical wall with a back face');
      }
    } else if (dragMaterial) {
      app.hover = event.target === canvas ? app.view.pick(event.clientX, event.clientY) : null;
      app.view.show(app.scene, { hover: app.hover, tris: app.tris });
    } else if (event.target === canvas) {
      app.hover = app.view.pick(event.clientX, event.clientY);
      app.view.show(app.scene, { hover: app.hover, tris: app.tris });
    }
  });

  window.addEventListener('mouseup', event => {
    if (event.button === 2) { flying = false; return; }
    if (event.button === 1) { panning = false; return; }
    if (event.button !== 0) return;
    if (confirmedOnDown) { confirmedOnDown = false; return; }
    if (dragMaterial) {
      if (event.target === canvas) app.applyMaterial(dragMaterial, app.view.pick(event.clientX, event.clientY));
      dragMaterial = null; app.hover = null; app.refresh();
      return;
    }
    if (app.verb.active) {
      app.verb.pointer(verbEvent('up', event));
      return;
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
    const view = app.view;
    if (flying) { view.speed = Math.max(0.1, Math.min(10, view.speed * (event.deltaY > 0 ? 0.85 : 1.15))); return; }
    const offset = view.camera.position.clone().sub(view.target);
    view.camera.position.addScaledVector(offset, event.deltaY > 0 ? 0.1 : -0.1);
    view.draw();
  }, { passive: false });

  function flyStep() {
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
      if (delta.length()) delta.normalize().multiplyScalar(0.08 * view.speed * (movement.has('shift') ? 4 : 1));
      view.camera.position.add(delta); view.target.add(delta); view.draw();
    }
    requestAnimationFrame(flyStep);
  }
  requestAnimationFrame(flyStep);

  document.addEventListener('keydown', event => {
    const key = event.key.toLowerCase();
    if (flying && ['w', 'a', 's', 'd', 'q', 'e', 'shift'].includes(key)) movement.add(key);
    if (event.target.matches('[data-param]')) {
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
    if (event.ctrlKey && key === 'z' && !event.shiftKey) { event.preventDefault(); app.undo(); return; }
    if (event.ctrlKey && (key === 'y' || key === 'z' && event.shiftKey)) {
      event.preventDefault(); app.redo(); return;
    }
    if (event.ctrlKey && key === 'a') { event.preventDefault(); app.selectAll(); return; }
    if (event.key === 'Tab') { event.preventDefault(); app.toggleMode(app.level === 'object' ? 'modeling' : 'object'); return; }
    if (key === 'b' && !event.ctrlKey) { event.preventDefault(); app.verb.begin('block'); return; }
    if (key === 'f') { event.preventDefault(); app.view.frame(app.scene); return; }
    if (key === '3' && app.level === 'modeling') app.setStatus('Face selection');
  });
  document.addEventListener('keyup', event => movement.delete(event.key.toLowerCase()));

  document.addEventListener('click', event => {
    const verb = event.target.closest('[data-verb]');
    if (verb && !verb.disabled) { app.verb.begin(verb.dataset.verb); return; }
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
  });

  document.addEventListener('focusin', event => {
    if (event.target.matches('[data-param]')) {
      event.target.dataset.original = String(app.lastOperation.params[event.target.dataset.param]);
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
    if (Number.isFinite(value)) app.verb.editLast(event.target.dataset.param, value, true);
  });
}
