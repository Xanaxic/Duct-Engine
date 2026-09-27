import { icon } from '../icon-view.js';

export function renderHierarchy(app) {
  const filter = (app.hierarchyFilter || '').toLowerCase();
  document.querySelector('#hierarchy-content').innerHTML = app.scene.objects
    .filter(object => object.name.toLowerCase().includes(filter))
    .map(object => `<button class="hierarchy-row ${app.input.active.inspector &&
      app.scene.objectSelection.ids.includes(object.id) ? 'selected' : ''}
      ${app.input.active.inspector && app.scene.objectSelection.primaryId === object.id ? 'primary' : ''}
      ${app.arrange.pickable(object) ? '' : 'ghost'}"
      data-object="${object.id}">${icon('block')}<span>${object.name}</span>
      <span class="eye">${icon('eye')}</span></button>`).join('');
}
