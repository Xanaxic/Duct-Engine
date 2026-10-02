// Toolbox, outliner, inspector, materials, stats. Plain DOM, re-rendered from state on change.
// The toolbox is generated from the command registry, so it always matches menus and shortcuts.
import { icon } from '../icons.js';
import { escapeHtml } from './chrome.js';
import { MATERIALS, csel, editObjects } from '../doc.js';
import { isClosed, validate } from '../geo/mesh.js';
import { triangulate } from '../geo/triangulate.js';
import { DEFAULT_UV } from '../geo/uv.js';
import { hotspotUV } from '../geo/hotspot.js';
import { worldVerts } from '../doc.js';
import { GROUPS, commandReason, commandsIn } from '../commands/registry.js';
import { BRUSHES } from '../tools/draw-tools.js';

const chip = key => key.replace('Ctrl+', '^').replace('Shift+', '⇧').replace('Alt+Click', 'Alt').replace('Ctrl+Alt+Click', '^Alt');

export function renderToolbox(app) {
  const st = app.state;
  const active = app.tools.t?.id;
  const el = document.querySelector('#toolbox');
  const scroll = el.querySelector('.tb-body')?.scrollTop || 0;
  const mode = st.level === 'object' ? 'Object' : { vert: 'Vertex', edge: 'Edge', face: 'Face' }[st.comp];
  const groups = GROUPS[st.level].map(([name, g]) => [name, commandsIn(st.level, g)]).filter(([, cs]) => cs.length);
  el.innerHTML = `<div class="tb-head">${st.level === 'object' ? 'Build' : 'Model'}<span class="lvl">${mode}</span></div>
    <div class="tb-body">${groups.map(([name, cs]) => `<div class="group"><div class="group-label">${name}</div><div class="tools">
      ${cs.map(c => {
        const why = commandReason(app, c.id);
        const on = (active && active === c.tool) || (c.id === 'pivotEdit' && app.pivotEdit); // one-shot commands have no tool id
        return `<button class="tool ${on ? 'on' : ''} ${why ? 'off' : ''}" data-act="${c.id}"
          data-tip="${escapeHtml(`${c.label}|${c.key || ''}|${why || c.tip || ''}`)}"${why ? ' data-warn="1"' : ''}>
          ${c.key ? `<span class="key">${chip(c.key)}</span>` : ''}${icon(c.icon)}<span>${c.label}</span></button>`;
      }).join('')}</div></div>`).join('')}</div>
    <div class="tb-context">${contextCard(app)}</div>`;
  el.querySelector('.tb-body').scrollTop = scroll;
}

const kbdGrid = text => text.split(' · ').map(x => { const [k, ...r] = x.split(' '); return `<span class="kbd">${k}</span><span>${r.join(' ')}</span>`; }).join('');

// The bottom card answers "what do I have, and what can I do next".
function contextCard(app) {
  const st = app.state;
  const t = app.tools.t;
  if (t?.id === 'sculpt') {
    return `<div class="ctx-title">${icon('sculpt', 'sm')}Sculpt</div>
      <div class="brushes">${BRUSHES.map((b, i) => `<button data-popt="mode:${b}" class="${t.p.mode === b ? 'on' : ''}"><span class="kbd">${i + 1}</span>${b}</button>`).join('')}</div>
      <div class="ctx-grid">${kbdGrid('F radius · Ctrl+F inner · ⇧F strength · Shift smooth · Ctrl invert · RMB brush')}</div>`;
  }
  if (t) {
    const wheel = t.d.params?.some(p => p.wheel) ? ' <span class="kbd">Wheel</span> detail' : '';
    return `<div class="ctx-title">${icon(t.d.icon || 'transform', 'sm')}${t.d.name}</div>
      <div class="ctx-line">${t.d.hint ? t.d.hint(t.phase) : 'Move to adjust, click to finish'}</div>
      <div class="ctx-keys"><span class="kbd">Enter</span> confirm <span class="kbd">Esc</span> cancel${wheel}</div>`;
  }
  const objs = st.objects.filter(o => st.sel.includes(o.id));
  if (st.level === 'object') {
    if (!objs.length) return `<div class="ctx-title">${icon('select', 'sm')}Nothing selected</div><div class="ctx-line">Click an object, drag a box, or press <span class="kbd">B</span> to block out. Right-click for the menu.</div>`;
    const f = objs.reduce((n, o) => n + o.mesh.f.length, 0);
    return `<div class="ctx-title">${icon('box', 'sm')}${objs.length === 1 ? escapeHtml(objs[0].name) : `${objs.length} objects`}</div>
      <div class="ctx-line">${f} faces</div>
      <div class="ctx-grid">${kbdGrid('G move · R rotate · S scale · D pivot · Tab edit · RMB menu')}</div>`;
  }
  const c = objs.reduce((a, o) => { const s = csel(st, o.id); a.v += s.verts.length; a.e += s.edges.length; a.f += s.faces.length; return a; }, { v: 0, e: 0, f: 0 });
  const plural = (n, one, many) => `${n} ${n === 1 ? one : many}`;
  const what = st.comp === 'vert' ? plural(c.v, 'vertex', 'vertices') : st.comp === 'edge' ? plural(c.e, 'edge', 'edges') : plural(c.f, 'face', 'faces');
  const next = st.comp === 'face' ? 'E extrude · I inset · U uv' : st.comp === 'edge' ? '^B bevel · K knife' : 'M merge · J connect';
  return `<div class="ctx-title">${icon(st.comp === 'vert' ? 'vertex' : st.comp, 'sm')}${what} selected</div>
    <div class="ctx-grid">${kbdGrid(`${next} · G move · O soft`)}</div>`;
}

