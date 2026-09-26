import { icon } from '../icon-view.js';

export const materials = [
  ['Blockout Grey', ''], ['Concrete', 'dark'],
  ['Floor Tile', ''], ['Trim Orange', 'orange'],
];

export function renderMaterials() {
  document.querySelector('#tray-content').innerHTML = `<div class="asset-toolbar">
    <button class="asset-action" id="asset-add" disabled title="Not in R3">${icon('plus')}Add</button>
    <button class="asset-action" id="asset-import" disabled title="Not in R3">${icon('import')}Import</button>
    <span class="sep"></span>
    <button class="icon-button" disabled title="Not in R3">${icon('back')}</button>
    <button class="icon-button" disabled title="Not in R3">${icon('up-folder')}</button>
    <span class="asset-breadcrumb">Content  /  Materials</span><div class="spacer"></div>
    <label class="asset-search">${icon('search')}
      <input id="asset-search" disabled placeholder="Search assets…" title="Not in R3"></label>
    <button class="icon-button" id="asset-filter" disabled title="Not in R3">${icon('filter')}</button>
    <select class="asset-sort" disabled title="Not in R3"><option>Sort: Name</option></select>
    <button class="icon-button on" disabled title="Not in R3">${icon('grid')}</button>
    </div><div class="asset-browser"><aside class="asset-sources">
      <div class="source-heading">SOURCES</div>
      <button class="source-row" disabled title="Not in R3">${icon('folder-solid')}Content</button>
      <button class="source-row nested selected" disabled title="Not in R3">
        ${icon('folder-solid')}Materials</button>
    </aside><div class="asset-main"><div class="asset-meta">Content/Materials<span id="asset-count"> · 4 items</span>
      </div><div class="asset-items" id="asset-items">
      ${materials.map(([name, color]) => `<button class="material-asset" data-material="${name}"
        title="Drag onto a face"><span class="asset-swatch ${color}">${icon('block')}</span>
        <span>${name}</span></button>`).join('')}
    </div></div></div>`;
}
