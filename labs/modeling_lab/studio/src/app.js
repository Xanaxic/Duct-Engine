// App core: state, history, render loop, and the small API every other module uses.
import * as THREE from 'three';
import { clone, bounds } from './geo/mesh.js';
import { History, emptyState, selectionCenter, selectionPoints, csel, editObjects } from './doc.js';
import { Renderer } from './view/renderer.js';
import { CameraRig } from './view/camera.js';
import { Picker } from './view/pick.js';
import { Draw } from './view/draw.js';
import { Gizmo } from './view/gizmo.js';
import { Tools } from './tools/controller.js';
import { renderInspector, renderOutliner, renderStats, renderToolbox } from './ui/panels.js';
import { renderOpPanel, renderStatus, toast } from './ui/chrome.js';
import { icon } from './icons.js';
import { OBJECT_ACTIONS } from './tools/objectops.js';

export class App {
  constructor() {
    this.state = emptyState();
    this.state.view = { snap: true, grid: 0.16, space: 'world', xray: false, wire: false, tris: false, isolate: null, ghost: false, player: false };
    this.previewState = null;
    this.history = new History();
    this.r = new Renderer(document.querySelector('#gl'));
    this.rig = new CameraRig(this.r.camera);
    this.pick = new Picker(this);
    this.draw = new Draw(this);
    this.gizmo = new Gizmo(this);
    this.tools = new Tools(this);
    this.hover = null;
    this.hoverExtra = null;
    this.toolPreview = null;
    this.readout = null;
    this.mouse = { x: 0, y: 0, inView: false };
    this.filter = '';
    this.msg = null;
    this.dirty = { scene: true, ui: true, overlay: true };
    this.savedJson = JSON.stringify(this.state.objects);
    this.resize();
    new ResizeObserver(() => this.resize()).observe(document.querySelector('#viewport'));
    let last = performance.now();
    const tick = now => {
      const dt = Math.min(0.05, (now - last) / 1000); last = now;
      if (this.rig.update(dt)) this.dirty.overlay = true;
      this.frame();
      requestAnimationFrame(tick);
    };
    requestAnimationFrame(tick);
  }

  resize() {
    const el = document.querySelector('#viewport');
    this.r.resize(Math.max(1, el.clientWidth), Math.max(1, el.clientHeight));
    this.dirty.overlay = true;
  }

  // ----- state changes -----
  commit(before, after, name) {
    this.state = after;
    if (this.history.push(before, after, name)) this.msg = null;
    this.changed();
  }

  // Selection-only changes collapse into one step while they are consecutive (D64).
  commitSelection(before, after) {
    const top = this.history.top;
    if (top && top.name === 'Select' && this.history.at === this.history.stack.length && top.after && JSON.stringify(top.after.objects) === JSON.stringify(after.objects)) {
      this.state = after; this.history.amend(after); this.changed(); return;
    }
    this.commit(before, after, 'Select');
  }

  setPreview(state) { this.previewState = state; this.dirty.scene = true; this.dirty.overlay = true; }
  changed() { this.dirty.scene = this.dirty.ui = this.dirty.overlay = true; }
  changedOverlay() { this.dirty.overlay = true; this.dirty.ui = true; }
  renderOpPanel() { this.dirty.ui = true; }
  lockLast() { this.tools.last = null; document.querySelector('#op-panel').classList.add('hidden'); }

  undo() {
    if (this.tools.modal) return;
    const r = this.history.undo();
    if (!r) { this.flash('Nothing to undo'); return; }
    const view = this.state.view;
    this.state = r.state; this.state.view = view;
    this.tools.last = null;
    toast(`<span class="k">Undo</span> ${r.name}`);
    this.changed();
  }

  redo() {
    if (this.tools.modal) return;
    const r = this.history.redo();
    if (!r) { this.flash('Nothing to redo'); return; }
    const view = this.state.view;
    this.state = r.state; this.state.view = view;
    this.tools.last = null;
    toast(`<span class="k">Redo</span> ${r.name}`);
    this.changed();
  }

