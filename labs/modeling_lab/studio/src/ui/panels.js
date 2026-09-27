// Toolbox, outliner, inspector, materials, stats. Plain DOM, re-rendered from state on change.
import { icon } from '../icons.js';
import { MATERIALS, csel, editObjects } from '../doc.js';
import { isClosed, validate } from '../geo/mesh.js';
import { triangulate } from '../geo/triangulate.js';

const OBJECT_GROUPS = [
  ['Create', [['block', 'Block', 'B'], ['cylinder', 'Cylinder', '']]],
  ['Shape', [['hollow', 'Hollow', 'H'], ['opening', 'Opening', 'O']]],
];
const EDIT_GROUPS = [
  ['Select', [['loop', 'Loop', 'Alt'], ['ring', 'Ring', 'C+A'], ['linked', 'Linked', 'L'], ['grow', 'Grow', '+'], ['shrink', 'Shrink', '−'], ['all', 'All', 'A']]],
  ['Edit', [['extrude', 'Extrude', 'E'], ['inset', 'Inset', 'I'], ['bevel', 'Bevel', '^B'], ['loopcut', 'Loop Cut', '^R']]],
  ['Connect', [['merge', 'Merge', 'M'], ['delete', 'Delete', 'X'], ['dissolve', 'Dissolve', '']]],
];
const TIPS = {
  block: 'Drag a base on the grid, then raise the height. Type numbers, Tab between fields.',
  cylinder: 'Drag a radius, raise the height, scroll for segments.',
  hollow: 'Turn a block into a room with walls. Move the mouse to set thickness.',
  opening: 'Drag a rectangle on a wall. Near the floor it becomes a door.',
  loop: 'Select an edge loop. Or hold Alt and click an edge.', ring: 'Select an edge ring. Or Ctrl+Alt+click an edge.',
  linked: 'Select everything connected. Or hover and press L.', grow: 'Grow the selection by one step.',
  shrink: 'Shrink the selection by one step.', all: 'Select all. Press again to deselect.',
  extrude: 'Pull faces out along their normal.', inset: 'Inset faces to make a border.',
  bevel: 'Round off selected edges. Scroll for segments.', loopcut: 'Hover an edge ring, scroll for cuts, click, slide, click.',
  merge: 'Merge selected vertices at their center.', delete: 'Delete selected components.', dissolve: 'Remove edges and join the faces.',
};

export function renderToolbox(app) {
  const st = app.state;
  const groups = st.level === 'object' ? OBJECT_GROUPS : EDIT_GROUPS;
  const active = app.tools.t?.id;
  const el = document.querySelector('#toolbox');
  el.innerHTML = `<div class="tb-head">${st.level === 'object' ? 'Build' : 'Model'}<span class="lvl">${st.level === 'object' ? 'Object' : 'Edit · ' + { vert: 'Vertex', edge: 'Edge', face: 'Face' }[st.comp]}</span></div>
    <div class="tb-body">${groups.map(([name, items]) => `<div class="group"><div class="group-label">${name}</div><div class="tools">
      ${items.map(([id, label, key]) => {
        const why = app.actionReason(id);
        return `<button class="tool ${active === id ? 'on' : ''} ${why ? 'off' : ''}" data-act="${id}"
          data-tip="${label}|${key.replace('^', 'Ctrl+').replace('C+A', 'Ctrl+Alt')}|${why || TIPS[id] || ''}"${why ? ' data-warn="1"' : ''}>
          ${key ? `<span class="key">${key}</span>` : ''}${icon(id === 'all' ? 'select' : id)}<span>${label}</span></button>`;
      }).join('')}</div></div>`).join('')}</div>`;
}

export function renderOutliner(app) {
  const st = app.state, filter = app.filter.toLowerCase();
  const list = st.objects.filter(o => !filter || o.name.toLowerCase().includes(filter));
  const active = st.sel[st.sel.length - 1];
  document.querySelector('#outliner-count').textContent = String(st.objects.length);
  document.querySelector('#outliner').innerHTML = list.length ? list.map(o => `
    <div class="row ${st.sel.includes(o.id) ? 'sel' : ''} ${active === o.id ? 'primary' : ''}" data-obj="${o.id}">
      ${icon(o.mesh.f.length === 1 ? 'plane' : o.name.startsWith('Cylinder') ? 'cylinder' : 'box', 'sm')}<span>${o.name}</span>
      <span class="meta">${o.mesh.f.length}f</span>
      <span class="vis" data-vis="${o.id}">${icon(o.hidden ? 'eyeoff' : 'eye', 'sm')}</span>
    </div>`).join('') : `<div class="empty">${st.objects.length ? 'No match' : 'Empty scene.<br>Press <span class="kbd">B</span> and drag on the grid to block out a room.'}</div>`;
}

