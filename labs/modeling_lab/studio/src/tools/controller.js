// Tool controller: runs create tools and edit verbs through one lifecycle, and owns the op panel.
import { clone } from '../geo/mesh.js';
import { Hollow, Opening } from './create.js';
import { SHAPE_TOOLS } from './shapes.js';
import { Clip, Knife, Sculpt, TerrainTool, brushState, saveBrush } from './draw-tools.js';
import { VERBS, averageNormal, lastVerbError, loopCutPreview } from './verbs.js';
import { Transform } from './transform.js';

export const CREATE = { ...SHAPE_TOOLS, terrain: TerrainTool, hollow: Hollow, opening: Opening, clip: Clip, knife: Knife, sculpt: Sculpt };

export class Tools {
  constructor(app) {
    this.app = app;
    this.t = null;          // active interactive tool (create tool or verb)
    this.transform = new Transform(app);
    this.tool = 'select';   // rail tool: select | move | rotate | scale
    this.last = null;       // last confirmed op, re-runnable from the op panel
  }

  get modal() { return Boolean(this.t) || this.transform.active; }
  activeTransformTool() { return this.t ? null : this.tool; }

  def(id) { return CREATE[id] || VERBS[id]; }

  reason(id) {
    const d = this.def(id), st = this.app.state;
    if (!d) return 'Not available';
    const level = d.level || (CREATE[id] ? null : 'edit');
    if (level && !d.any && level !== st.level) return level === 'edit' ? `${d.name} works in Edit mode (Tab)` : `${d.name} works in Object mode (Tab)`;
    return d.reason ? d.reason(st) : '';
  }

  start(id, e = null) {
    const app = this.app;
    if (this.transform.active) return false;
    if (this.t) { const same = this.t.id === id; this.cancel(); if (same) return false; }
    const why = this.reason(id);
    if (why) { app.flash(why); return false; }
    const d = this.def(id);
    app.lockLast();
    const t = { id, d, app, before: clone(app.state), typed: {}, field: 0, p: {} };
    if (d.start) d.start(t);
    else { t.phase = 'adjust'; for (const p of d.params) t.p[p.key] = p.def; }
    for (const p of d.params || []) if (t.p[p.key] === undefined && p.def !== undefined) t.p[p.key] = p.def;
    this.t = t;
    if (d.instant) return this.confirm();
    if (e) t.anchor = { x: e.clientX, y: e.clientY };
    if (d.drag) {
      t.center = app.selectionScreenCenter();
      const m = app.mouse;
      t.anchor = { x: m.x, y: m.y, v: t.p[d.drag] };
    }
    if (id === 'loopcut') this.hoverLoop(app.mouse.x, app.mouse.y);
    this.preview();
    return true;
  }

  preview() {
    const t = this.t, app = this.app;
    if (!t) return;
    // Create tools use build(t, state); edit verbs use build(state, params).
    // Loop cut: hover shows only guide lines on the untouched mesh; the real cut appears once clicked.
    if (t.id === 'loopcut' && !t.locked) app.setPreview(null);
    else if (t.id === 'sculpt') app.setPreview(t.cur);
    else { t.preview = true; app.setPreview(CREATE[t.id] ? t.d.build(t, t.before) : t.d.build(t.before, { ...t.p })); t.preview = false; }
    app.toolPreview = t.d.guides?.(t) || t.previewLines || null;
    app.toolLine = t.d.line?.(t) || null;
    app.brushRing = t.d.ring?.(t) || null;
    app.changedOverlay();
  }