  flash(text) { this.msg = text; this.warnMsg = true; clearTimeout(this.msgTimer); this.msgTimer = setTimeout(() => { this.msg = null; this.warnMsg = false; this.dirty.ui = true; }, 2600); this.dirty.ui = true; }

  // ----- queries used by tools / UI -----
  selectionWorldCenter(st = this.state) { return selectionCenter(st); }
  selectionScreenCenter() { const c = selectionCenter(this.state); if (!c) return null; const s = this.pick.screen(c); return { x: s.x, y: s.y }; }
  selectionScreenRect() {
    const pts = selectionPoints(this.state).map(p => this.pick.screen(p)).filter(s => s.front);
    if (!pts.length) return null;
    return { left: Math.min(...pts.map(p => p.x)) - 6, right: Math.max(...pts.map(p => p.x)) + 6, top: Math.min(...pts.map(p => p.y)) - 6, bottom: Math.max(...pts.map(p => p.y)) + 6 };
  }

  actionReason(id) {
    const st = this.state;
    if (this.tools.def(id)) return this.tools.reason(id);
    if (OBJECT_ACTIONS[id]) return st.level === 'object' ? OBJECT_ACTIONS[id].reason(st) : 'Works in Object mode (Tab)';
    if (id === 'duplicate') return st.level === 'object' ? (st.sel.length ? '' : 'Select an object') : 'Works in Object mode (Tab)';
    if (id === 'separate') return editObjects(st).some(o => csel(st, o.id).faces.length) ? '' : 'Select faces to separate';
    const count = editObjects(st).reduce((n, o) => { const s = csel(st, o.id); return n + s.verts.length + s.edges.length + s.faces.length; }, 0);
    if (id === 'all') return '';
    if (id === 'ring' && st.comp !== 'edge') return 'Ring works on edges (2)';
    if (id === 'loop' && st.comp === 'vert') return 'Loop works on edges or faces';
    if (['loop', 'ring', 'linked', 'grow', 'shrink', 'delete', 'dissolve'].includes(id) && !count) return 'Select something first';
    if (id === 'dissolve' && st.comp !== 'edge') return 'Dissolve works on edges (2)';
    return '';
  }

  statusHints() {
    const t = this.tools.t, m = this.tools.transform.m, st = this.state;
    if (this.msg) return [this.msg];
    if (m) return [{ verb: { move: 'Move', rotate: 'Rotate', scale: 'Scale' }[m.kind] }, { k: 'X Y Z', t: 'axis' }, { k: '0-9', t: 'value' }, { k: 'Ctrl', t: 'snap' }, { k: 'Click', t: 'confirm' }, { k: 'Esc', t: 'cancel' }];
    if (t) {
      const hint = t.d.hint ? t.d.hint(t.phase) : (t.id === 'loopcut' ? (t.locked ? 'Move to slide · click to finish' : 'Hover an edge · wheel for cuts · click') : 'Move to adjust · click to finish');
      const extra = t.d.params?.some(p => p.wheel) ? [{ k: 'Wheel', t: t.d.params.find(p => p.wheel).label.toLowerCase() }] : [];
      return [{ verb: t.d.name }, this.hint || hint, ...extra, { k: 'Tab', t: 'next field' }, { k: 'Esc', t: 'cancel' }];
    }
    if (st.level === 'edit') return [{ verb: 'Edit' }, { k: '1 2 3', t: 'vertex / edge / face' }, { k: 'Alt+Click', t: 'loop' }, { k: 'E', t: 'extrude' }, { k: 'Ctrl+R', t: 'loop cut' }, { k: 'G', t: 'move' }, { k: 'Tab', t: 'object mode' }];
    if (!st.objects.length) return [{ verb: 'Ready' }, { k: 'B', t: 'block out a room' }, { k: 'MMB', t: 'orbit' }, { k: 'RMB+WASD', t: 'fly' }, { k: '?', t: 'all shortcuts' }];
    return [{ verb: 'Object' }, { k: 'Click', t: 'select' }, { k: 'G R S', t: 'move / rotate / scale' }, { k: 'H', t: 'hollow' }, { k: 'O', t: 'opening' }, { k: 'Tab', t: 'edit mode' }];
  }

