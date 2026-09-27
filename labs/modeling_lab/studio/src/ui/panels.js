// Toolbox, outliner, inspector, materials, stats. Plain DOM, re-rendered from state on change.
import { icon } from '../icons.js';
import { MATERIALS, csel, editObjects } from '../doc.js';
import { isClosed, validate } from '../geo/mesh.js';
import { triangulate } from '../geo/triangulate.js';

const OBJECT_GROUPS = [
  ['Blockout', [['block', 'Block', 'B'], ['wedge', 'Ramp', ''], ['stairs', 'Stairs', ''], ['arch', 'Arch', ''],
    ['cylinder', 'Cylinder', ''], ['pipe', 'Pipe', ''], ['sphere', 'Sphere', '']]],
  ['Shape', [['hollow', 'Hollow', 'H'], ['opening', 'Opening', 'O']]],
  ['Arrange', [['duplicate', 'Duplicate', '^D'], ['join', 'Join', '^J'], ['mirror', 'Mirror X', ''],
    ['drop', 'To Floor', ''], ['apply', 'Apply', '^A'], ['origin', 'Origin', '']]],
];
const EDIT_GROUPS = [
  ['Select', [['loop', 'Loop', 'Alt'], ['ring', 'Ring', 'C+A'], ['linked', 'Linked', 'L'], ['grow', 'Grow', '+'], ['shrink', 'Shrink', '-'], ['all', 'All', 'A']]],
  ['Shape', [['extrude', 'Extrude', 'E'], ['inset', 'Inset', 'I'], ['bevel', 'Bevel', '^B'], ['loopcut', 'Loop Cut', '^R'], ['subdivide', 'Subdivide', '']]],
  ['Connect', [['bridge', 'Bridge', ''], ['fill', 'Fill', 'F'], ['connect', 'Connect', 'J'], ['merge', 'Merge', 'M'], ['weld', 'Weld', '']]],
  ['Clean up', [['flip', 'Flip', ''], ['triangulate', 'Triangulate', '^T'], ['dupfaces', 'Duplicate', 'SD'], ['separate', 'Separate', 'P'],
    ['delete', 'Delete', 'X'], ['dissolve', 'Dissolve', '']]],
];
const TIPS = {
  block: 'Drag a footprint on the grid, raise the height. Type numbers, Tab between fields.',
  wedge: 'Ramp rising toward the far end of the drag.', stairs: 'Solid stairs. Wheel changes the step count.',
  arch: 'Wall with a round opening. Wheel changes smoothness.', cylinder: 'Pillar. Wheel changes segments.',
  pipe: 'Hollow tube. Wall thickness in the panel.', sphere: 'Sphere sitting on the grid.',
  hollow: 'Turn a block into a room with walls. Move the mouse to set thickness.',
  opening: 'Drag a rectangle on a wall. Near the floor it becomes a door.',
  duplicate: 'Copy the selection and move it.', join: 'Merge selected objects into the active one.',
  mirror: 'Mirror across the object X axis.', drop: 'Put the selection on the floor (z = 0).',
  apply: 'Bake rotation and scale into the mesh.', origin: 'Move the pivot to the bottom-center.',
  loop: 'Select an edge loop. Or hold Alt and click an edge.', ring: 'Select an edge ring. Or Ctrl+Alt+click an edge.',
  linked: 'Select everything connected. Or hover and press L.', grow: 'Grow the selection by one step.',
  shrink: 'Shrink the selection by one step.', all: 'Select all. Press again to deselect.',
  extrude: 'Pull faces out along their normal.', inset: 'Inset faces to make a border.',
  bevel: 'Round off selected edges. Wheel changes segments.', loopcut: 'Hover an edge ring, wheel for cuts, click, slide, click.',
  subdivide: 'Split selected faces into smaller ones.', bridge: 'Connect two faces with a tunnel.',
  fill: 'Close a hole made of open edges.', connect: 'Cut a face between the last 2 selected vertices.',
  merge: 'Merge selected vertices.', weld: 'Merge vertices closer than a distance.',
  flip: 'Flip face normals.', triangulate: 'Split faces into triangles.', dupfaces: 'Copy faces as a separate island.',
  separate: 'Move selected faces into a new object.', delete: 'Delete selected components.', dissolve: 'Remove edges and join the faces.',
};
const ICON_FOR = { all: 'select', duplicate: 'copy', drop: 'align', apply: 'transform', origin: 'pivot', mirror: 'mirror', dupfaces: 'duplicate', bridge: 'bridge' };
const KEYNAME = { '^': 'Ctrl+', 'C+A': 'Ctrl+Alt', SD: 'Shift+D' };
const keyLabel = key => key === 'SD' ? 'Shift+D' : key === 'C+A' ? 'Ctrl+Alt' : key.replace('^', 'Ctrl+');
const keyChip = key => key === 'SD' ? '⇧D' : key;
void KEYNAME;