function vec(label, key, values, step) {
  return `<div class="vec"><label>${label}</label>${['x', 'y', 'z'].map((a, i) => `<div class="num"><span class="ax ${a}" data-scrub="${key}:${i}" data-step="${step}">${a.toUpperCase()}</span>
    <input data-field="${key}:${i}" value="${values[i].toFixed(key === 'rot' ? 1 : 3)}" spellcheck="false"></div>`).join('')}</div>`;
}

export function renderInspector(app) {
  const st = app.state;
  const el = document.querySelector('#inspector');
  const o = st.objects.find(x => x.id === st.sel[st.sel.length - 1]);
  if (!o) { el.innerHTML = '<div class="empty">Nothing selected.<br>Click an object, or drag a box around several.</div>'; return; }
  const tris = triangulate(o.mesh).length;
  const problem = validate(o.mesh);
  const closed = isClosed(o.mesh);
  let editInfo = '';
  if (st.level === 'edit') {
    const counts = editObjects(st).reduce((a, x) => { const s = csel(st, x.id); a.v += s.verts.length; a.e += s.edges.length; a.f += s.faces.length; return a; }, { v: 0, e: 0, f: 0 });
    editInfo = `<div class="sect"><h4>Selection</h4><div class="kv"><span>Vertices</span><span>${counts.v}</span><span>Edges</span><span>${counts.e}</span><span>Faces</span><span>${counts.f}</span></div></div>`;
  }
  const mats = [...new Set(o.mesh.f.map(f => f.m))];
  el.innerHTML = `
    <div class="sect"><div class="obj-title">${icon('box')}<span class="name">${o.name}</span><span class="kind">${st.sel.length > 1 ? `+${st.sel.length - 1} more` : 'Mesh'}</span></div></div>
    <div class="sect"><h4>Transform</h4>${vec('Position', 'pos', o.pos, 0.01)}${vec('Rotation', 'rot', o.rot, 0.5)}${vec('Scale', 'scl', o.scl, 0.01)}</div>
    ${editInfo}
    <div class="sect"><h4>Surface</h4>${mats.map(m => `<div class="swatch-row" style="margin:3px 0"><span class="swatch" style="background:${(MATERIALS[m] || MATERIALS.Blockout).base}"></span><span>${m}</span></div>`).join('')}</div>
    <div class="sect"><h4>Mesh</h4><div class="kv"><span>Vertices</span><span>${o.mesh.v.length}</span><span>Faces</span><span>${o.mesh.f.length}</span>
      <span>Triangles</span><span>${tris}</span><span>Closed</span><span class="${closed ? 'ok' : ''}">${closed ? 'Yes' : 'No'}</span>
      <span>Status</span><span class="${problem ? 'bad' : 'ok'}">${problem || 'Valid'}</span></div></div>`;
}

export function renderMaterials() {
  const el = document.querySelector('#materials');
  el.innerHTML = Object.entries(MATERIALS).map(([name, spec]) => `<div class="mat" data-mat="${name}" data-tip="${name}||Drag onto a face. Onto a selected face in Edit mode fills the whole selection.">
    <canvas width="132" height="132" data-swatch="${name}"></canvas><span>${name}</span></div>`).join('');
  for (const c of el.querySelectorAll('canvas')) {
    const spec = MATERIALS[c.dataset.swatch], g = c.getContext('2d');
    const grad = g.createLinearGradient(0, 0, 132, 132);
    grad.addColorStop(0, spec.line); grad.addColorStop(1, spec.base);
    g.fillStyle = grad; g.fillRect(0, 0, 132, 132);
    g.strokeStyle = 'rgba(0,0,0,.28)'; g.lineWidth = 2;
    for (let i = 33; i < 132; i += 33) { g.beginPath(); g.moveTo(i, 0); g.lineTo(i, 132); g.moveTo(0, i); g.lineTo(132, i); g.stroke(); }
    g.fillStyle = 'rgba(255,255,255,.08)'; g.fillRect(0, 0, 132, 44);
  }
}

export function renderStats(app) {
  const st = app.state;
  const faces = st.objects.reduce((n, o) => n + o.mesh.f.length, 0);
  const tris = st.objects.reduce((n, o) => n + triangulate(o.mesh).length, 0);
  document.querySelector('#stats').innerHTML = `<span>Objects <b>${st.objects.length}</b></span><span>Faces <b>${faces}</b></span><span>Tris <b>${tris}</b></span><span>Grid <b>${(st.view.grid * 100).toFixed(0)} cm</b></span>`;
}
