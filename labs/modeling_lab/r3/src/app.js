import { clone, emptyScene } from './mesh.js';
import { History } from './history.js';
import { VerbController, verbs } from './verb.js';
import { Viewport } from './render.js';
import { installInput } from './input.js';
import { renderToolbox } from './ui/toolbox.js';
import { renderLastOperation } from './ui/last-operation.js';
import { renderTopbar } from './ui/topbar.js';
import { renderStatusbar } from './ui/statusbar.js';
import { renderHierarchy } from './ui/hierarchy.js';
import { renderInspector } from './ui/inspector.js';
import { renderMaterials } from './ui/materials.js';
import { validateMesh } from './validate.js';
import { openingOutline } from './verbs/opening.js';
import { installIcons } from './icon-view.js';

class ModelingApp {
  constructor() {
    installIcons();
    this.scene = emptyScene();
    this.preview = null;
    this.history = new History();
    this.level = 'object';
    this.snap = true;
    this.tris = false;
    this.hover = null;
    this.status = 'Ready · B Block · F frame · RMB fly';
    this.lastOperation = null;
    this.hierarchyFilter = '';
    this.view = new Viewport(document.querySelector('#view-body'));
    this.verb = new VerbController(this);
    for (const button of document.querySelectorAll(
      '[data-menu], [data-shell], [data-window], [data-workspace]:not([data-workspace="scene"]), ' +
      '[data-tray]:not([data-tray="assets"]), [data-rail]:not([data-rail="select"]), ' +
      '#new-scene, #open-snapshot, #save-btn, #review-open, #help-menu, #play-btn, ' +
      '#collapse-tools, #toolbox-toggle, #reset-view, #tray-toggle, #axis-widget, ' +
      '#perspective-menu, #lit-menu, #overlays-btn, #camera-menu, #focus-btn, #focus-menu, ' +
      '#xray-btn, #player-btn, #player-menu, .layout-single, .view-transport button, ' +
      '.hierarchy-subtabs button:not(.active), #space-btn, #pivot-btn, #snap-size')) {
      if (button.tagName === 'SELECT' || button.tagName === 'INPUT') button.disabled = true;
      else button.setAttribute('aria-disabled', 'true');
      button.title = 'Not in R3';
    }
    for (const button of document.querySelectorAll('[data-component]:not([data-component="face"])')) {
      button.disabled = true;
    }
    document.querySelector('#snap-btn').title = 'Toggle snap';
    document.querySelector('#tris-btn').title = 'Toggle triangles';
    document.querySelector('#undo-btn').title = 'Undo';
    document.querySelector('#redo-btn').title = 'Redo';
    document.querySelector('[data-rail="select"]').title = 'Select';
    document.querySelector('.status-meta').textContent = 'R3 prototype';
    renderMaterials();
    installInput(this);
    this.refresh();
    window.__r3Read = () => clone({ scene: this.scene, historyPosition: this.history.position,
      historyLength: this.history.entries.length, level: this.level, status: this.status,
      activeVerb: this.verb.active?.def.id || null, snap: this.snap, tris: this.tris,
      camera: { view: this.view.camera.matrixWorldInverse.toArray(),
        projection: this.view.camera.projectionMatrix.toArray(),
        canvas: { width: this.view.canvas.clientWidth, height: this.view.canvas.clientHeight } },
      lastOperation: this.lastOperation && { id: this.lastOperation.def.id,
        params: this.lastOperation.params, readOnly: this.lastOperation.readOnly } });
  }

  setStatus(message) {
    this.status = message;
    renderStatusbar(this);
  }

  verbReason(id) {
    if (this.level !== verbs[id].level) return 'Not in R3';
    return verbs[id].unavailable({ scene: this.scene });
  }

  freezeLastOperation() {
    if (this.lastOperation) this.lastOperation.readOnly = true;
  }

  refresh(preserveOperation = false) {
    renderToolbox(this);
    if (!preserveOperation) renderLastOperation(this);
    renderTopbar(this);
    renderStatusbar(this);
    renderHierarchy(this);
    renderInspector(this);
    this.view.show(this.preview || this.scene, { hover: this.hover, tris: this.tris,
      innerLines: this.verb.active?.def.id === 'hollow' ||
        this.lastOperation?.def.id === 'hollow' && !this.lastOperation.readOnly });
    this.renderOverlay();
  }

