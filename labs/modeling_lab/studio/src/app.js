// App core: state, history, render loop, and the small API every other module uses.
import * as THREE from 'three';
import { clone, bounds } from './geo/mesh.js';
import { History, emptyState, selectionCenter, selectionPoints, csel, editObjects, worldVerts } from './doc.js';
import { Renderer } from './view/renderer.js';
import { CameraRig } from './view/camera.js';
import { Picker } from './view/pick.js';
import { Draw } from './view/draw.js';
import { Gizmo } from './view/gizmo.js';
import { Tools } from './tools/controller.js';
import { BRUSH_LABEL, fmtBrush } from './tools/draw-tools.js';
import { renderInspector, renderOutliner, renderStats, renderToolbox } from './ui/panels.js';
import { escapeHtml, openMenu, renderOpPanel, renderStatus, toast } from './ui/chrome.js';
import { commandReason } from './commands/registry.js';
import { openCommandMenu } from './commands/menus.js';
import { OBJECT_ACTIONS } from './tools/objectops.js';
import { triangulate } from './geo/triangulate.js';

export const DEFAULT_VIEW = {
  snap: true, grid: 0.16, snapTo: 'grid', space: 'world', pivot: 'median', soft: false, softRadius: 1,
  shade: 'solid', xray: false, tris: false, player: false, stats: true, gridOn: true, edges: true,
  isolate: null, ghost: false,
};

