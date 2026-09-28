// Command registry: every user action defined once — label, icon, shortcut, where it applies, why it is disabled,
// and what it does. Toolbox, right-click menus, the main menu bar and the keyboard all read from this table.
import * as A from './actions.js';
import { OBJECT_ACTIONS } from '../tools/objectops.js';
import { csel, editObjects } from '../doc.js';

const selObjs = st => st.objects.filter(o => st.sel.includes(o.id));
const compCount = st => editObjects(st).reduce((n, o) => { const s = csel(st, o.id); return n + s.verts.length + s.edges.length + s.faces.length; }, 0);

// Tool-backed commands (interactive verbs / create tools) start through app.tools.
const tool = (id, label, icon, key, extra = {}) => ({ id, label, icon, key, tool: id, ...extra });

export const COMMANDS = {
  // ---------- Create (object level)
  block: tool('block', 'Block', 'block', 'B', { level: 'object', group: 'create', tip: 'Drag a footprint on the grid, raise the height. Type numbers, Tab between fields.' }),
  wedge: tool('wedge', 'Ramp', 'wedge', '', { level: 'object', group: 'create', tip: 'Ramp rising toward the far end of the drag.' }),
  stairs: tool('stairs', 'Stairs', 'stairs', '', { level: 'object', group: 'create', tip: 'Solid stairs. Wheel changes the step count.' }),
  arch: tool('arch', 'Arch', 'arch', '', { level: 'object', group: 'create', tip: 'Wall with a round opening. Wheel changes smoothness.' }),
  cylinder: tool('cylinder', 'Cylinder', 'cylinder', '', { level: 'object', group: 'create', tip: 'Pillar. Wheel changes segments.' }),
  pipe: tool('pipe', 'Pipe', 'pipe', '', { level: 'object', group: 'create', tip: 'Hollow tube.' }),
  sphere: tool('sphere', 'Sphere', 'sphere', '', { level: 'object', group: 'create', tip: 'Sphere sitting on the grid.' }),
  terrain: tool('terrain', 'Terrain', 'terrain', '', { level: 'object', group: 'create', tip: 'Subdivided ground patch ready to sculpt.' }),
  // ---------- Shape (object level)
  hollow: tool('hollow', 'Hollow', 'hollow', 'H', { level: 'object', group: 'shape', tip: 'Turn a block into a room. Move the mouse to set the wall thickness.' }),
  opening: tool('opening', 'Opening', 'opening', 'O', { level: 'object', group: 'shape', tip: 'Drag a rectangle on a wall. Near the floor it becomes a door.' }),
  clip: tool('clip', 'Clip', 'clip', 'C', { group: 'shape', any: true, tip: 'Drag a line across the objects to slice them. Keep front, back or both.' }),
  sculpt: tool('sculpt', 'Sculpt', 'sculpt', 'Shift+S', { group: 'shape', any: true, tip: 'Paint the surface: raise, lower, smooth, flatten, noise. Hammer-style displacement.' }),
  // ---------- Arrange (object level)
  duplicate: { id: 'duplicate', label: 'Duplicate', icon: 'copy', key: 'Ctrl+D', level: 'object', group: 'arrange', tip: 'Copy the selection and move it.',
    reason: st => st.sel.length ? '' : 'Select an object', run: app => A.duplicate(app) },
  join: { ...fromObjectAction('join'), group: 'arrange' },
  split: { ...fromObjectAction('split'), group: 'arrange' },
  mirror: { ...fromObjectAction('mirror'), group: 'arrange', panel: true },
  drop: { ...fromObjectAction('drop'), group: 'arrange' },
  apply: { ...fromObjectAction('apply'), group: 'arrange' },
  origin: { ...fromObjectAction('origin'), group: 'arrange', panel: true },
  pivotEdit: { id: 'pivotEdit', label: 'Edit Pivot', icon: 'pivot', key: 'D', level: 'object', group: 'arrange',
    tip: 'Hold D (or toggle) and drag the gizmo to move only the pivot, not the object.', reason: st => st.sel.length === 1 ? '' : 'Select one object',
    run: app => app.togglePivotEdit() },
  // ---------- Select (edit level)
  loop: { id: 'loop', label: 'Loop', icon: 'loop', key: 'Alt+Click', level: 'edit', group: 'select', tip: 'Extend the last selected edge or face into its loop.',
    reason: st => st.comp === 'vert' ? 'Loop works on edges or faces' : compCount(st) ? '' : 'Select an edge or face first', run: app => A.loopFromSelection(app) },
  ring: { id: 'ring', label: 'Ring', icon: 'ring', key: 'Ctrl+Alt+Click', level: 'edit', group: 'select', tip: 'Select the parallel edge ring.',
    reason: st => st.comp !== 'edge' ? 'Ring works on edges (2)' : compCount(st) ? '' : 'Select an edge first', run: app => A.loopFromSelection(app, true) },
  linked: { id: 'linked', label: 'Linked', icon: 'linked', key: 'L', level: 'edit', group: 'select', tip: 'Everything connected to the selection. L selects under the cursor.',
    reason: st => compCount(st) ? '' : 'Select something first', run: app => A.linkedFromSelection(app) },
  grow: { id: 'grow', label: 'Grow', icon: 'grow', key: 'Ctrl++', level: 'edit', group: 'select', tip: 'Grow the selection one step.',
    reason: st => compCount(st) ? '' : 'Select something first', run: app => A.growSel(app) },
  shrink: { id: 'shrink', label: 'Shrink', icon: 'shrink', key: 'Ctrl+-', level: 'edit', group: 'select', tip: 'Shrink the selection one step.',
    reason: st => compCount(st) ? '' : 'Select something first', run: app => A.growSel(app, true) },
  all: { id: 'all', label: 'All', icon: 'select', key: 'A', group: 'select', any: true, tip: 'Select all. Press again to deselect.', run: app => A.selectAll(app) },
  invert: { id: 'invert', label: 'Invert', icon: 'select', key: 'Ctrl+I', any: true, tip: 'Invert the selection.', run: app => A.invert(app) },
  none: { id: 'none', label: 'None', icon: 'select', key: 'Alt+A', any: true, tip: 'Deselect everything.', run: app => A.selectNone(app) },
  // ---------- Shape (edit level)
  extrude: tool('extrude', 'Extrude', 'extrude', 'E', { level: 'edit', group: 'model', tip: 'Pull faces out along their normal.' }),
  inset: tool('inset', 'Inset', 'inset', 'I', { level: 'edit', group: 'model', tip: 'Inset faces to make a border.' }),
  bevel: tool('bevel', 'Bevel', 'bevel', 'Ctrl+B', { level: 'edit', group: 'model', tip: 'Round selected edges. Wheel changes segments.' }),
  loopcut: tool('loopcut', 'Loop Cut', 'loopcut', 'Ctrl+R', { level: 'edit', group: 'model', tip: 'Hover an edge ring, wheel for cuts, click, slide, click.' }),
  knife: tool('knife', 'Knife', 'knife', 'K', { level: 'edit', group: 'model', tip: 'Drag a line across the mesh to cut new edges (only selected faces if any).' }),
  subdivide: tool('subdivide', 'Subdivide', 'subdivide', '', { level: 'edit', group: 'model', tip: 'Split the selected faces into smaller ones.' }),
  spin: tool('spin', 'Spin', 'spin', '', { level: 'edit', group: 'model', tip: 'Sweep the selected edges around the pivot. Angle, steps and axis in the panel.' }),
  // ---------- Connect (edit level)
  bridge: tool('bridge', 'Bridge', 'bridge', '', { level: 'edit', group: 'connect', tip: 'Connect two faces with a tunnel.' }),
  sew: tool('sew', 'Sew', 'sew', '', { level: 'edit', group: 'connect', tip: 'Close the gap between two open borders (pulls one border onto the other).' }),
  fill: tool('fill', 'Fill', 'fill', 'Shift+F', { level: 'edit', group: 'connect', tip: 'Close a hole made of open edges.' }),
  connect: tool('connect', 'Connect', 'connect', 'J', { level: 'edit', group: 'connect', tip: 'Cut a face between the last two selected vertices.' }),
  merge: { id: 'merge', label: 'Merge', icon: 'merge', key: 'M', level: 'edit', group: 'connect', tip: 'Merge selected vertices.',
    reason: st => editObjects(st).some(o => csel(st, o.id).verts.length > 1) ? '' : 'Select 2 or more vertices', menu: 'merge' },
  weld: tool('weld', 'Weld', 'weld', '', { level: 'edit', group: 'connect', tip: 'Merge vertices closer than a distance.' }),
  // ---------- Clean up (edit level)
  flip: tool('flip', 'Flip', 'flip', '', { level: 'edit', group: 'clean', tip: 'Flip face normals.' }),
  triangulate: tool('triangulate', 'Triangulate', 'triangulate', 'Ctrl+T', { level: 'edit', group: 'clean', tip: 'Split faces into triangles.' }),
  dupfaces: { id: 'dupfaces', label: 'Duplicate', icon: 'duplicate', key: 'Shift+D', level: 'edit', group: 'clean', tip: 'Copy the selected faces and move them.',
    reason: st => editObjects(st).some(o => csel(st, o.id).faces.length) ? '' : 'Select faces to duplicate', run: app => A.dupFacesThenMove(app) },
  separate: { id: 'separate', label: 'Separate', icon: 'separate', key: 'P', level: 'edit', group: 'clean', tip: 'Split into new objects: selection, loose parts or by material.',
    reason: st => editObjects(st).length ? '' : 'Enter Edit mode first', menu: 'separate' },
  delete: { id: 'delete', label: 'Delete', icon: 'delete', key: 'X', group: 'clean', any: true, tip: 'Delete the selection.',
    reason: st => st.level === 'object' ? (st.sel.length ? '' : 'Select something first') : compCount(st) ? '' : 'Select something first',
    run: app => (app.state.level === 'object' ? A.deleteObjects(app) : null), menu: st => st.level === 'edit' ? 'delete' : null },
  dissolve: { id: 'dissolve', label: 'Dissolve', icon: 'dissolve', key: '', level: 'edit', group: 'clean', tip: 'Remove edges or vertices and join the faces around them.',
    reason: st => compCount(st) ? '' : 'Select something first', menu: 'delete' },
  // ---------- UV (edit level, faces)
  hotspot: tool('hotspot', 'Hotspot', 'hotspot', 'Shift+U', { level: 'edit', group: 'uv', tip: 'Source 2 hotspot texturing: each face gets the trim-sheet rectangle that fits its size — panels, doors and trims, no UV work.' }),
  hotspotObject: { id: 'hotspotObject', label: 'Hotspot', icon: 'hotspot', key: 'Shift+U', level: 'object', group: 'shape',
    tip: 'Hotspot the whole object with the trim sheet: every face picks its best panel or trim.', reason: st => st.sel.length ? '' : 'Select objects to texture',
    run: app => A.hotspotObjects(app) },
  uvWorld: tool('uvWorld', 'World', 'uvworld', '', { level: 'edit', group: 'uv', tip: 'World-aligned mapping: textures stay put when faces move (Hammer style).' }),
  uvFit: tool('uvFit', 'Fit', 'uvfit', '', { level: 'edit', group: 'uv', tip: 'Stretch the texture to fit each face once.' }),
  uvAlign: tool('uvAlign', 'Align', 'uvalign', '', { level: 'edit', group: 'uv', tip: 'Face-aligned mapping on the face plane, keeps texel density.' }),
  uvEdit: tool('uvEdit', 'Transform', 'uvedit', 'U', { level: 'edit', group: 'uv', tip: 'Scale, offset and rotate the texture on the selected faces.' }),
  // ---------- View / scene (global)
  frame: { id: 'frame', label: 'Frame Selection', icon: 'frame', key: 'F', any: true, run: app => A.frame(app) },
  frameAll: { id: 'frameAll', label: 'Frame All', icon: 'view', key: 'Home', any: true, run: app => A.frameAll(app) },
  isolate: { id: 'isolate', label: 'Isolate', icon: 'focus', key: '/', any: true, run: app => A.isolate(app) },
  hide: { id: 'hide', label: 'Hide', icon: 'eyeoff', key: 'Shift+H', level: 'object', reason: st => st.sel.length ? '' : 'Nothing selected', run: app => A.hideSelected(app) },
  unhide: { id: 'unhide', label: 'Unhide All', icon: 'eye', key: 'Alt+H', level: 'object', run: app => A.unhideAll(app) },
  toggleLevel: { id: 'toggleLevel', label: 'Toggle Edit Mode', icon: 'geometry', key: 'Tab', any: true, run: app => A.toggleLevel(app) },
};