  renderOverlay() {
    const host = document.querySelector('#view-overlay');
    const ctx = this.verb.active;
    this.view.canvas.style.cursor = ctx?.def.id === 'block' ? 'crosshair' : 'default';
    if (!ctx) { host.replaceChildren(); return; }
    const marks = [];
    const label = (point, content, className = 'dimension-label') => {
      const screen = this.view.project(point);
      marks.push(`<span class="${className}" style="left:${screen.x}px;top:${screen.y}px">${content}</span>`);
    };
    if (ctx.def.id === 'block') {
      if (ctx.phase === 'ready' && ctx.cursor) label(ctx.cursor, '+', 'snap-crosshair');
      if (ctx.start && ctx.phase === 'base') {
        const [x, y] = ctx.start;
        label([x + ctx.params.width / 2, y, 0], `${Math.abs(ctx.params.width).toFixed(2)} m`);
        label([x + ctx.params.width, y + ctx.params.depth / 2, 0],
          `${Math.abs(ctx.params.depth).toFixed(2)} m`);
      }
      if (ctx.start && ctx.phase === 'height') {
        label([ctx.start[0] + ctx.params.width, ctx.start[1] + ctx.params.depth,
          ctx.params.height], `${ctx.params.height.toFixed(2)} m`);
      }
    }
    if (ctx.def.id === 'opening' && ctx.cursorScreen && ctx.phase !== 'hover') {
      const points = openingOutline(ctx).map(point => this.view.project(point));
      if (points.length === 4) marks.push(`<svg class="opening-outline" viewBox="0 0
        ${this.view.host.clientWidth} ${this.view.host.clientHeight}" preserveAspectRatio="none">
        <polygon points="${points.map(point => `${point.x},${point.y}`).join(' ')}" /></svg>`);
      const rect = this.view.canvas.getBoundingClientRect();
      marks.push(`<span class="dimension-label" style="left:${ctx.cursorScreen[0] - rect.left}px;
        top:${ctx.cursorScreen[1] - rect.top - 24}px">${ctx.params.width.toFixed(2)} ×
        ${ctx.params.height.toFixed(2)} m</span>`);
    }
    host.innerHTML = marks.join('');
  }

  changeSelection(update) {
    const before = clone(this.scene);
    update(this.scene);
    this.freezeLastOperation();
    this.history.push(before, this.scene, 'selection');
    this.setStatus(`${this.scene.selectedObjectIds.length} objects selected`);
    this.refresh();
  }

  selectObject(id, shift = false) {
    this.changeSelection(scene => {
      if (!id) scene.selectedObjectIds = [];
      else if (shift) {
        scene.selectedObjectIds = scene.selectedObjectIds.includes(id)
          ? scene.selectedObjectIds.filter(item => item !== id) : [...scene.selectedObjectIds, id];
      } else scene.selectedObjectIds = [id];
      scene.selectedFaces = [];
      scene.primaryId = scene.selectedObjectIds.at(-1) || null;
    });
  }

  selectFace(hit, shift = false) {
    this.changeSelection(scene => {
      const key = item => `${item.objectId}:${item.faceIndex}`;
      const current = scene.selectedFaces;
      const exists = hit && current.some(item => key(item) === key(hit));
      scene.selectedFaces = !hit ? [] : shift
        ? exists ? current.filter(item => key(item) !== key(hit))
          : [...current, { objectId: hit.objectId, faceIndex: hit.faceIndex }]
        : [{ objectId: hit.objectId, faceIndex: hit.faceIndex }];
      if (hit && !scene.selectedObjectIds.includes(hit.objectId)) scene.selectedObjectIds.push(hit.objectId);
      if (hit) scene.primaryId = hit.objectId;
    });
  }

  selectAll() {
    this.changeSelection(scene => {
      if (this.level === 'object') {
        scene.selectedObjectIds = scene.objects.map(object => object.id);
        scene.primaryId = scene.selectedObjectIds.at(-1) || null;
      } else {
        scene.selectedFaces = scene.objects.filter(object => scene.selectedObjectIds.includes(object.id))
          .flatMap(object => object.mesh.faces.map((_, faceIndex) => ({ objectId: object.id, faceIndex })));
      }
    });
  }

  applyMaterial(name, hit) {
    if (!hit) return;
    const before = clone(this.scene);
    const selectedHit = this.scene.selectedFaces.some(item => item.objectId === hit.objectId &&
      item.faceIndex === hit.faceIndex);
    const targets = selectedHit ? this.scene.selectedFaces : [hit];
    for (const target of targets) {
      const object = this.scene.objects.find(item => item.id === target.objectId);
      if (object) object.mesh.faces[target.faceIndex].material = name;
    }
    for (const object of this.scene.objects.filter(item => targets.some(target => target.objectId === item.id))) {
      const reason = validateMesh(object.mesh, object.mesh.faces.length !== 1);
      if (reason) { this.scene = before; this.setStatus(`Material: ${reason}`); this.refresh(); return; }
    }
    this.freezeLastOperation();
    this.history.push(before, this.scene, 'material');
    this.setStatus(`${name} applied`);
    this.refresh();
  }

  undo() {
    const previous = this.history.undo();
    if (!previous) return;
    this.scene = previous;
    this.freezeLastOperation();
    this.setStatus('Undo');
    this.refresh();
  }

  redo() {
    const next = this.history.redo();
    if (!next) return;
    this.scene = next;
    this.freezeLastOperation();
    this.setStatus('Redo');
    this.refresh();
  }

  toggleMode(level) {
    if (this.verb.active || this.level === level) return;
    this.freezeLastOperation();
    this.level = level;
    if (level === 'object') this.scene.selectedFaces = [];
    this.setStatus(level === 'object' ? 'Object mode' : 'Modeling · Face selection');
    this.refresh();
  }
}

new ModelingApp();