  // ----- per-frame -----
  frame() {
    if (this.dirty.scene) { this.draw.rebuild(); this.dirty.scene = false; this.dirty.overlay = true; }
    if (this.dirty.ui) { this.renderUI(); this.dirty.ui = false; }
    this.draw.drawHover();
    this.gizmo.sync();
    this.renderOverlay();
    this.r.render(true);
  }

  renderUI() {
    const st = this.state;
    renderToolbox(this); renderOutliner(this); renderInspector(this); renderStats(this); renderStatus(this); renderOpPanel(this);
    document.querySelectorAll('#level-seg button').forEach(b => b.classList.toggle('on', b.dataset.level === st.level));
    document.querySelectorAll('#comp-seg button').forEach(b => b.classList.toggle('on', b.dataset.comp === st.comp));
    document.querySelector('#comp-seg').classList.toggle('disabled', st.level !== 'edit');
    document.querySelectorAll('#rail [data-tool]').forEach(b => b.classList.toggle('on', b.dataset.tool === this.tools.tool));
    document.querySelector('#snap-btn').classList.toggle('on', st.view.snap);
    document.querySelector('#grid-label').textContent = `${Math.round(st.view.grid * 100)} cm`;
    document.querySelector('#space-label').textContent = st.view.space === 'world' ? 'World' : 'Local';
    document.querySelector('#xray-btn').classList.toggle('on', st.view.xray);
    document.querySelector('#player-btn').classList.toggle('on', st.view.player);
    document.querySelector('#wire-btn').classList.toggle('on', st.view.wire);
    document.querySelector('#tris-btn').classList.toggle('on', st.view.tris);
    renderModebarInfo(this);
    document.querySelector('#focus-btn').classList.toggle('on', Boolean(st.view.isolate));
    document.querySelector('#dirty').classList.toggle('hidden', JSON.stringify(st.objects) === this.savedJson);
    const iso = st.view.isolate ? ` · <span class="edit">Isolated</span>` : '';
    document.querySelector('#hud-tl').innerHTML = `<div class="mode">${st.level === 'edit' ? '<span class="edit">EDIT</span>' : 'OBJECT'}${iso}</div>
      <div class="sub">Perspective · ${st.view.xray ? 'X-Ray' : 'Solid'}${st.view.snap ? ` · Snap ${Math.round(st.view.grid * 100)} cm` : ''}</div>`;
  }

  renderOverlay() {
    if (!this.dirty.overlay && !this.tools.modal && !this.readout) return;
    this.dirty.overlay = false;
    const el = document.querySelector('#overlay');
    const rect = this.r.canvas.getBoundingClientRect();
    const parts = [];
    const t = this.tools.t;
    const dims = t?.d.dims?.(t) || [];
    for (const d of dims) {
      const s = this.pick.screen(d.at);
      if (s.front) parts.push(`<div class="dim" style="left:${s.x - rect.left}px;top:${s.y - rect.top}px;${d.hot ? 'border-color:#fff;color:#fff' : ''}">${d.text}${d.hot && t.typed[t.d.params[t.field]?.key] !== undefined ? '▍' : ''}</div>`);
    }
    const pl = this.state.view.player && this.draw.playerLabel;
    if (pl) { const s = this.pick.screen(pl.at); if (s.front) parts.push(`<div class="dim" style="left:${s.x - rect.left}px;top:${s.y - rect.top}px;border-color:#3d8fd6;color:#cfe6ff">${pl.text}</div>`); }
    const label = t?.d.label?.(t);
    const readout = this.readout || label || (t && t.d.params?.length && !t.d.dims ? paramReadout(t) : null);
    if (readout && this.mouse.inView) parts.push(`<div class="readout" style="left:${this.mouse.x - rect.left}px;top:${this.mouse.y - rect.top}px">${readout}</div>`);
    el.innerHTML = parts.join('');
    renderAxes(this);
  }
}