export function renderOutliner(app) {
  const st = app.state, filter = app.filter.toLowerCase();
  const list = st.objects.filter(o => !filter || o.name.toLowerCase().includes(filter));
  const active = st.sel[st.sel.length - 1];
  document.querySelector('#outliner-count').textContent = String(st.objects.length);
  const kind = o => /Terrain/.test(o.name) ? 'terrain' : /Stairs/.test(o.name) ? 'stairs' : /Ramp/.test(o.name) ? 'wedge' : /Arch/.test(o.name) ? 'arch'
    : /Cylinder|Pipe/.test(o.name) ? 'cylinder' : /Sphere/.test(o.name) ? 'sphere' : o.mesh.f.length === 1 ? 'plane' : 'box';
  document.querySelector('#outliner').innerHTML = list.length ? list.map(o => `
    <div class="row ${st.sel.includes(o.id) ? 'sel' : ''} ${active === o.id ? 'primary' : ''} ${o.hidden ? 'hid' : ''}" data-obj="${escapeHtml(o.id)}">
      ${icon(kind(o), 'sm')}<span>${escapeHtml(o.name)}</span>
      <span class="meta">${o.mesh.f.length}f</span>
      <span class="vis" data-vis="${escapeHtml(o.id)}">${icon(o.hidden ? 'eyeoff' : 'eye', 'sm')}</span>
    </div>`).join('') : `<div class="empty">${st.objects.length ? 'No match' : 'Empty scene.<br>Press <span class="kbd">B</span> and drag on the grid to block out a room.'}</div>`;
}

function vec(label, key, values, step, tip = '') {
  return `<div class="vec"${tip ? ` data-tip="${label}||${tip}"` : ''}><label>${label}</label>${['x', 'y', 'z'].map((a, i) => `<div class="num"><span class="ax ${a}" data-scrub="${key}:${i}" data-step="${step}">${a.toUpperCase()}</span>
    <input data-field="${key}:${i}" value="${values[i].toFixed(key === 'rot' ? 1 : 3)}" spellcheck="false"></div>`).join('')}</div>`;
}