function fromObjectAction(id) {
  const a = OBJECT_ACTIONS[id];
  return { id, label: a.name, icon: a.icon, key: a.key, level: 'object', tip: a.tip, reason: a.reason, objectAction: id };
}

// Why a command cannot run right now ('' = it can).
export function commandReason(app, id) {
  const c = COMMANDS[id], st = app.state;
  if (!c) return 'Unknown command';
  if (c.tool) return app.tools.reason(c.tool);
  if (c.level && !c.any && c.level !== st.level) return `${c.label} works in ${c.level === 'edit' ? 'Edit' : 'Object'} mode (Tab)`;
  return c.reason ? c.reason(st) : '';
}

// Run a command. `ctx` carries the mouse position for menus that open under the cursor.
export function runCommand(app, id, ctx = {}) {
  const c = COMMANDS[id];
  if (!c) return false;
  const why = commandReason(app, id);
  if (why) { app.flash(why); return false; }
  if (c.tool) { if (app.tools.t?.id === c.tool) return app.tools.confirm(); return app.tools.start(c.tool); }
  if (c.objectAction) {
    if (c.panel) return app.runPanelAction(c.objectAction);
    A.runObjectAction(app, c.objectAction);
    return true;
  }
  const menu = typeof c.menu === 'function' ? c.menu(app.state) : c.menu;
  if (menu) { app.openCommandMenu(menu, ctx); return true; }
  c.run?.(app, ctx);
  return true;
}

export const GROUPS = {
  object: [['Blockout', 'create'], ['Shape', 'shape'], ['Arrange', 'arrange']],
  edit: [['Select', 'select'], ['Model', 'model'], ['Connect', 'connect'], ['Clean up', 'clean'], ['UV', 'uv']],
};

export function commandsIn(level, group) {
  return Object.values(COMMANDS).filter(c => c.group === group && (c.any || !c.level || c.level === level) &&
    !(level === 'object' && ['loop', 'ring', 'linked', 'grow', 'shrink', 'dissolve'].includes(c.id)));
}
void selObjs;
