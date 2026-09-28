// Right-click context menus and sub-menus. Items reference commands by id so labels, keys and
// disabled states always match the toolbox and the keyboard.
import { COMMANDS, commandReason, runCommand } from './registry.js';
import { deleteItems, mergeItems, separateItems } from './actions.js';
import { openMenu } from '../ui/chrome.js';

const cmd = (app, id, over = {}) => {
  const c = COMMANDS[id];
  const why = commandReason(app, id);
  return { label: over.label || c.label, icon: c.icon, key: c.key, disabled: Boolean(why), why, run: () => runCommand(app, id, over.ctx) };
};

export function contextItems(app) {
  const st = app.state;
  if (st.level === 'object') {
    if (!st.sel.length) {
      return { title: 'Scene', items: [cmd(app, 'block'), cmd(app, 'terrain'), cmd(app, 'cylinder'), '-', cmd(app, 'all'), cmd(app, 'unhide'), '-', cmd(app, 'frameAll')] };
    }
    const one = st.sel.length === 1 ? st.objects.find(o => o.id === st.sel[0])?.name : `${st.sel.length} objects`;
    return { title: one, items: [
      cmd(app, 'toggleLevel', { label: 'Edit Mesh' }), cmd(app, 'duplicate'), '-',
      cmd(app, 'hollow'), cmd(app, 'opening'), cmd(app, 'clip'), cmd(app, 'sculpt'), cmd(app, 'hotspotObject'), '-',
      cmd(app, 'join'), cmd(app, 'split'), cmd(app, 'mirror'), cmd(app, 'drop'), '-',
      cmd(app, 'origin', { label: 'Set Origin…' }), cmd(app, 'pivotEdit'), cmd(app, 'apply'), '-',
      cmd(app, 'isolate'), cmd(app, 'hide'), cmd(app, 'delete'),
    ] };
  }
  const byComp = {
    vert: ['Vertex', ['merge', 'connect', 'weld', 'sew', 'spin', '-', 'knife', 'loopcut', '-', 'separate', 'delete']],
    edge: ['Edge', ['bevel', 'loopcut', 'knife', '-', 'bridge', 'sew', 'fill', 'spin', '-', 'ring', 'loop', '-', 'dissolve', 'delete']],
    face: ['Face', ['extrude', 'inset', 'bevel', 'subdivide', '-', 'bridge', 'fill', 'flip', 'triangulate', '-', 'hotspot', 'uvWorld', 'uvFit', 'uvEdit', '-', 'dupfaces', 'separate', 'delete']],
  }[st.comp];
  return { title: `${byComp[0]} menu`, items: [...byComp[1].map(id => id === '-' ? '-' : cmd(app, id)), '-', cmd(app, 'toggleLevel', { label: 'Object Mode' })] };
}

export function openContextMenu(app, x, y) {
  const { title, items } = contextItems(app);
  // Trim leading / doubled separators produced by filtering.
  const clean = items.filter((it, i, arr) => it !== '-' || (i > 0 && arr[i - 1] !== '-' && i < arr.length - 1));
  openMenu({ x, y, title, items: clean, align: 'context', onPick: it => it.run?.() });
}

// Sub-menus opened by commands (X, M, P ...).
export function openCommandMenu(app, which, ctx = {}) {
  const x = ctx.x ?? app.mouse.x, y = ctx.y ?? app.mouse.y;
  const lists = { delete: ['Delete', deleteItems(app)], merge: ['Merge', mergeItems(app)], separate: ['Separate', separateItems(app)] };
  const [title, items] = lists[which];
  openMenu({ x, y, title, items, avoid: app.selectionScreenRect(), onPick: it => it.run?.() });
}
