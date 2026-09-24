import { icon } from './icons.js';
import { operationFields, operationNames } from './operation_session.js';

// The dock edits only the latest committed operation. Gesture values stay in the viewport.
export class OperationEditor {
  constructor(dock, session, actions) {
    this.dock = dock;
    this.session = session;
    this.actions = actions;
    this.renderingForm = false;
    dock.addEventListener('input', event => this.input(event.target));
    dock.addEventListener('change', event => {
      if (event.target.tagName === 'SELECT') this.finishRevision();
    });
    dock.addEventListener('keydown', event => {
      if (!['Enter', 'Escape'].includes(event.key)) return;
      event.preventDefault();
      event.stopPropagation();
      if (event.key === 'Escape') this.session.cancel();
      else this.finishRevision();
      event.target.blur();
      this.render();
    });
    dock.addEventListener('focusout', event => {
      // Replacing conditional fields can detach the focused input mid-render.
      if (this.renderingForm) return;
      if (!dock.contains(event.relatedTarget)) this.finishRevision();
    });
    document.addEventListener('pointerdown', event => {
      if (!dock.contains(event.target)) this.finishRevision();
    }, true);
  }

  renderForm(op) {
    const fields = operationFields(op);
    const key = op.type + ':' + fields.map(field =>
      field.key + JSON.stringify(field.options || [])).join(',');
    if (this.dock.dataset.form !== key) {
      this.dock.dataset.form = key;
      const markup = fields.map(field => {
        const control = field.options
          ? `<select data-param="${field.key}" aria-label="${operationNames[op.type]} ${field.label}">${field.options.map(([value, label]) => `<option value="${value}">${label}</option>`).join('')}</select>`
          : `<div><input data-param="${field.key}" aria-label="${operationNames[op.type]} ${field.label}" type="number" step="${field.step}"><span>${field.unit}</span></div>`;
        return `<label class="operation-field"><span>${field.label}</span>${control}</label>`;
      }).join('');
      this.renderingForm = true;
      try {
        this.dock.innerHTML = `<h3>LAST OPERATION<span class="section-rule"></span></h3><div class="operation-form"><div class="operation-form-title">${icon(op.type)}<b>${operationNames[op.type]}</b></div><div class="operation-fields">${markup}</div><p class="operation-error" role="status" hidden></p></div>`;
      } finally {
        this.renderingForm = false;
      }
    }
    for (const field of fields) {
      const input = this.dock.querySelector(`[data-param="${field.key}"]`);
      if (!field.options) {
        if (field.min !== undefined) input.min = field.min;
        if (field.max !== undefined) input.max = field.max;
      }
      if (input !== document.activeElement) {
        input.value = typeof op[field.key] === 'number'
          ? Number((op[field.key] * (field.scale || 1)).toFixed(3)) : op[field.key];
        input.removeAttribute('aria-invalid');
      }
    }
    const message = this.dock.querySelector('.operation-error');
    message.textContent = this.session.error;
    message.hidden = !this.session.error;
  }

  render() {
    const recent = this.session.recent();
    const revising = this.session.phase === 'revising';
    const op = recent && (!this.session.active || revising)
      ? this.session.active || recent.operation : null;
    this.dock.hidden = !op;
    if (op) this.renderForm(op);
  }

  input(input) {
    const key = input.dataset.param;
    if (!key) return;
    const op = this.session.active || this.session.recent()?.operation;
    if (!op) return;
    const field = operationFields(op).find(item => item.key === key);
    const value = field.options
      ? field.options.find(([option]) => String(option) === input.value)?.[0]
      : input.value.trim() === '' ? NaN : Number(input.value) / (field.scale || 1);
    const valid = this.session.changeParameter(key, value, true);
    input.setAttribute('aria-invalid', !valid);
    if (valid) this.actions.parametersChanged(key);
    this.render();
  }

  finishRevision() {
    if (this.session.phase !== 'revising') return;
    if (this.session.error) {
      const message = this.session.error;
      this.session.cancel();
      this.actions.failed?.(message);
    } else this.session.commit();
    this.render();
  }
}
