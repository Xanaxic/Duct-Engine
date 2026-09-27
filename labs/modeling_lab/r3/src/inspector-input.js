import { clone } from './mesh.js';
import { renderTopbar } from './ui/topbar.js';

const step = { position: 0.01, rotation: 0.5, scale: 0.01 };

export function installInspectorInput(app) {
  let fieldEdit = null, labelDrag = null;

  function primary() { return app.scene.objects.find(object => object.id === app.scene.objectSelection.primaryId); }

  function apply(field, axis, value) {
    const object = primary();
    if (!object) return;
    object.transform[field][axis] = field === 'scale' ? Math.max(0.01, value) : value;
    app.redrawScene();
  }

  function commit(before) {
    if (app.history.push(before, app.scene, 'transform', 'Transform', app.level)) app.setStatus('Transform');
    renderTopbar(app);
  }

  document.addEventListener('focusin', event => {
    const input = event.target.closest('input[data-transform]');
    if (!input || !primary()) return;
    app.freezeLastOperation();
    fieldEdit = { input, field: input.dataset.transform, axis: Number(input.dataset.axis),
      before: clone(app.scene) };
  });

  document.addEventListener('input', event => {
    if (!fieldEdit || event.target !== fieldEdit.input) return;
    const raw = fieldEdit.input.value.trim();
    if (!/^-?(?:\d+\.?\d*|\.\d+)$/.test(raw)) return;
    const value = Number(raw);
    if (Number.isFinite(value)) apply(fieldEdit.field, fieldEdit.axis, value);
  });

  document.addEventListener('blur', event => {
    if (!fieldEdit || event.target !== fieldEdit.input) return;
    commit(fieldEdit.before);
    fieldEdit = null;
  }, true);

  document.addEventListener('keydown', event => {
    if (labelDrag && event.key === 'Escape') {
      event.preventDefault(); event.stopPropagation();
      app.scene = labelDrag.before;
      labelDrag = null;
      app.refresh();
      return;
    }
    if (!fieldEdit || event.target !== fieldEdit.input) return;
    if (event.key === 'Escape') {
      event.preventDefault(); event.stopPropagation();
      const edit = fieldEdit;
      fieldEdit = null;
      app.scene = edit.before;
      app.refresh();
      app.view.canvas.focus();
    } else if (event.key === 'Enter') {
      event.preventDefault(); event.stopPropagation();
      fieldEdit.input.blur();
      app.refresh();
      app.view.canvas.focus();
    }
  }, true);

  document.addEventListener('mousedown', event => {
    const label = event.target.closest('[data-inspector-field]');
    if (!label || !app.input.active.inspector || !primary()) return;
    event.preventDefault();
    app.freezeLastOperation();
    const field = label.dataset.inspectorField, axis = Number(label.dataset.inspectorAxis);
    labelDrag = { field, axis, x: event.clientX, value: primary().transform[field][axis],
      before: clone(app.scene) };
  });

  window.addEventListener('mousemove', event => {
    if (!labelDrag) return;
    const value = labelDrag.value + (event.clientX - labelDrag.x) * step[labelDrag.field];
    apply(labelDrag.field, labelDrag.axis, value);
    const input = document.querySelector(`input[data-transform="${labelDrag.field}"]` +
      `[data-axis="${labelDrag.axis}"]`);
    if (input) input.value = primary().transform[labelDrag.field][labelDrag.axis].toFixed(2);
  });

  window.addEventListener('mouseup', () => {
    if (!labelDrag) return;
    commit(labelDrag.before);
    labelDrag = null;
    app.refresh();
  });
}