function paramReadout(t) {
  return t.d.params.filter(p => !p.options).map((p, i) => {
    const v = t.p[p.key];
    const typed = t.typed[p.key];
    const txt = typeof v === 'number' ? (p.int ? String(v) : v.toFixed(3)) : v;
    return `${i === t.field ? '<b>' : ''}${p.label} ${typed !== undefined ? `<span class="typed">${typed}▍</span>` : txt}${p.unit ? ' ' + p.unit : ''}${i === t.field ? '</b>' : ''}`;
  }).join(' · ');
}

// Axis widget: small orientation indicator, click an axis to look along it.
function renderAxes(app) {
  const el = document.querySelector('#axes');
  const cam = app.r.camera;
  const q = cam.quaternion.clone().invert();
  const axes = [['x', '#e35b52', [1, 0, 0]], ['y', '#7cc244', [0, 1, 0]], ['z', '#4e8fe6', [0, 0, 1]]].map(([n, c, v]) => {
    const p = new THREE.Vector3(...v).applyQuaternion(q);
    return { n, c, x: 32 + p.x * 22, y: 32 - p.y * 22, z: p.z };
  }).sort((a, b) => a.z - b.z);
  el.innerHTML = `<svg width="64" height="64" viewBox="0 0 64 64">${axes.map(a => `<line x1="32" y1="32" x2="${a.x}" y2="${a.y}" stroke="${a.c}" stroke-width="2" opacity="${a.z < -0.2 ? .45 : 1}"/>
    <circle cx="${a.x}" cy="${a.y}" r="7" fill="${a.c}" opacity="${a.z < -0.2 ? .45 : 1}" data-axis="${a.n}" style="pointer-events:auto;cursor:pointer"/>
    <text x="${a.x}" y="${a.y + 3.5}" text-anchor="middle" font-size="9" font-weight="700" fill="#111" pointer-events="none">${a.n.toUpperCase()}</text>`).join('')}</svg>`;
}

void clone; void bounds; void icon;

// Mode bar readout: what is selected, where it is, how big — the numbers a level designer checks constantly.
function renderModebarInfo(app) {
  const st = app.state, el = document.querySelector('#mb-info');
  const objs = st.objects.filter(o => st.sel.includes(o.id));
  if (!objs.length) { el.innerHTML = `<span>${st.objects.length} objects in scene</span>`; return; }
  const pts = selectionPoints(st);
  const b = pts.length ? bounds(pts) : null;
  const f = n => n.toFixed(2);
  const size = b ? `<span>Size <span class="mono"><span class="ax-x">${f(b.size[0])}</span> × <span class="ax-y">${f(b.size[1])}</span> × <span class="ax-z">${f(b.size[2])}</span> m</span></span>` : '';
  const at = b ? `<span>Center <span class="mono">${f(b.center[0])}, ${f(b.center[1])}, ${f(b.center[2])}</span></span>` : '';
  let what;
  if (st.level === 'edit') {
    const c = editObjects(st).reduce((a, o) => { const s = csel(st, o.id); a.v += s.verts.length; a.e += s.edges.length; a.f += s.faces.length; return a; }, { v: 0, e: 0, f: 0 });
    what = `<b>${{ vert: `${c.v} vert`, edge: `${c.e} edge`, face: `${c.f} face` }[st.comp]}${(st.comp === 'vert' ? c.v : st.comp === 'edge' ? c.e : c.f) === 1 ? '' : 's'}</b><span>on ${objs.length === 1 ? objs[0].name : `${objs.length} objects`}</span>`;
  } else what = `<b>${objs.length === 1 ? objs[0].name : `${objs.length} objects`}</b>`;
  el.innerHTML = `${what}${size}${at}`;
}
