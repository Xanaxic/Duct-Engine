import { triangulateMesh } from '../triangulate.js';
import { validateMesh } from '../validate.js';
import { icon } from '../icon-view.js';
import { faces as faceEntries } from '../selection.js';

function transformRow(name, key, values, unit) {
  return `<div class="transform-row"><div class="ins-field-label">${name}
    <span class="unit-label">${unit}</span></div><div class="axis-fields">
    ${values.map((value, axis) => `<div class="axis-field"><label data-inspector-axis="${axis}"
      data-inspector-field="${key}">${'XYZ'[axis]}</label><input data-transform="${key}"
      data-axis="${axis}" value="${value.toFixed(2)}"></div>`).join('')}</div></div>`;
}

export function renderInspector(app) {
  const host = document.querySelector('#right-content');
  if (!app.input.active.inspector) {
    const mode = app.scene.componentSelection.mode;
    const field = { vertex: 'vertices', edge: 'edges', face: 'faces' }[mode];
    const chosen = app.scene.objectSelection.ids.map(objectId => ({ objectId,
      entries: app.scene.componentSelection.byObject[objectId]?.[field] || [] }))
      .filter(item => item.entries.length);
    const count = chosen.reduce((sum, item) => sum + item.entries.length, 0);
    const selected = mode === 'face' ? faceEntries(app.scene, app.scene.objectSelection.ids) : [];
    const materials = [...new Set(selected.map(item => app.scene.objects.find(object =>
      object.id === item.objectId)?.mesh.faces[item.faceIndex]?.material).filter(Boolean))];
    host.innerHTML = `<section class="ins-section"><div class="section-title">Selection</div>
      <div class="property-row"><span>Selection</span><span>${count} ${count === 1 ? mode : field} ·
        ${chosen.length} ${chosen.length === 1 ? 'mesh' : 'meshes'}</span></div>
      <div class="property-row"><span>Material</span><span>${materials.join(', ') || '—'}</span></div></section>`;
    return;
  }
  const selected = app.scene.objects.filter(object => app.scene.objectSelection.ids.includes(object.id));
  if (!selected.length) { host.innerHTML = '<div class="empty-state">Select an object to inspect</div>'; return; }
  const faces = selected.reduce((sum, object) => sum + object.mesh.faces.length, 0);
  const triangles = selected.reduce((sum, object) => sum + triangulateMesh(object.mesh).length, 0);
  const invalid = selected.map(object => validateMesh(object.mesh, object.mesh.faces.length !== 1)).find(Boolean);
  const materials = [...new Set(selected.flatMap(object => object.mesh.faces.map(surface => surface.material)))];
  const first = selected.find(object => object.id === app.scene.objectSelection.primaryId) || selected[0];
  host.innerHTML = `<div class="object-head"><div class="object-glyph">${icon('block')}</div>
    <div><div class="object-name">${selected.length === 1 ? first.name : `${selected.length} objects`}</div>
    <div class="object-meta">EDITABLE MESH</div></div></div>
    <section class="ins-section"><div class="section-title">${icon('chevron')}Transform</div>
      ${transformRow('Position', 'position', first.transform.position, 'm')}
      ${transformRow('Rotation', 'rotation', first.transform.rotation, '°')}
      ${transformRow('Scale', 'scale', first.transform.scale, '')}</section>
    <section class="ins-section"><div class="section-title">${icon('chevron')}Surface</div>
      <div class="material-card"><div class="mat-thumb">${icon('materials-shaded')}</div>
      <div><div class="mat-name">${materials.join(', ')}</div><div class="mat-sub">Material</div></div></div></section>
    <section class="ins-section"><div class="section-title">${icon('chevron')}Mesh</div>
      <div class="property-row"><span>Faces</span><span>${faces}</span></div>
      <div class="property-row"><span>Triangles</span><span>${triangles}</span></div>
      <div class="property-row"><span>Status</span><span>${invalid ? `Invalid (${invalid})` : 'Valid'}</span></div>
    </section>`;
}
