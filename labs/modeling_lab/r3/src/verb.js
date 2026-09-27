import block from './verbs/block.js';
import hollow from './verbs/hollow.js';
import opening from './verbs/opening.js';
import { clone } from './mesh.js';
import { validateBlockNormals, validateMesh } from './validate.js';

export const verbs = { block, hollow, opening };

function changedObjects(before, after) {
  return after.objects.filter(object => {
    const original = before.objects.find(item => item.id === object.id);
    return !original || JSON.stringify(original.mesh) !== JSON.stringify(object.mesh);
  });
}

function validateResult(before, after, id) {
  for (const object of changedObjects(before, after)) {
    const reason = validateMesh(object.mesh, id !== 'block' || object.mesh.faces.length !== 1);
    if (reason) return `${object.name}: ${reason}`;
    if (id === 'block' && object.mesh.faces.length === 6) {
      const normalReason = validateBlockNormals(object.mesh);
      if (normalReason) return `${object.name}: ${normalReason}`;
    }
  }
  return '';
}

function clampedParams(ctx, params) {
  const result = { ...params };
  for (const descriptor of ctx.def.params) {
    if (descriptor.max) result[descriptor.key] = Math.min(result[descriptor.key], descriptor.max(ctx));
  }
  return result;
}

function status(ctx) {
  const p = ctx.params;
  if (ctx.def.id === 'block') {
    if (ctx.phase === 'ready') return 'Block · drag base · Click/Enter confirm · Esc cancel';
    if (ctx.phase === 'base') return 'Block · drag base or type · Click/Enter confirm · Esc cancel';
    return 'Block · raise height or type · Click/Enter confirm · Esc cancel';
  }
  if (ctx.def.id === 'hollow') return 'Hollow · move to set thickness · Click/Enter confirm · Esc cancel';
  if (ctx.phase === 'hover') return 'Opening · drag on a vertical wall · Click/Enter confirm · Esc cancel';
  const kind = p.sill < 1e-7 ? 'door' : 'window';
  return `Opening · ${kind} ${p.width.toFixed(2)} × ${p.height.toFixed(2)} m · ` +
    'Click/Enter confirm · Esc cancel';
}

export class VerbController {
  constructor(app) { this.app = app; this.active = null; }

  begin(id) {
    if (this.active) return false;
    const def = verbs[id];
    if (!def || !this.app.canBeginVerb(def)) return false;
    const reason = def.unavailable({ scene: this.app.scene });
    if (reason) { this.app.setStatus(reason); return false; }
    this.app.freezeLastOperation();
    const ctx = { def, before: clone(this.app.scene), snap: this.app.snap, grid: this.app.snapSize };
    def.begin(ctx);
    this.active = ctx;
    this.preview();
    return true;
  }

  preview(preserveOperation = false) {
    const ctx = this.active;
    if (!ctx) return;
    this.app.preview = ctx.def.build(ctx, ctx.params);
    this.app.setStatus(status(ctx));
    this.app.refresh(preserveOperation);
  }

  pointer(ev) {
    const ctx = this.active;
    if (!ctx) return;
    ctx.def.pointer(ctx, ev);
    if (ev.type === 'down' && (ctx.phase === 'height' || ctx.phase === 'adjust') &&
        ctx.def.id !== 'opening') return;
    this.preview();
  }

  canConfirm() {
    const ctx = this.active;
    return ctx && (ctx.phase === 'height' || ctx.phase === 'adjust');
  }

  confirm() {
    if (!this.canConfirm()) return false;
    const ctx = this.active;
    if (ctx.def.id === 'opening' && (ctx.params.width < 0.16 || ctx.params.height < 0.16)) {
      this.app.setStatus('Opening: minimum 0.16 m');
      return false;
    }
    const params = clampedParams(ctx, ctx.params);
    const result = ctx.def.build(ctx, params);
    const reason = validateResult(ctx.before, result, ctx.def.id);
    if (reason) { this.app.setStatus(reason); return false; }
    if (!this.app.history.push(ctx.before, result, 'verb', ctx.def.name, this.app.level)) {
      this.app.setStatus('No geometry change');
      return false;
    }
    this.app.scene = result;
    this.app.preview = null;
    this.active = null;
    this.app.lastOperation = { def: ctx.def, ctx, params: clone(params), readOnly: false,
      historyPosition: this.app.history.position };
    this.app.operationRecords.set(this.app.history.position, this.app.lastOperation);
    if (ctx.def.id === 'hollow') this.app.completedHollow = this.app.lastOperation;
    this.app.setStatus(ctx.def.id === 'hollow'
      ? 'Hollow applied · drag handle to fine-tune' : this.app.idleStatus);
    this.app.refresh();
    return true;
  }

  cancel() {
    if (!this.active) return false;
    this.app.scene = clone(this.active.before);
    this.app.preview = null;
    this.active = null;
    this.app.setStatus(this.app.idleStatus);
    this.app.refresh();
    return true;
  }

  key(event) {
    const ctx = this.active;
    if (!ctx) return false;
    if (event.key === 'Escape') return this.cancel();
    if (event.key === 'Enter') return this.confirm();
    if (event.key === 'Tab') {
      ctx.field = (ctx.field + 1) % ctx.def.params.length;
      this.preview();
      return true;
    }
    const key = ctx.def.params[ctx.field].key;
    if (event.key === 'Backspace') {
      ctx.typed[key] = (ctx.typed[key] || '').slice(0, -1);
    } else if (/^[0-9.\-]$/.test(event.key)) {
      ctx.typed[key] = (ctx.typed[key] || '') + event.key;
    } else return true;
    const parsed = Number(ctx.typed[key]);
    if (ctx.typed[key] && Number.isFinite(parsed)) {
      ctx.params[key] = parsed;
      if (ctx.def.id === 'hollow') {
        ctx.params = clampedParams(ctx, ctx.params);
        ctx.params.thickness = Math.max(0.01, ctx.params.thickness);
      }
    }
    this.preview();
    return true;
  }

  editLast(key, value, preserveOperation = false, updateHistory = true) {
    const last = this.app.lastOperation;
    if (!last || last.readOnly || last.historyPosition !== this.app.history.position) return false;
    const params = clampedParams(last.ctx, { ...last.params, [key]: value });
    if (last.def.id === 'opening' && (params.width < 0.16 || params.height < 0.16)) {
      this.app.setStatus('Opening: minimum 0.16 m');
      return false;
    }
    const result = last.def.build(last.ctx, params);
    const reason = validateResult(last.ctx.before, result, last.def.id);
    if (reason) { this.app.setStatus(reason); return false; }
    last.params = params;
    this.app.scene = result;
    if (updateHistory) this.app.history.replaceLast(result);
    this.app.setStatus(this.app.completedHollow === last
      ? 'Hollow applied · drag handle to fine-tune' : `${last.def.name} adjusted`);
    this.app.refresh(preserveOperation);
    return true;
  }

  editPreview(key, value) {
    const ctx = this.active;
    if (!ctx || ctx.def.id !== 'hollow') return false;
    const params = clampedParams(ctx, { ...ctx.params, [key]: value });
    if (!Number.isFinite(params[key])) return false;
    params[key] = Math.max(0.01, params[key]);
    ctx.params = params;
    ctx.typed[key] = String(params[key]);
    this.preview(true);
    return true;
  }
}