export class App {
  constructor() {
    this.state = emptyState();
    this.state.view = { ...DEFAULT_VIEW };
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
    this.toolLine = null;
    this.brushRing = null;
    this.readout = null;
    this.pivotEdit = false;
    this.cursor = [0, 0, 0]; // 3D cursor (Origin > to cursor, spawn point)
    this.mouse = { x: 0, y: 0, inView: false };
    this.filter = '';
    this.msg = null;
    this.docName = 'Blockout_Level';
    this.fileHandle = null;
    this.onCommit = null;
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
    if (!after.view) after.view = this.state.view;
    // Hotspot is invisible in clay shading: show the textures so the result is visible right away.
    if (name === 'Hotspot' && after.view.shade === 'solid') { after.view.shade = 'material'; setTimeout(() => toast('Switched to <span class="k">Material</span> view to show the trim sheet'), 900); }
    this.state = after;
    if (this.history.push(before, after, name)) this.msg = null;
    this.onCommit?.();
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
  // Fast path while sculpting: rebuild only the painted object's buffers, not the whole scene.
  sculptUpdate(state, id) { this.previewState = state; this.sculptDirty = id; this.dirty.overlay = true; }
  changed() { this.dirty.scene = this.dirty.ui = this.dirty.overlay = true; }
  changedOverlay() { this.dirty.overlay = true; this.dirty.ui = true; }
  renderOpPanel() { this.dirty.ui = true; }
  lockLast() { this.tools.last = null; document.querySelector('#op-panel').classList.add('hidden'); }
  markSaved() { this.savedJson = JSON.stringify(this.state.objects); this.dirty.ui = true; }
  isDirty() { return JSON.stringify(this.state.objects) !== this.savedJson; }

  undo() {
    if (this.tools.modal) return;
    const r = this.history.undo();
    if (!r) { this.flash('Nothing to undo'); return; }
    const view = this.state.view;
    this.state = r.state; this.state.view = view;
    this.tools.last = null;
    toast(`<span class="k">Undo</span> ${escapeHtml(r.name)}`);
    this.onCommit?.();
    this.changed();
  }

  redo() {
    if (this.tools.modal) return;
    const r = this.history.redo();
    if (!r) { this.flash('Nothing to redo'); return; }
    const view = this.state.view;
    this.state = r.state; this.state.view = view;
    this.tools.last = null;
    toast(`<span class="k">Redo</span> ${escapeHtml(r.name)}`);
    this.onCommit?.();
    this.changed();
  }

  flash(text) {
    this.msg = text; this.warnMsg = true;
    clearTimeout(this.msgTimer);
    this.msgTimer = setTimeout(() => { this.msg = null; this.warnMsg = false; this.dirty.ui = true; }, 2600);
    this.dirty.ui = true;
  }

  togglePivotEdit(on = !this.pivotEdit) {
    if (on && this.state.level !== 'object') { this.flash('Pivot editing works in Object mode'); return; }
    this.pivotEdit = on;
    if (on && this.tools.tool === 'select') this.tools.tool = 'move';
    toast(on ? '<span class="k">Edit Pivot</span> drag the gizmo to move only the origin · D again to finish' : 'Pivot editing off');
    this.changed();
  }

  // Object actions with options (Mirror, Origin): run once with defaults, then the op panel re-runs them.
  runPanelAction(id) {
    const act = OBJECT_ACTIONS[id], st = this.state;
    const why = act.reason(st);
    if (why) { this.flash(why); return false; }
    const p = Object.fromEntries((act.params || []).map(q => [q.key, q.def]));
    const ctx = { cursor: this.cursor };
    const before = clone(st);
    const next = act.run(st, p, ctx);
    this.commit(before, next, act.name);
    const d = { id, name: act.name, icon: act.icon, params: act.params, build: (_t, _st) => null };
    this.tools.last = { id, d, before, p, at: this.history.at, panelAction: (pp) => act.run(before, pp, ctx) };
    this.dirty.ui = true;
    return true;
  }

  openCommandMenu(which, ctx) { openCommandMenu(this, which, ctx); }

  // ----- queries used by tools / UI -----
  selectionWorldCenter(st = this.state) { return selectionCenter(st); }
  selectionScreenCenter() { const c = selectionCenter(this.state); if (!c) return null; const s = this.pick.screen(c); return { x: s.x, y: s.y }; }
  selectionScreenRect() {
    const pts = selectionPoints(this.state).map(p => this.pick.screen(p)).filter(s => s.front);
    if (!pts.length) return null;
    return { left: Math.min(...pts.map(p => p.x)) - 6, right: Math.max(...pts.map(p => p.x)) + 6, top: Math.min(...pts.map(p => p.y)) - 6, bottom: Math.max(...pts.map(p => p.y)) + 6 };
  }

  actionReason(id) { return commandReason(this, id); }

  statusHints() {
    const t = this.tools.t, m = this.tools.transform.m, st = this.state;
    if (this.msg) return [this.msg];
    if (m) {
      const soft = st.level === 'edit' ? [{ k: 'O', t: st.view.soft ? 'soft on · wheel radius' : 'soft selection' }] : [];
      return [{ verb: { move: 'Move', rotate: 'Rotate', scale: 'Scale' }[m.kind] + (this.pivotEdit ? ' Pivot' : '') }, { k: 'X Y Z', t: 'axis' }, { k: '0-9', t: 'value' }, { k: 'Ctrl', t: 'snap' }, ...soft, { k: 'Click', t: 'confirm' }, { k: 'Esc', t: 'cancel' }];
    }
    if (t) {
      const hint = t.d.hint ? t.d.hint(t.phase) : (t.id === 'loopcut' ? (t.locked ? 'Move to slide · click to finish' : 'Hover an edge · wheel for cuts · click') : 'Move to adjust · click to finish');
      if (t.id === 'sculpt' && t.adjust) return [{ verb: `Brush ${BRUSH_LABEL[t.adjust.kind].toLowerCase()}` }, 'Move the mouse', { k: 'Click', t: 'set' }, { k: 'Esc', t: 'cancel' }];
      if (t.id === 'sculpt') return [{ verb: `Sculpt · ${t.p.mode}` }, { k: 'Drag', t: 'paint' }, { k: 'F', t: 'radius' }, { k: 'Ctrl F', t: 'inner' }, { k: 'Shift F', t: 'strength' }, { k: '1-5', t: 'brush' }, { k: 'Shift', t: 'smooth' }, { k: 'Ctrl', t: 'invert' }, { k: 'Ctrl Z', t: 'stroke' }, { k: 'RMB', t: 'brush menu' }, { k: 'Enter', t: 'done' }];
      const extra = t.d.params?.some(p => p.wheel) ? [{ k: 'Wheel', t: t.d.params.find(p => p.wheel).label.toLowerCase() }] : [];
      return [{ verb: t.d.name }, this.hint || hint, ...extra, { k: 'Tab', t: 'next field' }, { k: 'Esc', t: 'cancel' }];
    }
    if (this.pivotEdit) return [{ verb: 'Edit Pivot' }, { k: 'Drag gizmo', t: 'move the origin only' }, { k: 'D', t: 'finish' }];
    if (st.level === 'edit') return [{ verb: 'Edit' }, { k: '1 2 3', t: 'vert / edge / face' }, { k: 'RMB', t: 'context menu' }, { k: 'Alt+Click', t: 'loop' }, { k: 'E', t: 'extrude' }, { k: 'K', t: 'knife' }, { k: 'G', t: 'move' }, { k: 'Tab', t: 'object' }];
    if (!st.objects.length) return [{ verb: 'Ready' }, { k: 'B', t: 'block out' }, { k: 'RMB', t: 'menu' }, { k: 'MMB', t: 'orbit' }, { k: 'RMB drag', t: 'fly' }, { k: '?', t: 'shortcuts' }];
    return [{ verb: 'Object' }, { k: 'Click', t: 'select' }, { k: 'RMB', t: 'context menu' }, { k: 'G R S', t: 'move / rotate / scale' }, { k: 'D', t: 'edit pivot' }, { k: 'Tab', t: 'edit mode' }];
  }

  // ----- per-frame -----
  frame() {
    if (this.dirty.scene) { this.draw.rebuild(); this.dirty.scene = false; this.sculptDirty = null; this.dirty.overlay = true; }
    else if (this.sculptDirty) { this.draw.refreshObject(this.sculptDirty); this.sculptDirty = null; }
    if (this.dirty.ui) { this.renderUI(); this.dirty.ui = false; }
    this.draw.drawHover();
    this.draw.drawBrush();
    this.gizmo.sync();
    this.renderOverlay();
    this.r.render(this.state.view.shade !== 'wire');
  }

  renderUI() {
    const st = this.state, v = st.view;
    renderToolbox(this); renderOutliner(this); renderInspector(this); renderStats(this); renderStatus(this); renderOpPanel(this);
    document.querySelectorAll('#level-seg button').forEach(b => b.classList.toggle('on', b.dataset.level === st.level));
    document.querySelectorAll('#comp-seg button').forEach(b => b.classList.toggle('on', b.dataset.comp === st.comp));
    document.querySelector('#comp-seg').classList.toggle('disabled', st.level !== 'edit');
    document.querySelectorAll('#rail [data-tool]').forEach(b => b.classList.toggle('on', b.dataset.tool === this.tools.tool));
    document.querySelectorAll('#shade-seg button').forEach(b => b.classList.toggle('on', b.dataset.shade === v.shade));
    document.querySelector('#snap-btn').classList.toggle('on', v.snap);
    document.querySelector('#snap-label').textContent = `${v.snapTo === 'vertex' ? 'Vertex' : 'Grid'} · ${v.grid < 1 ? `${Math.round(v.grid * 100)} cm` : `${v.grid} m`}`;
    document.querySelector('#soft-chip').classList.toggle('on', v.soft);
    document.querySelector('#soft-chip').classList.toggle('disabled-look', st.level !== 'edit');
    document.querySelector('#soft-label').textContent = `${v.softRadius.toFixed(2)} m`;
    document.querySelector('#space-label').textContent = v.space === 'world' ? 'Global' : 'Local';
    document.querySelector('#pivot-label').textContent = { median: 'Median', active: 'Active', origin: 'Origins', cursor: '3D Cursor' }[v.pivot];
    document.querySelector('#xray-btn').classList.toggle('on', v.xray);
    document.querySelector('#focus-btn').classList.toggle('on', Boolean(v.isolate));
    document.querySelector('#rail [data-pivot-edit]')?.classList.toggle('on', this.pivotEdit);
    document.querySelector('#dirty').classList.toggle('hidden', !this.isDirty());
    document.querySelector('#doc-name').textContent = this.docName;
    renderHud(this);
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
    // Line tools (clip / knife): the screen line being drawn, with an arrow for the kept side.
    if (this.toolLine) {
      const [a, b] = this.toolLine;
      const keep = t?.id === 'clip' ? t.p.keep : 'both';
      parts.push(`<svg class="tool-line" width="${rect.width}" height="${rect.height}"><line x1="${a.x - rect.left}" y1="${a.y - rect.top}" x2="${b.x - rect.left}" y2="${b.y - rect.top}"/>
        ${keep !== 'both' ? arrow(a, b, rect, keep) : ''}</svg>`);
    }
    // Origins (pivot dots) of selected objects, always; bigger and ringed while editing the pivot.
    if (this.state.level === 'object') {
      for (const o of this.state.objects.filter(x => this.state.sel.includes(x.id))) {
        const s = this.pick.screen(o.pos);
        if (s.front) parts.push(`<div class="origin ${this.pivotEdit ? 'edit' : ''}" style="left:${s.x - rect.left}px;top:${s.y - rect.top}px"></div>`);
      }
    }
    if (this.snapTarget) {
      const q = this.pick.screen(this.snapTarget);
      if (q.front) parts.push(`<div class="snap-mark" style="left:${q.x - rect.left}px;top:${q.y - rect.top}px"></div>`);
    }
    const label = t?.d.label?.(t);
    const readout = this.readout || label || (t && t.d.params?.length && !t.d.dims && t.id !== 'sculpt' ? paramReadout(t) : null);
    if (readout && this.mouse.inView) parts.push(`<div class="readout" style="left:${this.mouse.x - rect.left}px;top:${this.mouse.y - rect.top}px">${readout}</div>`);
    if (t?.id === 'sculpt' && this.mouse.inView) {
      // While sizing, only the value being changed (big and highlighted); otherwise a quiet summary.
      const a = t.adjust;
      const body = a ? `${BRUSH_LABEL[a.kind]} <span class="typed">${fmtBrush(a.kind, t.p[a.kind])}</span>`
        : `<b>${t.p.mode}</b> · ${fmtBrush('radius', t.p.radius)} · inner ${fmtBrush('hardness', t.p.hardness)} · strength ${fmtBrush('strength', t.p.strength)}`;
      parts.push(`<div class="readout" style="left:${this.mouse.x - rect.left}px;top:${this.mouse.y - rect.top}px">${body}</div>`);
    }
    el.innerHTML = parts.join('');
    renderAxes(this);
  }
}

function arrow(a, b, rect, keep) {
  const mx = (a.x + b.x) / 2 - rect.left, my = (a.y + b.y) / 2 - rect.top;
  let nx = -(b.y - a.y), ny = b.x - a.x;
  const l = Math.hypot(nx, ny) || 1; nx /= l; ny /= l;
  const s = keep === 'front' ? 1 : -1;
  const tx = mx + nx * 26 * s, ty = my + ny * 26 * s;
  return `<line x1="${mx}" y1="${my}" x2="${tx}" y2="${ty}" class="keep"/><circle cx="${tx}" cy="${ty}" r="4" class="keep-dot"/>`;
}

function paramReadout(t) {
  return t.d.params.filter(p => !p.options).map((p, i) => {
    const v = t.p[p.key];
    const typed = t.typed[p.key];
    const txt = typeof v === 'number' ? (p.int ? String(v) : v.toFixed(3)) : v;
    return `${i === t.field ? '<b>' : ''}${p.label} ${typed !== undefined ? `<span class="typed">${escapeHtml(typed)}▍</span>` : escapeHtml(txt)}${p.unit ? ' ' + p.unit : ''}${i === t.field ? '</b>' : ''}`;
  }).join(' · ');
}

// Axis widget: small orientation indicator, click an axis to look along it.
function renderAxes(app) {
  const el = document.querySelector('#axes');
  const q = app.r.camera.quaternion.clone().invert();
  const axes = [['x', '#e35b52', [1, 0, 0]], ['y', '#7cc244', [0, 1, 0]], ['z', '#4e8fe6', [0, 0, 1]]].map(([n, c, v]) => {
    const p = new THREE.Vector3(...v).applyQuaternion(q);
    return { n, c, x: 32 + p.x * 22, y: 32 - p.y * 22, z: p.z };
  }).sort((a, b) => a.z - b.z);
  el.innerHTML = `<svg width="64" height="64" viewBox="0 0 64 64">${axes.map(a => `<line x1="32" y1="32" x2="${a.x}" y2="${a.y}" stroke="${a.c}" stroke-width="2" opacity="${a.z < -0.2 ? .45 : 1}"/>
    <circle cx="${a.x}" cy="${a.y}" r="7" fill="${a.c}" opacity="${a.z < -0.2 ? .45 : 1}" data-axis="${a.n}" style="pointer-events:auto;cursor:pointer"/>
    <text x="${a.x}" y="${a.y + 3.5}" text-anchor="middle" font-size="9" font-weight="700" fill="#111" pointer-events="none">${a.n.toUpperCase()}</text>`).join('')}</svg>`;
}

// Viewport HUD (Blender "Statistics" overlay): mode, then what is selected and how big it is.
function renderHud(app) {
  const st = app.state, v = st.view;
  const iso = v.isolate ? ' · <span class="edit">Isolated</span>' : '';
  const pe = app.pivotEdit ? ' · <span class="edit">Edit Pivot</span>' : '';
  const lines = [`<div class="mode">${st.level === 'edit' ? '<span class="edit">EDIT</span>' : 'OBJECT'}${iso}${pe}</div>`,
    `<div class="sub">Perspective · ${v.shade === 'wire' ? 'Wireframe' : v.shade === 'material' ? 'Material' : 'Solid'}${v.xray ? ' · X-Ray' : ''}</div>`];
  if (v.stats) {
    const objs = st.objects.filter(o => st.sel.includes(o.id));
    const f = n => n.toFixed(2);
    if (objs.length) {
      const pts = selectionPoints(st), b = pts.length ? bounds(pts) : null;
      if (st.level === 'edit') {
        const c = editObjects(st).reduce((a, o) => { const s = csel(st, o.id); a.v += s.verts.length; a.e += s.edges.length; a.f += s.faces.length; a.tv += o.mesh.v.length; a.tf += o.mesh.f.length; return a; }, { v: 0, e: 0, f: 0, tv: 0, tf: 0 });
        lines.push(`<div class="stat">Vertices <b>${c.v}</b>/${c.tv} · Faces <b>${c.f}</b>/${c.tf}${c.e ? ` · Edges <b>${c.e}</b>` : ''}</div>`);
      } else {
        const tris = objs.reduce((n, o) => n + triangulate(o.mesh).length, 0);
        lines.push(`<div class="stat"><b>${objs.length === 1 ? escapeHtml(objs[0].name) : `${objs.length} objects`}</b> · ${tris} tris</div>`);
      }
      if (b) lines.push(`<div class="stat mono"><span class="ax-x">${f(b.size[0])}</span> × <span class="ax-y">${f(b.size[1])}</span> × <span class="ax-z">${f(b.size[2])}</span> m</div>`);
    } else lines.push(`<div class="stat">${st.objects.length} objects · ${st.objects.reduce((n, o) => n + o.mesh.f.length, 0)} faces</div>`);
  }
  document.querySelector('#hud-tl').innerHTML = lines.join('');
}

void worldVerts; void openMenu;