  pointer(type, e) {
    const t = this.t, app = this.app;
    if (!t) return false;
    if (CREATE[t.id]) {
      const d = t.d;
      if (type === 'move') d.move?.(t, e);
      if (type === 'down') {
        const r = d.down?.(t, e);
        if (r === 'confirm') { this.confirm(); return true; }
      }
      if (type === 'up') d.up?.(t, e);
      // Sticky tools (sculpt) update their own geometry; a full preview rebuild per mouse move would be wasted.
      if (d.sticky) { app.dirty.overlay = true; if (type !== 'move' || t.adjust) app.dirty.ui = true; return true; }
      this.preview();
      return true;
    }
    // Edit verbs.
    if (type === 'move') {
      if (t.id === 'loopcut' && !t.locked) this.hoverLoop(e.clientX, e.clientY);
      else if (t.id === 'loopcut' && t.locked) {
        // Slide along the ring with horizontal mouse motion.
        const dx = e.clientX - t.locked.x;
        if (!('slide' in t.typed)) t.p.slide = Math.max(-1, Math.min(1, t.locked.slide + dx / 180));
      } else if (t.d.drag && !(t.d.drag in t.typed)) {
        const par = t.d.params.find(p => p.key === t.d.drag);
        let v;
        if (t.d.axis) {
          const n = averageNormal(t.before), c = app.selectionWorldCenter(t.before);
          const k0 = t.k0 ?? (t.k0 = app.pick.lineParam(t.anchor.x, t.anchor.y, c, n) ?? 0);
          const k = app.pick.lineParam(e.clientX, e.clientY, c, n);
          v = k === null ? t.p[t.d.drag] : k - k0;
        } else {
          const c = t.center || t.anchor;
          const r0 = Math.max(20, Math.hypot(t.anchor.x - c.x, t.anchor.y - c.y));
          const r1 = Math.hypot(e.clientX - c.x, e.clientY - c.y);
          v = Math.max(par.min ?? -Infinity, t.anchor.v * (r1 / r0) + (r1 - r0) * 0.004);
        }
        const snap = app.state.view.snap !== e.ctrlKey;
        if (snap && t.d.axis) v = Math.round(v / app.state.view.grid) * app.state.view.grid;
        else if (snap) v = Math.round(v * 100) / 100;
        t.p[t.d.drag] = Math.max(par.min ?? -Infinity, v);
      }
      this.preview();
      return true;
    }
    if (type === 'down') {
      if (t.id === 'loopcut' && t.locked) { this.confirm(); return true; }
      if (t.id === 'loopcut' && !t.locked) {
        if (!t.p.target) { app.flash('Hover an edge with a quad ring'); return true; }
        t.locked = { x: e.clientX, slide: t.p.slide };
        t.previewLines = null; // the live mesh now shows the cut; a second guide would double every line
        this.preview();
        return true;
      }
      this.confirm();
      return true;
    }
    return true;
  }

  hoverLoop(x, y) {
    const t = this.t;
    const r = loopCutPreview(this.app, x, y, t.p.cuts, t.p.slide);
    t.p.target = r?.target || null;
    t.previewLines = r ? { lines: r.lines, color: '#ffd24a', width: 2 } : null;
  }

  wheel(dir, e = {}) {
    const t = this.t;
    if (!t) return false;
    if (t.id === 'sculpt') {
      // Plain wheel keeps zooming while you sculpt; Ctrl+wheel = radius, Shift+wheel = hardness.
      if (!e.ctrlKey && !e.shiftKey) return false;
      if (!dir) return true;
      if (e.ctrlKey) t.p.radius = Math.min(40, Math.max(0.2, t.p.radius * (dir < 0 ? 1.12 : 1 / 1.12)));
      else t.p.hardness = Math.min(0.95, Math.max(0, t.p.hardness + (dir < 0 ? 0.05 : -0.05)));
      this.app.changedOverlay();
      return true;
    }
    const par = t.d.params.find(p => p.wheel);
    if (!par) return false;
    t.p[par.key] = Math.max(par.min ?? 1, Math.min(par.max ?? 99, t.p[par.key] + (dir < 0 ? 1 : -1)));
    if (t.id === 'loopcut' && !t.locked) this.hoverLoop(this.app.mouse.x, this.app.mouse.y);
    this.preview();
    return true;
  }

