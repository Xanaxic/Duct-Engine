import { icon } from '../icon-view.js';

export function renderLastOperation(app) {
  const host = document.querySelector('#operation');
  const ctx = app.verb.active;
  const last = ctx?.def.id === 'hollow' ? { def: ctx.def, params: ctx.params, readOnly: false } : app.lastOperation;
  host.classList.toggle('hidden', !last);
  if (!last) return;
  host.innerHTML = `<div class="operation-eyebrow">LAST OPERATION</div>
    <div class="operation-title">${icon(last.def.id)}
      <span>${last.def.name}${last.readOnly ? ' · Read only' : ''}</span></div>
    <div class="params-grid ${last.def.params.length === 4 ? 'four-params' : ''}">
      ${last.def.params.map(param => `
      <div class="param"><label for="param-${param.key}">${param.label}</label>
        <div class="numeric"><input id="param-${param.key}" type="number" data-param="${param.key}"
          value="${last.params[param.key].toFixed(2)}" step="${param.step}" min="${param.min}"
          ${last.readOnly ? 'disabled' : ''}><span>${param.unit}</span></div></div>`).join('')}</div>`;
}