export function renderInspector(app) {
  const st = app.state;
  const el = document.querySelector('#inspector');
  if (document.activeElement && el.contains(document.activeElement) && document.activeElement.matches('input')) return; // don't fight typing
  const o = st.objects.find(x => x.id === st.sel[st.sel.length - 1]);
  if (!o) { el.innerHTML = '<div class="empty">Nothing selected.<br>Click an object, or drag a box around several.</div>'; return; }
  const tris = triangulate(o.mesh).length, problem = validate(o.mesh), closed = isClosed(o.mesh);
  let editInfo = '', uvSect = '';
  if (st.level === 'edit') {
    const s = csel(st, o.id);
    const counts = editObjects(st).reduce((a, x) => { const q = csel(st, x.id); a.v += q.verts.length; a.e += q.edges.length; a.f += q.faces.length; return a; }, { v: 0, e: 0, f: 0 });
    editInfo = `<div class="sect"><h4>Selection</h4><div class="kv"><span>Vertices</span><span>${counts.v}</span><span>Edges</span><span>${counts.e}</span><span>Faces</span><span>${counts.f}</span></div></div>`;
    if (s.faces.length) {
      const f = o.mesh.f[s.faces[s.faces.length - 1]];
      const u = { ...DEFAULT_UV, ...(f?.uv || {}) };
      uvSect = `<div class="sect"><h4>Texture <span class="h4-note">${s.faces.length} face${s.faces.length > 1 ? 's' : ''}</span></h4>
        <div class="uv-row"><div class="uv-preview">${uvPreview(u)}</div><div class="kv">
          <span>Mapping</span><span>${escapeHtml({ world: 'World', fit: 'Fit', align: 'Face', hotspot: 'Hotspot' }[u.mode] || u.mode)}</span>${u.mode === 'hotspot' || (MATERIALS[f.m] || {}).hotspot ? `<span>Hotspot</span><span>${hotspotUV(worldVerts(o), f).rect.name}</span>` : ''}
          <span>Scale</span><span>${u.scale[0].toFixed(2)} × ${u.scale[1].toFixed(2)}</span>
          <span>Offset</span><span>${u.offset[0].toFixed(2)}, ${u.offset[1].toFixed(2)}</span>
          <span>Rotation</span><span>${u.rot.toFixed(0)}°</span></div></div>
        <div class="uv-buttons"><button data-act="hotspot">Hotspot</button><button data-act="uvWorld">World</button><button data-act="uvAlign">Face</button><button data-act="uvFit">Fit</button><button data-act="uvEdit">Adjust…</button></div></div>`;
    }
  }
  const mats = [...new Set(o.mesh.f.map(f => f.m))];
  el.innerHTML = `
    <div class="sect"><div class="obj-title">${icon('box')}<span class="name">${escapeHtml(o.name)}</span><span class="kind">${st.sel.length > 1 ? `+${st.sel.length - 1} more` : 'Mesh'}</span></div></div>
    <div class="sect"><h4>Transform</h4>${vec('Position', 'pos', o.pos, 0.01, 'Where the pivot is. Moves the whole object.')}${vec('Rotation', 'rot', o.rot, 0.5)}${vec('Scale', 'scl', o.scl, 0.01)}</div>
    <div class="sect"><h4>Origin <button class="h4-btn" data-act="pivotEdit" data-tip="Edit Pivot|D|Drag the gizmo to move only the origin">${icon('pivot', 'sm')}Edit</button><button class="h4-btn" data-act="origin" data-tip="Set Origin||Bottom, center, world or 3D cursor">${icon('align', 'sm')}Set…</button></h4>
      ${vec('Pivot', 'pivot', o.pos, 0.01, 'Type a new pivot position: the geometry stays where it is.')}</div>
    ${editInfo}${uvSect}
    <div class="sect"><h4>Surface</h4>${mats.map(m => `<div class="swatch-row" style="margin:3px 0"><span class="swatch" style="background:${(MATERIALS[m] || MATERIALS.Blockout).base}"></span><span>${escapeHtml(m)}</span></div>`).join('')}</div>
    <div class="sect"><h4>Mesh</h4><div class="kv"><span>Vertices</span><span>${o.mesh.v.length}</span><span>Faces</span><span>${o.mesh.f.length}</span>
      <span>Triangles</span><span>${tris}</span><span>Closed</span><span class="${closed ? 'ok' : ''}">${closed ? 'Yes' : 'No'}</span>
      <span>Status</span><span class="${problem ? 'bad' : 'ok'}">${escapeHtml(problem || 'Valid')}</span></div></div>`;
}

// Tiny UV view: a unit square with the texture grid transformed by the face's UV settings.
function uvPreview(u) {
  const r = u.rot * Math.PI / 180, c = Math.cos(r), s = Math.sin(r);
  const sx = 1 / u.scale[0], sy = 1 / u.scale[1];
  const m = `matrix(${c * sx} ${-s * sy} ${s * sx} ${c * sy} ${u.offset[0] * 28} ${-u.offset[1] * 28})`;
  return `<svg width="56" height="56" viewBox="-28 -28 56 56"><defs><clipPath id="uvc"><rect x="-26" y="-26" width="52" height="52" rx="2"/></clipPath></defs>
    <rect x="-26" y="-26" width="52" height="52" rx="2" fill="#141414" stroke="#3a3a3a"/>
    <g clip-path="url(#uvc)"><g transform="${m}">${[...Array(9)].map((_, i) => `<line x1="${(i - 4) * 14}" y1="-80" x2="${(i - 4) * 14}" y2="80" stroke="#5a5f64" stroke-width="1"/><line x1="-80" y1="${(i - 4) * 14}" x2="80" y2="${(i - 4) * 14}" stroke="#5a5f64" stroke-width="1"/>`).join('')}
    <rect x="0" y="-14" width="14" height="14" fill="#f58020" opacity=".55"/></g></g></svg>`;
}

export function renderMaterials() {
  const el = document.querySelector('#materials');
  el.innerHTML = Object.entries(MATERIALS).map(([name]) => `<div class="mat" data-mat="${name}" data-tip="${name}||Drag onto a face. Onto a selected face in Edit mode fills the whole selection.">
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
  document.querySelector('#stats').innerHTML = `<span>${app.isDirty() ? '<b class="unsaved">Unsaved</b>' : 'Saved'}</span><span>Objects <b>${st.objects.length}</b></span><span>Faces <b>${faces}</b></span><span>Tris <b>${tris}</b></span>`;
}
