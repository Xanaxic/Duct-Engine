// Header dropdowns (orientation, pivot, snap, soft selection, shading, overlays) and the main menu bar.
import { openMenu, closeMenu, renderHelp } from './chrome.js';
import { COMMANDS, commandReason, runCommand } from '../commands/registry.js';

function toggleItem(label, on, run, key = '') { return { label, key, on, check: true, run }; }

export function installHeader(app) {
  app.cycleShading = () => {
    const v = app.state.view, order = ['solid', 'material', 'wire'];
    v.shade = order[(order.indexOf(v.shade) + 1) % order.length];
    app.changed();
  };

  const v = () => app.state.view;
  const dropdowns = {
    space: () => ({ title: 'Orientation', items: [
      toggleItem('Global', v().space === 'world', () => { v().space = 'world'; app.changed(); }),
      toggleItem('Local', v().space === 'local', () => { v().space = 'local'; app.changed(); }),
    ] }),
    pivot: () => ({ title: 'Pivot Point', items: [
      toggleItem('Median Point', v().pivot === 'median', () => { v().pivot = 'median'; app.changed(); }),
      toggleItem('Active Element', v().pivot === 'active', () => { v().pivot = 'active'; app.changed(); }),
      toggleItem('Individual Origins', v().pivot === 'origin', () => { v().pivot = 'origin'; app.changed(); }),
      toggleItem('3D Cursor', v().pivot === 'cursor', () => { v().pivot = 'cursor'; app.changed(); }),
    ] }),
    snap: () => ({ title: 'Snap', items: [
      toggleItem('Snap to Grid', v().snapTo === 'grid', () => { v().snapTo = 'grid'; v().snap = true; app.changed(); }),
      toggleItem('Snap to Vertex', v().snapTo === 'vertex', () => { v().snapTo = 'vertex'; v().snap = true; app.changed(); }),
      '-',
      ...[0.01, 0.02, 0.04, 0.08, 0.16, 0.32, 0.64, 1, 2].map(s => toggleItem(s < 1 ? `${Math.round(s * 100)} cm` : `${s} m`, Math.abs(s - v().grid) < 1e-9,
        () => { v().grid = s; app.r.grid.material.uniforms.uMinor.value = s; app.changed(); })),
    ] }),
    soft: () => ({ title: 'Soft Selection', items: [
      toggleItem('Enabled', v().soft, () => { v().soft = !v().soft; app.changed(); }, 'O'),
      { slider: true, label: 'Radius', min: 0.1, max: 20, step: 0.1, value: v().softRadius, set: x => { v().softRadius = x; app.changed(); } },
    ] }),
    overlays: () => ({ title: 'Overlays', items: [
      toggleItem('Grid', v().gridOn, () => { v().gridOn = !v().gridOn; app.r.grid.visible = v().gridOn; app.changed(); }),
      toggleItem('Object Edges', v().edges, () => { v().edges = !v().edges; app.changed(); }),
      toggleItem('Triangles', v().tris, () => { v().tris = !v().tris; app.changed(); }, 'Ctrl+Shift+T'),
      toggleItem('Statistics', v().stats, () => { v().stats = !v().stats; app.changed(); }),
      toggleItem('Player Scale (1.80 m)', v().player, () => { v().player = !v().player; app.changed(); }, 'P'),
      '-',
      toggleItem('Ghost outside Isolate', v().ghost, () => { v().ghost = !v().ghost; app.changed(); }),
    ] }),
  };

  function openDrop(btn) {
    const which = btn.dataset.drop;
    if (which === 'soft' && app.state.level !== 'edit') { app.flash('Soft selection works in Edit mode'); return; }
    const { title, items } = dropdowns[which]();
    const r = btn.getBoundingClientRect();
    btn.classList.add('open');
    const menu = openMenu({ x: r.left, y: r.bottom + 3, align: 'below', title, items, keepOpen: true, onPick: it => it.run?.() });
    const clear = () => { btn.classList.remove('open'); window.removeEventListener('mousedown', clear, true); };
    setTimeout(() => window.addEventListener('mousedown', clear, true));
    void menu;
  }

  document.addEventListener('click', e => {
    const drop = e.target.closest('[data-drop]');
    if (drop) { openDrop(drop); return; }
    const shade = e.target.closest('[data-shade]')?.dataset.shade;
    if (shade) { app.state.view.shade = shade; app.changed(); return; }
    if (e.target.closest('#snap-btn')) { app.state.view.snap = !app.state.view.snap; app.changed(); return; }
    if (e.target.closest('#soft-btn')) {
      if (app.state.level !== 'edit') { app.flash('Soft selection works in Edit mode'); return; }
      app.state.view.soft = !app.state.view.soft; app.changed(); return;
    }
    if (e.target.closest('#xray-btn')) { app.state.view.xray = !app.state.view.xray; app.changed(); return; }
    const menu = e.target.closest('[data-menu]');
    if (menu) mainMenu(menu);
  });

  // Main menu bar, built from the same commands.
  const c = (id, label) => {
    const cm = COMMANDS[id];
    return { label: label || cm.label, icon: cm.icon, key: cm.key, disabled: Boolean(commandReason(app, id)), run: () => runCommand(app, id) };
  };
  const menus = {
    file: () => [
      { label: 'New Scene', icon: 'plus', key: 'Ctrl+N', run: () => app.files.newScene() },
      { label: 'Open…', icon: 'open', key: 'Ctrl+O', run: () => app.files.open() },
      { label: 'Save', icon: 'save', key: 'Ctrl+S', run: () => app.files.save() },
      { label: 'Save As…', icon: 'save', key: 'Ctrl+Shift+S', run: () => app.files.save(true) },
      '-',
      { label: 'Export OBJ…', icon: 'export', run: () => app.files.exportObj() },
      { label: 'Load Example Level', icon: 'scene', run: () => app.loadExample() },
    ],
    edit: () => [
      { label: 'Undo', icon: 'undo', key: 'Ctrl+Z', run: () => app.undo(), disabled: !app.history.at },
      { label: 'Redo', icon: 'redo', key: 'Ctrl+Y', run: () => app.redo(), disabled: app.history.at >= app.history.stack.length },
      '-', c('duplicate'), c('delete'), '-', c('join'), c('split'), c('mirror'), c('apply'), c('origin', 'Set Origin'),
    ],
    create: () => ['block', 'wedge', 'stairs', 'arch', 'cylinder', 'pipe', 'sphere', 'terrain'].map(id => c(id)),
    select: () => [c('all'), c('none'), c('invert'), '-', c('linked'), c('loop'), c('ring'), c('grow'), c('shrink')],
    mesh: () => [c('extrude'), c('inset'), c('bevel'), c('loopcut'), c('knife'), c('spin'), '-', c('bridge'), c('sew'), c('fill'), c('merge'), '-', c('clip'), c('sculpt'), '-', c('uvWorld'), c('uvFit'), c('uvEdit')],
    view: () => [c('frame'), c('frameAll'), c('isolate'), '-', c('hide'), c('unhide'), '-',
      { label: 'Cycle Shading', icon: 'shading', key: 'Z', run: () => app.cycleShading() },
      { label: 'X-Ray', icon: 'xray', key: 'Alt+Z', run: () => { app.state.view.xray = !app.state.view.xray; app.changed(); } }],
    help: () => [{ label: 'Keyboard Shortcuts', icon: 'keyboard', key: '?', run: () => renderHelp(true) }],
  };
  function mainMenu(btn) {
    closeMenu();
    const r = btn.getBoundingClientRect();
    btn.classList.add('open');
    openMenu({ x: r.left, y: r.bottom + 2, align: 'below', items: menus[btn.dataset.menu](), onPick: it => it.run?.() });
    const clear = () => { btn.classList.remove('open'); window.removeEventListener('mousedown', clear, true); };
    setTimeout(() => window.addEventListener('mousedown', clear, true));
  }
}
