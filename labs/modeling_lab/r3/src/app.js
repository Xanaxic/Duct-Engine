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
import { installIcons } from './icon-view.js';
import { renderOverlay, updateOverlay } from './overlay.js';
import { Arrange } from './arrange.js';
import { installInspectorInput } from './inspector-input.js';

class ModelingApp {
  constructor() {
    installIcons();
    this.scene = emptyScene();
    this.preview = null;
    this.history = new History();
    this.level = 'object';
    this.snap = true;
    this.snapSize = 0.16;
    this.tris = false;
    this.hover = null;
    this.idleStatus = 'Ready · Q select · W move · E rotate · R scale · B H O verbs · / focus · F frame';
    this.status = this.idleStatus;
    this.lastOperation = null;
    this.completedHollow = null;
    this.operationRecords = new Map();
    this.statusTimer = null;
    this.savedObjects = JSON.stringify(this.scene.objects);
    this.hierarchyFilter = '';
    this.view = new Viewport(document.querySelector('#view-body'));
    this.verb = new VerbController(this);
    this.arrange = new Arrange(this);
    this.view.onBeforeDraw = () => this.arrange.gizmo.updateScale();
    this.view.onDraw = () => this.updateOverlay();
    for (const button of document.querySelectorAll(
      '[data-menu], [data-shell], [data-window], [data-workspace]:not([data-workspace="scene"]), ' +
      '[data-tray]:not([data-tray="assets"]), ' +
      '#new-scene, #open-snapshot, #save-btn, #review-open, #help-menu, #play-btn, ' +
      '#collapse-tools, #toolbox-toggle, #reset-view, #tray-toggle, #axis-widget, ' +
      '#perspective-menu, #lit-menu, #overlays-btn, #camera-menu, ' +
      '#xray-btn, #player-btn, #player-menu, .layout-single, .view-transport button, ' +
      '.hierarchy-subtabs button:not(.active), #pivot-btn')) {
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
    for (const [tool, key] of [['select', 'Q'], ['move', 'W'], ['rotate', 'E'], ['scale', 'R']]) {
      document.querySelector(`[data-rail="${tool}"]`).title = `${tool[0].toUpperCase()}${tool.slice(1)} (${key})`;
    }
    document.querySelector('#focus-btn').title = 'Focus (/)';
    document.querySelector('#focus-menu').title = 'Focus effect';
    document.querySelector('.status-meta').textContent = 'R3 prototype';
    renderMaterials();
    installInput(this);
    installInspectorInput(this);
    this.refresh();
    window.__r3Read = () => clone({ scene: this.scene, historyPosition: this.history.position,
      historyLength: this.history.entries.length, level: this.level, status: this.status,
      activeVerb: this.verb.active?.def.id || null, snap: this.snap, snapSize: this.snapSize, tris: this.tris,
      completedHollow: Boolean(this.completedHollow), overlay: this.overlay,
      tool: this.arrange.tool, space: this.arrange.space,
      dragging: this.arrange.drag?.hit || null,
      hoverFaceCount: this.view.content.children.filter(child => child.userData.role === 'face-hover').length,
      focus: { active: Boolean(this.arrange.focusIds), mode: this.arrange.focusMode,
        ids: this.arrange.focusIds }, gizmo: this.arrange.gizmo.read(),
      historyNames: this.history.entries.map(entry => entry.name),
      camera: { view: this.view.camera.matrixWorldInverse.toArray(),
        projection: this.view.camera.projectionMatrix.toArray(),
        canvas: { width: this.view.canvas.clientWidth, height: this.view.canvas.clientHeight },
        position: this.view.camera.position.toArray(), target: this.view.target.toArray() },
      lastOperation: this.lastOperation && { id: this.lastOperation.def.id,
        params: this.lastOperation.params, readOnly: this.lastOperation.readOnly } });
  }

  setStatus(message) {
    clearTimeout(this.statusTimer);
    this.statusTimer = null;
    this.status = message;
    renderStatusbar(this);
  }

  flashStatus(message) {
    const previous = this.statusTimer ? this.flashPrevious : this.status;
    this.flashPrevious = previous;
    this.setStatus(message);
    this.statusTimer = setTimeout(() => {
      if (this.status === message) this.setStatus(previous);
    }, 3000);
  }

  verbReason(id) {
    if (this.level !== verbs[id].level) return `${verbs[id].name}: switch to ${verbs[id].level} mode`;
    const reason = verbs[id].unavailable({ scene: this.scene });
    return id === 'opening' && reason ? 'Opening: select an object with a wall' : reason;
  }

  freezeLastOperation() {
    this.finishCompletedHollow();
    if (this.lastOperation) this.lastOperation.readOnly = true;
  }

  finishCompletedHollow() {
    if (!this.completedHollow) return;
    this.completedHollow = null;
    this.setStatus(this.idleStatus);
    this.renderOverlay();
  }

  refresh(preserveOperation = false) {
    document.querySelector('#dirty-dot').classList.toggle('hidden',
      JSON.stringify(this.scene.objects) === this.savedObjects);
    const eye = this.view.camera.position;
    const camera = document.querySelector('#camera-readout');
    camera.innerHTML = `${this.view.canvas.clientWidth} × ${this.view.canvas.clientHeight}<br>` +
      `Camera (${eye.x.toFixed(1)}, ${eye.y.toFixed(1)}, ${eye.z.toFixed(1)})<br>` +
      `FOV ${this.view.camera.fov.toFixed(1)}°`;
    renderToolbox(this);
    if (!preserveOperation) renderLastOperation(this);
    renderTopbar(this);
    renderStatusbar(this);
    renderHierarchy(this);
    renderInspector(this);
    this.redrawScene();
    this.renderOverlay();
  }

  redrawScene() {
    this.view.show(this.preview || this.scene, { hover: this.hover, tris: this.tris, level: this.level,
      focus: this.arrange.focusIds && { ids: this.arrange.focusIds, mode: this.arrange.focusMode },
      innerLines: this.verb.active?.def.id === 'hollow' ? this.scene.selectedObjectIds :
        this.completedHollow?.ctx.before.selectedObjectIds || [],
      hollowPreview: this.verb.active?.def.id === 'hollow' ? this.scene.selectedObjectIds : [] });
    this.arrange.gizmo.update(this.preview || this.scene,
      this.level === 'object' && !this.verb.active ? this.arrange.tool : 'select', this.arrange.space);
    this.view.draw();
  }

  renderOverlay() { renderOverlay(this); }
  updateOverlay() { updateOverlay(this); }

  handleHit(x, y) {
    if (!this.completedHollow || !this.handle) return false;
    const rect = this.view.canvas.getBoundingClientRect();
    return Math.hypot(x - rect.left - this.handle.screen.x, y - rect.top - this.handle.screen.y) <= 10;
  }

  changeSelection(update) {
    const before = clone(this.scene);
    update(this.scene);
    this.freezeLastOperation();
    this.history.push(before, this.scene, 'selection', 'Select');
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
    if (this.level === 'object') { this.arrange.selectAll(); return; }
    this.changeSelection(scene => {
      scene.selectedFaces = scene.objects.filter(object => scene.selectedObjectIds.includes(object.id))
        .flatMap(object => object.mesh.faces.map((_, faceIndex) => ({ objectId: object.id, faceIndex })));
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
    this.history.push(before, this.scene, 'material', 'Material');
    this.setStatus(`${name} applied`);
    this.refresh();
  }

  undo() {
    this.finishCompletedHollow();
    const name = this.history.entries[this.history.position - 1]?.name;
    const previous = this.history.undo();
    if (!previous) return;
    this.scene = previous;
    this.arrange.reconcileFocus();
    this.restoreOperation();
    this.setStatus(this.idleStatus);
    this.flashStatus(`Undo: ${name}`);
    this.refresh();
  }

  redo() {
    this.finishCompletedHollow();
    const name = this.history.entries[this.history.position]?.name;
    const next = this.history.redo();
    if (!next) return;
    this.scene = next;
    this.arrange.reconcileFocus();
    this.restoreOperation();
    this.setStatus(this.idleStatus);
    this.flashStatus(`Redo: ${name}`);
    this.refresh();
  }

  restoreOperation() {
    const position = this.history.position;
    this.lastOperation = this.history.entries[position - 1]?.kind === 'verb'
      ? this.operationRecords.get(position) || null : null;
    if (this.lastOperation) this.lastOperation.readOnly = false;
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
