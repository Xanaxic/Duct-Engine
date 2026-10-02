// Tooltip, menus, toast, status bar, op panel, cursor readout, help overlay.
import { icon } from '../icons.js';

const htmlEntities = { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' };
// Encode only at HTML sinks; document strings and data attributes retain their original values.
export const escapeHtml = value => String(value).replace(/[&<>"']/g, ch => htmlEntities[ch]);

export function installTooltip() {
  const tip = document.querySelector('#tooltip');
  let timer = null, current = null;
  const show = el => {
    const [title, key, desc] = (el.dataset.tip || '').split('|');
    tip.innerHTML = `<div class="t"><span>${escapeHtml(title)}</span>${key ? `<span class="kbd">${escapeHtml(key)}</span>` : ''}</div>${desc ? `<div class="d ${el.dataset.warn ? 'warn' : ''}">${escapeHtml(desc)}</div>` : ''}`;
    const r = el.getBoundingClientRect();
    tip.classList.add('on');
    const tw = tip.offsetWidth, th = tip.offsetHeight;
    let x = r.left + r.width / 2 - tw / 2, y = r.bottom + 6;
    if (y + th > innerHeight - 4) y = r.top - th - 6;
    if (r.left < 60 && r.height > 28) { x = r.right + 8; y = r.top + r.height / 2 - th / 2; }
    tip.style.left = `${Math.max(4, Math.min(innerWidth - tw - 4, x))}px`;
    tip.style.top = `${Math.max(4, y)}px`;
  };
  document.addEventListener('mouseover', e => {
    const inMenu = e.target.closest('.menu');
    const el = inMenu && !e.target.closest('.item.disabled') ? null : e.target.closest('[data-tip]');
    if (el === current) return;
    current = el;
    clearTimeout(timer);
    tip.classList.remove('on');
    if (el) timer = setTimeout(() => show(el), tip.dataset.warm ? 80 : 420);
  });
  document.addEventListener('mousedown', () => { clearTimeout(timer); tip.classList.remove('on'); });
  // Once one tooltip showed, neighbours show fast (like a real toolbar).
  tip.addEventListener('transitionend', () => { tip.dataset.warm = tip.classList.contains('on') ? '1' : ''; });
}

// Range sliders run 0..1000. 'log' sliders map exponentially so small brushes and weak strengths get as much travel
// as big ones; anything else is linear (snapped to `step` when given).
export function sliderPos(p, v) {
  const t = p.slider === 'log' ? Math.log(v / p.min) / Math.log(p.max / p.min) : (v - p.min) / (p.max - p.min);
  return Math.round(Math.min(1, Math.max(0, t)) * 1000);
}
export function sliderVal(p, pos) {
  const t = pos / 1000;
  const v = p.slider === 'log' ? p.min * (p.max / p.min) ** t : p.min + (p.max - p.min) * t;
  return p.step ? Math.round(v / p.step) * p.step : v;
}
const sliderText = (p, v) => (p.fmt ? p.fmt(v) : Number(v).toFixed(2));

// Popup menu. Opens with the first item under the cursor; never covers `avoid` (a screen rect).
export function openMenu({ x, y, title, items, avoid, onPick, align = 'cursor', keepOpen = false }) {
  closeMenu();
  const layer = document.querySelector('#menu-layer');
  const el = document.createElement('div');
  el.className = 'menu';
  const firstReal = items.findIndex(it => it !== '-' && !it.disabled && !it.slider);
  el.innerHTML = (title ? `<div class="title">${escapeHtml(title)}</div>` : '') + items.map((it, i) => {
    if (it === '-') return '<div class="rule"></div>';
    // slider: true = plain native range in real units; 'log' / 'lin' = mapped 0..1000 (see sliderPos).
    if (it.slider) {
      const range = it.slider === true ? `min="${it.min}" max="${it.max}" step="${it.step}" value="${it.value}"` : `min="0" max="1000" value="${sliderPos(it, it.value)}"`;
      return `<div class="slider" data-i="${i}"><span class="l">${escapeHtml(it.label || '')}</span><input type="range" ${range}><span class="v">${sliderText(it, it.value)}</span></div>`;
    }
    const lead = it.check ? '<span class="check"></span>' : it.icon ? icon(it.icon, 'sm') : '<span style="width:13px"></span>';
    return `<div class="item ${it.disabled ? 'disabled' : ''} ${it.on ? 'on' : ''} ${i === firstReal && align === 'cursor' ? 'hot' : ''}" data-i="${i}"${it.why ? ` data-tip="${escapeHtml(it.label)}||${escapeHtml(it.why)}" data-warn="1"` : ''}>${lead}<span>${escapeHtml(it.label)}</span>${it.key ? `<span class="k">${escapeHtml(it.key)}</span>` : ''}</div>`;
  }).join('');
  for (const sl of el.querySelectorAll('.slider')) {
    const it = items[Number(sl.dataset.i)], input = sl.querySelector('input'), out = sl.querySelector('.v');
    input.addEventListener('input', () => { const v = it.slider === true ? Number(input.value) : sliderVal(it, Number(input.value)); out.textContent = sliderText(it, v); it.set(v); });
    input.addEventListener('mousedown', e => e.stopPropagation());
  }
  layer.appendChild(el);
  const w = el.offsetWidth, h = el.offsetHeight;
  const first = el.querySelector('.item.hot') || el.querySelector('.item');
  let left = x, top = y;
  // 'cursor': the first item sits under the pointer (one click confirms). 'context': menu opens just below-right
  // of the pointer like every desktop context menu, which keeps long menus readable.
  if (align === 'cursor' && first) { left = x - 26; top = y - first.offsetTop - first.offsetHeight / 2; }
  if (align === 'context') { left = x + 2; top = y + 2; if (top + h > innerHeight - 4) top = Math.max(4, y - h - 2); }
  if (avoid) {
    const hitsAvoid = !(left + w < avoid.left || left > avoid.right || top + h < avoid.top || top > avoid.bottom);
    if (hitsAvoid) {
      // Place it beside the selection, on whichever side has room.
      left = avoid.right + 14 + w < innerWidth ? avoid.right + 14 : avoid.left - w - 14;
    }
  }
  el.style.left = `${Math.max(4, Math.min(innerWidth - w - 4, left))}px`;
  el.style.top = `${Math.max(4, Math.min(innerHeight - h - 4, top))}px`;
  const pick = i => {
    const it = items[i];
    if (!it || it === '-' || it.disabled || it.slider) return;
    closeMenu(); onPick(it);
  };
  void keepOpen;
  el.addEventListener('mousedown', e => { e.stopPropagation(); const item = e.target.closest('.item'); if (item) pick(Number(item.dataset.i)); });
  el.addEventListener('mousemove', e => { const item = e.target.closest('.item'); el.querySelectorAll('.item').forEach(n => n.classList.toggle('hot', n === item)); });
  const onKey = e => {
    if (e.code === 'Escape') { closeMenu(); e.preventDefault(); e.stopPropagation(); return; }
    const n = Number(e.key);
    const real = items.map((it, i) => it !== '-' ? i : -1).filter(i => i >= 0);
    if (n >= 1 && n <= real.length) { e.preventDefault(); e.stopPropagation(); pick(real[n - 1]); }
    if (e.code === 'Enter') { const hot = el.querySelector('.item.hot'); if (hot) { e.preventDefault(); e.stopPropagation(); pick(Number(hot.dataset.i)); } }
  };
  const onDown = e => { if (!el.contains(e.target)) { closeMenu(); e.stopPropagation(); e.preventDefault(); } };
  setTimeout(() => { window.addEventListener('keydown', onKey, true); window.addEventListener('mousedown', onDown, true); });
  el._cleanup = () => { window.removeEventListener('keydown', onKey, true); window.removeEventListener('mousedown', onDown, true); };
  return el;
}

export function closeMenu() {
  for (const m of document.querySelectorAll('#menu-layer .menu')) { m._cleanup?.(); m.remove(); }
}
export const menuOpen = () => Boolean(document.querySelector('#menu-layer .menu'));

let toastTimer = null;
export function toast(html) {
  const el = document.querySelector('#toast');
  el.innerHTML = html;
  el.classList.remove('hidden');
  el.style.animation = 'none'; void el.offsetWidth; el.style.animation = '';
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => el.classList.add('hidden'), 1600);
}

export function renderStatus(app) {
  const el = document.querySelector('#status');
  const hints = app.statusHints();
  el.innerHTML = hints.map(h => typeof h === 'string'
    ? `<span class="msg ${app.warnMsg ? 'warn' : ''}">${escapeHtml(h)}</span>`
    : h.verb ? `<span class="verb">${escapeHtml(h.verb)}</span>` : `<span class="hint"><span class="kbd">${escapeHtml(h.k)}</span>${escapeHtml(h.t)}</span>`).join('');
}

export function renderOpPanel(app) {
  const el = document.querySelector('#op-panel');
  const active = document.activeElement;
  const focused = active && el.contains(active) ? active.dataset.op : null;
  const keepValue = focused ? active.value : '';
  const L = app.tools.last;
  const live = app.tools.t;
  const src = live && live.d.params?.length ? { d: live.d, p: live.p, field: live.field, typed: live.typed, live: true } : L && app.history.at === L.at ? { d: L.d, p: L.p } : null;
  if (!src) { el.classList.add('hidden'); return; }
  el.classList.remove('hidden');
  // Mid-drag on one of our sliders: the input handler updates it in place; a rebuild would drop the drag.
  if (active?.type === 'range' && el.contains(active)) return;
  const fields = src.d.params.filter(p => !p.hidden);
  el.innerHTML = `<header>${icon(src.d.icon || 'transform', 'sm')}<span>${src.d.name}</span><span class="tag">${src.live ? 'LIVE' : 'ADJUST'}</span></header>
    <div class="fields">${fields.map((p, i) => p.options
      ? `<div class="f"><label>${p.label}</label><div class="toggle-row">${p.options.map(o => `<button data-opt="${p.key}:${o}" class="${src.p[p.key] === o ? 'on' : ''}">${o}</button>`).join('')}</div></div>`
      : p.slider
      ? `<div class="f"><label>${p.label}</label><div class="rng"><input type="range" data-oprange="${p.key}" min="0" max="1000" value="${sliderPos(p, src.p[p.key])}"><span class="v">${sliderText(p, src.p[p.key])}</span></div></div>`
      : `<div class="f"><label>${p.label}</label><div class="num" ${src.live && src.field === i ? 'style="border-color:var(--accent)"' : ''}>
          <input data-op="${p.key}" data-step="${p.step}" ${p.int ? 'data-int="1"' : ''} value="${escapeHtml(fmt(src.p[p.key], p))}" spellcheck="false"></div></div>`).join('')}</div>`;
  // Don't clobber a field the user is typing in.
  if (focused) { const f = el.querySelector(`input[data-op="${focused}"]`); if (f) { f.focus(); f.value = keepValue; } }
}

const fmt = (v, p) => typeof v !== 'number' ? String(v ?? '') : p.int ? String(Math.round(v)) : `${v.toFixed(p.unit === 'm' ? 3 : 2)}`;

export function renderHelp(show) {
  let el = document.querySelector('.help');
  if (!show) { el?.remove(); return; }
  if (el) return;
  el = document.createElement('div');
  el.className = 'help';
  const S = (title, rows) => `<div><h5>${title}</h5>${rows.map(([k, t]) => `<div class="line"><span>${t}</span><span class="kbd">${k}</span></div>`).join('')}</div>`;
  el.innerHTML = `<h3>Keyboard &amp; mouse</h3>
    ${S('View', [['MMB drag', 'Orbit'], ['Shift+MMB', 'Pan'], ['Wheel', 'Zoom'], ['RMB drag + WASD QE', 'Fly'], ['F / Home', 'Frame selection / all'], ['/', 'Isolate'], ['Z', 'Cycle shading'], ['Alt+Z', 'X-Ray'], ['Ctrl+Shift+T', 'Triangles'], ['P', 'Player scale']])}
    ${S('Anywhere', [['RMB click', 'Context menu'], ['Tab', 'Object / Edit'], ['G R S', 'Free move / rotate / scale'], ['Q W E T', 'Gizmo tools'], ['A / Alt+A', 'Select all / none'], ['Ctrl+Z / Ctrl+Y', 'Undo / Redo'], ['Ctrl+S / Ctrl+O', 'Save / Open'], ['Shift+S', 'Sculpt'], ['C', 'Clip'], ['?', 'This help']])}
    ${S('Object mode', [['B', 'Block'], ['H', 'Hollow'], ['O', 'Opening'], ['D', 'Edit pivot'], ['Ctrl+D', 'Duplicate'], ['Ctrl+J / Ctrl+Shift+J', 'Join / Split'], ['Ctrl+M', 'Mirror'], ['Ctrl+A', 'Apply transform'], ['End', 'Drop to floor'], ['Shift+H / Alt+H', 'Hide / Unhide'], ['X', 'Delete']])}
    ${S('Edit mode', [['1 2 3', 'Vertex / Edge / Face'], ['Alt+Click', 'Loop'], ['Ctrl+Alt+Click', 'Ring'], ['L', 'Linked'], ['Ctrl + / −', 'Grow / Shrink'], ['E', 'Extrude'], ['I', 'Inset'], ['Ctrl+B', 'Bevel'], ['Ctrl+R', 'Loop cut'], ['K', 'Knife'], ['M', 'Merge'], ['J', 'Connect'], ['Shift+F', 'Fill'], ['Shift+D', 'Duplicate faces'], ['P', 'Separate'], ['U', 'UV transform'], ['O', 'Soft selection'], ['X', 'Delete / Dissolve']])}
    ${S('While transforming', [['X Y Z', 'Axis (twice = local)'], ['Shift+X', 'Plane'], ['0-9 . −', 'Type a value'], ['Ctrl', 'Toggle snap'], ['O / Wheel', 'Soft on / radius'], ['Click / Enter', 'Confirm'], ['Esc / RMB', 'Cancel']])}
    ${S('Sculpt', [['Drag', 'Paint'], ['1-5', 'Raise / Lower / Smooth / Flatten / Noise'], ['F', 'Size the brush (move, click)'], ['Ctrl+F', 'Inner ring'], ['Shift+F', 'Strength'], ['Ctrl / Shift+Wheel', 'Radius / Inner'], ['RMB', 'Brush menu'], ['Ctrl+Z', 'Undo stroke'], ['Shift / Ctrl', 'Smooth / Invert'], ['Enter / Esc', 'Finish']])}`;
  document.querySelector('#viewport').appendChild(el);
}
