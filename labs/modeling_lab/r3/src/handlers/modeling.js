import { faces, participating } from '../selection.js';
import { boxComponents, pickComponent } from '../component-pick.js';
import { growComponents, selectAllComponents, selectBox, selectClick, selectLinked,
  selectLoop, switchComponentMode } from '../component-select.js';
import { ComponentTransform, selectedPoints } from '../component-transform.js';
import { createDeleteMenu, editComponents } from '../component-delete.js';

export function createModeling(app) {
  const canvas = app.view.canvas;
  const transform = new ComponentTransform(app);
  let down = null, last = { x: 0, y: 0 }, tool = 'select';
  const box = document.querySelector('#marquee');
  const idleStatus = 'Modeling · 1 vertex · 2 edge · 3 face · Alt+click loop · L linked · G R S · Tab object';

  function cancelInteraction() {
    down = null;
    box.classList.add('hidden');
    document.querySelector('.component-delete-menu')?.remove();
    transform.cancel();
  }

  function pointerDown(event) {
    if (event.button !== 0) return false;
    const menu = document.querySelector('.component-delete-menu');
    if (menu) { menu.remove(); return true; }
    last = { x: event.clientX, y: event.clientY, ctrlKey: event.ctrlKey };
    if (transform.active) return transform.confirm();
    const handle = app.arrange.gizmo.hit(event.clientX, event.clientY);
    if (handle && transform.begin(handle.kind === 'plane' ? 'move' : handle.kind, last, handle)) {
      down = { handle: true }; return true;
    }
    down = { x: event.clientX, y: event.clientY, shift: event.shiftKey,
      alt: event.altKey, ctrl: event.ctrlKey };
    return true;
  }

  function pointerMove(event) {
    if (event.target === canvas || transform.active || down) {
      last = { x: event.clientX, y: event.clientY, ctrlKey: event.ctrlKey };
    }
    if (transform.active) return transform.update(last);
    if (!down || down.handle) return false;
    if (Math.hypot(event.clientX - down.x, event.clientY - down.y) >= 4 &&
        !pickComponent(app, down.x, down.y)) {
      const rect = canvas.getBoundingClientRect();
      box.classList.remove('hidden');
      Object.assign(box.style, { left: `${Math.min(down.x, event.clientX) - rect.left}px`,
        top: `${Math.min(down.y, event.clientY) - rect.top}px`,
        width: `${Math.abs(event.clientX - down.x)}px`, height: `${Math.abs(event.clientY - down.y)}px` });
    }
    return true;
  }

  function pointerUp(event) {
    if (!down) return false;
    if (down.handle) { down = null; return transform.confirm(); }
    const distance = Math.hypot(event.clientX - down.x, event.clientY - down.y);
    if (distance >= 4 && !pickComponent(app, down.x, down.y)) {
      selectBox(app, boxComponents(app, down, { x: event.clientX, y: event.clientY }), down.shift);
    } else if (event.target === canvas) {
      const hit = pickComponent(app, event.clientX, event.clientY);
      if (down.alt) selectLoop(app, hit, down.ctrl, { x: event.clientX, y: event.clientY });
      else selectClick(app, hit, down.shift);
    }
    down = null; box.classList.add('hidden');
    return true;
  }

  function keyDown(event) {
    if (transform.active) {
      if (event.key === 'Escape') down = null;
      return transform.keyDown(event);
    }
    const menu = document.querySelector('.component-delete-menu');
    if (menu) { if (event.key === 'Escape') menu.remove(); return true; }
    if (event.key === 'Escape' && down) { down = null; box.classList.add('hidden'); return true; }
    const key = event.key.toLowerCase();
    if (event.key === 'Delete' || key === 'x' && !event.ctrlKey) {
      createDeleteMenu(app, last); return true;
    }
    if (['1', '2', '3'].includes(key)) {
      switchComponentMode(app, { 1: 'vertex', 2: 'edge', 3: 'face' }[key]); return true;
    }
    if (event.ctrlKey && key === 'a') { selectAllComponents(app); return true; }
    if (event.ctrlKey && key === 'i') { selectAllComponents(app, true); return true; }
    if (key === 'l') { selectLinked(app, pickComponent(app, last.x, last.y), event.ctrlKey); return true; }
    if (event.ctrlKey && (event.code === 'NumpadAdd' || event.code === 'NumpadSubtract')) {
      growComponents(app, event.code === 'NumpadSubtract'); return true;
    }
    if (!event.ctrlKey && !event.altKey && ['g', 's', 'r'].includes(key)) {
      transform.begin({ g: 'move', s: 'scale', r: 'rotate' }[key], last); return true;
    }
    if (['q', 'w', 'e'].includes(key)) {
      tool = { q: 'select', w: 'move', e: 'rotate' }[key]; app.refresh(); return true;
    }
    return false;
  }

  function hover(event) {
    if (event.target !== canvas) {
      if (app.hover) { app.hover = null; app.redrawScene(); }
      return true;
    }
    const handle = app.arrange.gizmo.hit(event.clientX, event.clientY);
    if (handle) {
      if (app.hover) { app.hover = null; app.redrawScene(); }
      app.arrange.gizmo.hover(handle); canvas.style.cursor = 'grab'; return true;
    }
    app.arrange.gizmo.hover(null); canvas.style.cursor = 'default';
    const hit = pickComponent(app, event.clientX, event.clientY);
    const previous = JSON.stringify(app.hover);
    app.hover = hit && { ...hit, faceIndex: hit.kind === 'face' ? hit.index : undefined };
    if (JSON.stringify(app.hover) !== previous) app.redrawScene();
    return true;
  }

  function click(event) {
    const menu = document.querySelector('.component-delete-menu');
    if (menu) {
      const choice = event.target.closest('[data-component-delete]');
      menu.remove();
      if (choice) editComponents(app, choice.dataset.componentDelete === 'dissolve');
      return true;
    }
    const button = event.target.closest('[data-component]');
    if (button) { switchComponentMode(app, button.dataset.component); return true; }
    if (event.target.closest('#space-btn')) {
      app.arrange.setSpace(app.arrange.space === 'world' ? 'local' : 'world'); return true;
    }
    const action = event.target.closest('[data-modeling-action]')?.dataset.modelingAction;
    if (action) {
      const selection = app.scene.componentSelection;
      const mode = selection.mode;
      const objectId = selection.activeObjectId || participating(app.scene).find(object =>
        selection.byObject[object.id]?.[field[mode]]?.length)?.id;
      const element = selection.byObject[objectId]?.[field[mode]]?.at(-1);
      const hit = element !== undefined ? { kind: mode, objectId,
        ...(mode === 'edge' ? { key: element } : { index: element }) } : pickComponent(app, last.x, last.y);
      if (action === 'loop' || action === 'ring') selectLoop(app, hit, action === 'ring', last);
      if (action === 'linked') selectLinked(app, hit, element !== undefined);
      if (action === 'grow' || action === 'shrink') growComponents(app, action === 'shrink');
      if (action === 'delete' || action === 'dissolve') createDeleteMenu(app, last);
      return true;
    }
    const rail = event.target.closest('[data-rail]');
    if (rail && ['select', 'move', 'rotate', 'scale'].includes(rail.dataset.rail)) {
      tool = rail.dataset.rail; app.refresh(); return true;
    }
    return false;
  }

  function framePoints() {
    return selectedPoints(app.scene);
  }

  function materialTargets(hit) {
    if (app.scene.componentSelection.mode !== 'face') return [hit];
    const selected = faces(app.scene, participating(app.scene).map(object => object.id));
    return selected.some(item => item.objectId === hit.objectId && item.faceIndex === hit.faceIndex)
      ? selected : [hit];
  }

  const field = { vertex: 'vertices', edge: 'edges', face: 'faces' };
  const selectionCount = () => participating(app.scene).reduce((count, object) => count +
    (app.scene.componentSelection.byObject[object.id]?.[field[app.scene.componentSelection.mode]]?.length || 0), 0);
  function actionReason(action) {
    const mode = app.scene.componentSelection.mode;
    if (action === 'loop' && mode === 'vertex') return 'Loop: select edges or faces';
    if (action === 'ring' && mode !== 'edge') return 'Ring: select edges';
    return selectionCount() ? '' : 'Select components first';
  }
  return { pointerDown, pointerMove, pointerUp, keyDown, hover, click, framePoints,
    render: () => ({ componentSelection: app.scene.componentSelection,
      participants: participating(app.scene).map(object => object.id) }),
    materialTargets, inspector: false, toolbox: 'modeling', selectionNoun: null,
    componentMode: () => app.scene.componentSelection.mode,
    selectionCount, actionReason,
    allowsVerb: () => false, gizmoTool: () => transform.active ? 'select' : tool,
    gizmoPoints: () => selectedPoints(app.scene),
    modalActive: () => Boolean(transform.active), menuActive: () => Boolean(document.querySelector('.component-delete-menu')),
    cancelInteraction, leave: cancelInteraction, navigationStart: () => transform.pauseNavigation(),
    navigationEnd: event => transform.resumeNavigation({ x: event.clientX, y: event.clientY, ctrlKey: event.ctrlKey }),
    transformFeedback: () => transform.active && { world: transform.active.center,
      text: transform.active.feedback || `${transform.active.kind} · move mouse or type` },
    idleStatus };
}
