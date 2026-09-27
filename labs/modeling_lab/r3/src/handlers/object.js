import { worldMesh } from '../transform.js';

export function createObject(app) {
  const canvas = app.view.canvas;
  const box = document.querySelector('#marquee');
  let down = null, marquee = false, hover = '', cancelledDrag = false;

  function rectangle(x, y) {
    const rect = canvas.getBoundingClientRect();
    const left = Math.min(down.x, x) - rect.left, top = Math.min(down.y, y) - rect.top;
    const right = Math.max(down.x, x) - rect.left, bottom = Math.max(down.y, y) - rect.top;
    Object.assign(box.style, { left: `${left}px`, top: `${top}px`,
      width: `${right - left}px`, height: `${bottom - top}px` });
    return { left, top, right, bottom };
  }

  function insideSelection(object, rect) {
    const vertices = worldMesh(object).vertices;
    const ranges = [0, 1, 2].map(axis => [Math.min(...vertices.map(point => point[axis])),
      Math.max(...vertices.map(point => point[axis]))]);
    for (const x of ranges[0]) for (const y of ranges[1]) for (const z of ranges[2]) {
      const point = app.view.project([x, y, z]);
      if (point.x >= rect.left && point.x <= rect.right && point.y >= rect.top && point.y <= rect.bottom) return true;
    }
    return false;
  }

  function pointerDown(event) {
    if (event.button !== 0) return false;
    const handle = app.arrange.gizmo.hit(event.clientX, event.clientY);
    if (handle && app.arrange.startDrag(handle, event.clientX, event.clientY)) return true;
    down = { x: event.clientX, y: event.clientY, shift: event.shiftKey,
      hit: app.view.pick(event.clientX, event.clientY) };
    return true;
  }

  function pointerMove(event) {
    if (app.arrange.drag) return app.arrange.updateDrag(event.clientX, event.clientY,
      event.ctrlKey, event.shiftKey);
    if (down && !down.hit && Math.hypot(event.clientX - down.x, event.clientY - down.y) >= 4) {
      marquee = true; box.classList.remove('hidden'); rectangle(event.clientX, event.clientY);
    }
    if (!down && app.arrange.tool !== 'select') {
      const hit = event.target === canvas ? app.arrange.gizmo.hit(event.clientX, event.clientY) : null;
      const key = hit ? `${hit.kind}:${hit.axis}` : '';
      if (key !== hover) { hover = key; app.arrange.gizmo.hover(hit); }
    }
    return Boolean(down);
  }

  function pointerUp(event) {
    if (cancelledDrag) { cancelledDrag = false; return true; }
    if (app.arrange.drag) return app.arrange.endDrag();
    if (!down) return false;
    if (marquee) {
      const rect = rectangle(event.clientX, event.clientY);
      const ids = app.scene.objects.filter(object => app.arrange.pickable(object) &&
        insideSelection(object, rect)).map(object => object.id);
      app.arrange.selectMany(ids, down.shift);
    } else if (event.target === canvas) app.selectObject(down.hit?.objectId, down.shift);
    down = null; marquee = false; box.classList.add('hidden');
    return true;
  }

  function keyDown(event) {
    const name = event.key.toLowerCase();
    if (event.key === 'Escape' && app.arrange.drag) {
      app.arrange.endDrag(true); cancelledDrag = true; return true;
    }
    if (app.arrange.drag) return true;
    if (event.ctrlKey && name === 'd') { app.arrange.duplicate(); return true; }
    if (event.key === 'Delete' || !event.ctrlKey && name === 'x') {
      app.arrange.deleteSelected(); return true;
    }
    if (event.ctrlKey && name === 'a') { app.arrange.selectAll(); return true; }
    const tool = { q: 'select', w: 'move', e: 'rotate', r: 'scale' }[name];
    if (tool && !event.ctrlKey && !event.altKey) { app.arrange.setTool(tool); return true; }
    if (name === 'b' && !event.ctrlKey) { app.verb.begin('block'); return true; }
    if (name === 'h' && !event.ctrlKey) { app.verb.begin('hollow'); return true; }
    if (name === 'o' && !event.ctrlKey) { app.verb.begin('opening'); return true; }
    return false;
  }

  function click(event) {
    const rail = event.target.closest('[data-rail]');
    if (rail && ['select', 'move', 'rotate', 'scale'].includes(rail.dataset.rail)) {
      app.arrange.setTool(rail.dataset.rail); return true;
    }
    if (event.target.closest('#space-btn')) {
      app.arrange.setSpace(app.arrange.space === 'world' ? 'local' : 'world'); return true;
    }
    const row = event.target.closest('[data-object]');
    if (row) {
      const object = app.scene.objects.find(item => item.id === row.dataset.object);
      if (object && app.arrange.pickable(object)) app.selectObject(object.id, event.shiftKey);
      return true;
    }
    return false;
  }

  function framePoints() {
    return app.scene.objects.filter(object => app.scene.objectSelection.ids.includes(object.id))
      .flatMap(object => worldMesh(object).vertices);
  }

  function cancelInteraction() {
    if (app.arrange.drag) app.arrange.endDrag(true);
    down = null; marquee = false; cancelledDrag = false; box.classList.add('hidden');
  }

  return { pointerDown, pointerMove, pointerUp, keyDown, hover: () => false,
    render: () => ({ objectSelection: app.scene.objectSelection }), click, framePoints,
    inspector: true, toolbox: 'object', componentMode: null, selectionNoun: 'Object',
    gizmoTool: () => app.arrange.tool,
    selectionCount: () => app.scene.objectSelection.ids.length,
    allowsVerb: def => ['block', 'hollow', 'opening'].includes(def.id),
    materialTargets: hit => [hit], modalActive: () => Boolean(app.arrange.drag),
    cancelInteraction, leave: cancelInteraction };
}
