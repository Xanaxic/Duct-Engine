import * as THREE from '/vendor/three.module.js';

export function createGlobal(app) {
  let flying = false, orbiting = false, panning = false, dragMaterial = null, lastX = 0, lastY = 0;
  let previousFrame = null;
  const movement = new Set();

  function pointerDown(event) {
    const material = event.target.closest('[data-material]');
    if (event.button === 0 && material && !app.verb.active) {
      dragMaterial = material.dataset.material; event.preventDefault(); return true;
    }
    if (event.button !== 1 && event.button !== 2) return false;
    lastX = event.clientX; lastY = event.clientY;
    if (event.button === 2) flying = true;
    else if (event.shiftKey) panning = true;
    else orbiting = true;
    return true;
  }

  function pointerMove(event) {
    if (dragMaterial) {
      app.hover = event.target === app.view.canvas ? app.view.pick(event.clientX, event.clientY) : null;
      app.redrawScene(); return true;
    }
    if (!flying && !orbiting && !panning) return false;
    const view = app.view;
    const dx = event.clientX - lastX, dy = event.clientY - lastY;
    if (flying) {
      const forward = view.target.clone().sub(view.camera.position);
      const radius = forward.length();
      const yaw = Math.atan2(forward.y, forward.x) - dx * 0.005;
      const pitch = Math.max(-1.45, Math.min(1.45, Math.asin(forward.z / radius) - dy * 0.005));
      view.target.copy(view.camera.position).add(new THREE.Vector3(
        radius * Math.cos(pitch) * Math.cos(yaw), radius * Math.cos(pitch) * Math.sin(yaw),
        radius * Math.sin(pitch)));
      view.camera.lookAt(view.target);
    } else if (orbiting) {
      const pivot = app.arrange.focusCenter() || view.target;
      const offset = view.camera.position.clone().sub(pivot);
      const radius = offset.length();
      const yaw = Math.atan2(offset.y, offset.x) - dx * 0.005;
      const pitch = Math.max(-1.45, Math.min(1.45, Math.asin(offset.z / radius) + dy * 0.005));
      view.target.copy(pivot);
      view.camera.position.copy(pivot).add(new THREE.Vector3(
        radius * Math.cos(pitch) * Math.cos(yaw), radius * Math.cos(pitch) * Math.sin(yaw), radius * Math.sin(pitch)));
      view.camera.lookAt(view.target);
    } else {
      const right = new THREE.Vector3(1, 0, 0).applyQuaternion(view.camera.quaternion);
      const up = new THREE.Vector3(0, 1, 0).applyQuaternion(view.camera.quaternion);
      const delta = right.multiplyScalar(-dx * 0.012).add(up.multiplyScalar(dy * 0.012));
      view.camera.position.add(delta); view.target.add(delta);
    }
    lastX = event.clientX; lastY = event.clientY;
    view.draw();
    return true;
  }

  function pointerUp(event) {
    if (event.button === 0 && dragMaterial) {
      if (event.target === app.view.canvas) {
        app.applyMaterial(dragMaterial, app.view.pick(event.clientX, event.clientY));
      }
      dragMaterial = null; app.hover = null; app.refresh(); return true;
    }
    if (event.button === 2) { flying = false; movement.clear(); return true; }
    if (event.button === 1) { orbiting = false; panning = false; return true; }
    return false;
  }

  function wheel(event) {
    event.preventDefault();
    const view = app.view;
    if (flying) {
      view.speed = Math.max(0.1, Math.min(10, view.speed * (event.deltaY > 0 ? 0.85 : 1.15)));
      return true;
    }
    const focusCenter = app.arrange.focusCenter();
    const pivot = focusCenter || view.target;
    const offset = view.camera.position.clone().sub(pivot);
    if (focusCenter) view.target.copy(focusCenter);
    view.camera.position.copy(pivot).addScaledVector(offset, event.deltaY > 0 ? 1.1 : 0.9);
    if (focusCenter) view.camera.lookAt(view.target);
    view.draw();
    return true;
  }

  function keyDown(event) {
    const key = event.key.toLowerCase();
    if (flying) {
      if (['w', 'a', 's', 'd', 'q', 'e', 'shift'].includes(key)) movement.add(key);
      if (key !== 'escape') return true;
    }
    if (event.ctrlKey && key === 'z' && !event.shiftKey) { app.undo(); return true; }
    if (event.ctrlKey && (key === 'y' || key === 'z' && event.shiftKey)) { app.redo(); return true; }
    if (event.key === 'Tab') { app.input.setLevel(app.input.otherLevel()); return true; }
    if (!event.ctrlKey && !event.altKey && !event.metaKey &&
        (event.key === '/' || event.code === 'Slash' || event.code === 'NumpadDivide')) {
      app.arrange.toggleFocus(); return true;
    }
    if (key === 'f' && !event.ctrlKey) {
      const points = app.input.active.framePoints();
      if (!points.length) app.setStatus('F · nothing selected');
      else app.view.frame(points);
      return true;
    }
    return false;
  }

  function click(event) {
    if (event.target.closest('#undo-btn')) { app.undo(); return true; }
    if (event.target.closest('#redo-btn')) { app.redo(); return true; }
    const menu = document.querySelector('.focus-options');
    const mode = event.target.closest('[data-focus-mode]');
    if (mode) { app.arrange.setFocusMode(mode.dataset.focusMode); menu?.remove(); return true; }
    if (menu && !event.target.closest('#focus-split')) menu.remove();
    if (event.target.closest('#focus-btn')) { app.arrange.toggleFocus(); return true; }
    if (event.target.closest('#focus-menu')) {
      if (menu) menu.remove();
      else document.querySelector('#focus-split').insertAdjacentHTML('beforeend',
        `<div class="focus-options"><button data-focus-mode="hide">Hide</button>
          <button data-focus-mode="ghost">Ghost</button></div>`);
      return true;
    }
    return false;
  }

  function frame(now) {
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
  }

  function stop() { flying = false; orbiting = false; panning = false; movement.clear(); }
  return { pointerDown, pointerMove, pointerUp, keyDown, hover: () => false,
    render: () => ({}), wheel, click, frame, stop, flying: () => flying,
    keyUp: event => movement.delete(event.key.toLowerCase()) };
}