  key(e) {
    const t = this.t;
    if (!t) return false;
    if (t.id === 'sculpt') {
      const d = t.d, ctrl = e.ctrlKey || e.metaKey;
      if (t.adjust) {
        if (e.code === 'Escape') d.endAdjust(t, false);
        else if (['Enter', 'NumpadEnter', 'Space', 'KeyF'].includes(e.code)) d.endAdjust(t, true);
        this.app.changedOverlay();
        return true;
      }
      if (e.code === 'KeyF') { d.beginAdjust(t, e.shiftKey ? 'strength' : ctrl ? 'hardness' : 'radius'); this.app.changedOverlay(); return true; }
      if (e.code === 'Escape' || e.code === 'Enter' || e.code === 'NumpadEnter' || (e.code === 'KeyS' && e.shiftKey)) { if (t.strokes) this.confirm(); else this.cancel(); return true; }
      if (e.code === 'BracketLeft' || e.code === 'BracketRight') {
        const k = e.code === 'BracketRight' ? 1.12 : 1 / 1.12;
        if (e.shiftKey) t.p.strength = Math.max(0.005, Math.min(1, t.p.strength * k));
        else t.p.radius = Math.max(0.2, Math.min(40, t.p.radius * k));
        this.app.changedOverlay(); return true;
      }
      const brush = { Digit1: 'raise', Digit2: 'lower', Digit3: 'smooth', Digit4: 'flatten', Digit5: 'noise' }[e.code];
      if (brush) { t.p.mode = brush; this.app.changedOverlay(); return true; }
      if (ctrl && e.code === 'KeyZ' && !e.shiftKey) { d.undoStroke(t); this.preview(); return true; }
      if (ctrl && (e.code === 'KeyY' || (e.code === 'KeyZ' && e.shiftKey))) { d.redoStroke(t); this.preview(); return true; }
      return true;
    }
    if (e.code === 'Escape') { this.cancel(); return true; }
    if (e.code === 'Enter' || e.code === 'NumpadEnter' || e.code === 'Space') { this.confirm(); return true; }
    const params = t.d.params.filter(p => !p.options);
    if (e.code === 'Tab') { t.field = (t.field + (e.shiftKey ? params.length - 1 : 1)) % params.length; t.fresh = true; this.preview(); return true; }
    const par = params[t.field] || params[0];
    if (!par) return true;
    if (e.code === 'Backspace') {
      const s = (t.typed[par.key] ?? '').slice(0, -1);
      if (s) t.typed[par.key] = s; else delete t.typed[par.key];
    } else if (/^[0-9.]$/.test(e.key) || (e.key === '-' && !t.typed[par.key])) {
      t.typed[par.key] = (t.fresh ? '' : t.typed[par.key] ?? '') + e.key;
      t.fresh = false;
    } else return true;
    const v = Number(t.typed[par.key]);
    if (t.typed[par.key] && Number.isFinite(v)) t.p[par.key] = par.int ? Math.round(v) : v;
    this.preview();
    return true;
  }

  canConfirm() { const t = this.t; return t && (t.d.canConfirm ? t.d.canConfirm(t) : true); }

  confirm() {
    const t = this.t, app = this.app;
    if (!t) return false;
    if (!this.canConfirm()) return false;
    if (t.id === 'sculpt') { t.d.endAdjust(t, false); Object.assign(brushState, t.p); saveBrush(); }
    const next = CREATE[t.id] ? t.d.build(t, t.before) : t.d.build(t.before, { ...t.p });
    this.t = null;
    app.toolPreview = null; app.toolLine = null; app.brushRing = null;
    app.setPreview(null);
    app.hover = null;
    if (!next) { app.state = t.before; app.changed(); app.flash(lastVerbError() || `${t.d.name} · nothing changed`); return false; }
    app.commit(t.before, next, t.d.name);
    lastVerbError();
    // Sticky tools (sculpt) have nothing to re-run afterwards: no op panel, so no dead fields.
    if (t.d.params?.length && !t.d.sticky) this.last = { id: t.id, d: t.d, before: t.before, p: { ...t.p }, t, at: app.history.at };
    app.renderOpPanel();
    return true;
  }

  cancel() {
    const t = this.t, app = this.app;
    if (!t) return false;
    if (t.id === 'sculpt') { t.d.endAdjust(t, false); Object.assign(brushState, t.p); saveBrush(); }
    this.t = null;
    app.toolPreview = null; app.toolLine = null; app.brushRing = null;
    app.hover = null;
    app.setPreview(null);
    app.state = t.before;
    app.changed();
    return true;
  }

  // Op panel edit: re-run the last op with a changed parameter, amend the same history step.
  redoLast(key, value) {
    const L = this.last, app = this.app;
    if (!L || app.history.at !== L.at) return false;
    const p = { ...L.p, [key]: value };
    let next;
    if (L.panelAction) next = L.panelAction(p);
    else if (CREATE[L.id]) { const t = { ...L.t, p, before: L.before }; next = L.d.build(t, L.before); }
    else next = L.d.build(L.before, p);
    if (!next) return false;
    L.p = p;
    app.state = next;
    app.history.amend(next);
    app.changed();
    return true;
  }
}