export function renderToolbox(app) {
  const st = app.state;
  const groups = st.level === 'object' ? OBJECT_GROUPS : EDIT_GROUPS;
  const active = app.tools.t?.id;
  const el = document.querySelector('#toolbox');
  const scroll = el.querySelector('.tb-body')?.scrollTop || 0;
  const mode = st.level === 'object' ? 'Object' : { vert: 'Vertex', edge: 'Edge', face: 'Face' }[st.comp];
  el.innerHTML = `<div class="tb-head">${st.level === 'object' ? 'Build' : 'Model'}<span class="lvl">${mode}</span></div>
    <div class="tb-body">${groups.map(([name, items]) => `<div class="group"><div class="group-label">${name}</div><div class="tools">
      ${items.map(([id, label, key]) => {
        const why = app.actionReason(id);
        return `<button class="tool ${active === id ? 'on' : ''} ${why ? 'off' : ''}" data-act="${id}"
          data-tip="${label}|${keyLabel(key)}|${why || TIPS[id] || ''}"${why ? ' data-warn="1"' : ''}>
          ${key ? `<span class="key">${keyChip(key)}</span>` : ''}${icon(ICON_FOR[id] || id)}<span>${label}</span></button>`;
      }).join('')}</div></div>`).join('')}</div>
    <div class="tb-context">${contextCard(app)}</div>`;
  el.querySelector('.tb-body').scrollTop = scroll;
}

const kbdGrid = text => text.split(' · ').map(x => { const [k, ...r] = x.split(' '); return `<span class="kbd">${k}</span><span>${r.join(' ')}</span>`; }).join('');
const kbdLine = text => text.split(' · ').map(x => { const [k, ...r] = x.split(' '); return `<span class="kbd">${k}</span> ${r.join(' ')}`; }).join(' ');

// The bottom card answers "what do I have, and what can I do next" for the current selection.
function contextCard(app) {
  const st = app.state;
  if (app.tools.t) {
    const t = app.tools.t;
    const wheel = t.d.params?.some(p => p.wheel) ? ' <span class="kbd">Wheel</span> detail' : '';
    return `<div class="ctx-title">${icon(t.d.icon || 'transform', 'sm')}${t.d.name}</div>
      <div class="ctx-line">${t.d.hint ? t.d.hint(t.phase) : 'Move to adjust, click to finish'}</div>
      <div class="ctx-keys"><span class="kbd">Enter</span> confirm <span class="kbd">Esc</span> cancel${wheel}</div>`;
  }
  const objs = st.objects.filter(o => st.sel.includes(o.id));
  if (st.level === 'object') {
    if (!objs.length) {
      return `<div class="ctx-title">${icon('select', 'sm')}Nothing selected</div>
        <div class="ctx-line">Click an object, drag a box, or press <span class="kbd">B</span> to block out.</div>`;
    }
    const f = objs.reduce((n, o) => n + o.mesh.f.length, 0);
    return `<div class="ctx-title">${icon('box', 'sm')}${objs.length === 1 ? objs[0].name : `${objs.length} objects`}</div>
      <div class="ctx-line">${f} faces</div>
      <div class="ctx-grid">${kbdGrid('G move · R rotate · S scale · Tab edit · / isolate · F frame')}</div>`;
  }
  const c = objs.reduce((a, o) => { const s = csel(st, o.id); a.v += s.verts.length; a.e += s.edges.length; a.f += s.faces.length; return a; }, { v: 0, e: 0, f: 0 });
  const plural = (n, one, many) => `${n} ${n === 1 ? one : many}`;
  const what = st.comp === 'vert' ? plural(c.v, 'vertex', 'vertices') : st.comp === 'edge' ? plural(c.e, 'edge', 'edges') : plural(c.f, 'face', 'faces');
  const next = st.comp === 'face' ? 'E extrude · I inset · X delete' : st.comp === 'edge' ? 'Ctrl+B bevel · Alt+Click loop' : 'M merge · J connect';
  return `<div class="ctx-title">${icon(st.comp === 'vert' ? 'vertex' : st.comp, 'sm')}${what} selected</div>
    <div class="ctx-grid">${kbdGrid(next + ' · G move · Tab object')}</div>`;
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
