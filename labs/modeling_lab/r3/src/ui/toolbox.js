import { icon } from '../icon-view.js';

const objectGroups = [
  ['CREATE', [['Block', 'block', 'block', 'B'], ['Cylinder', 'cylinder'],
    ['Wedge', 'wedge'], ['Stairs', 'stairs'], ['Arch', 'arch']]],
  ['SHAPE', [['Hollow', 'hollow', 'hollow', 'H'], ['Clip', 'clip'],
    ['Opening', 'opening', 'opening', 'O']]],
];
const modelingGroups = [
  ['SELECT', [['Loop', 'loop'], ['Ring', 'ring'], ['Linked', 'linked'], ['Grow', 'grow'], ['Shrink', 'shrink']]],
  ['EDIT', [['Extrude', 'extrude'], ['Inset', 'inset'], ['Bevel', 'bevel'],
    ['Loop Cut', 'loopcut'], ['Spin', 'spin']]],
  ['CONNECT', [['Bridge', 'bridge'], ['Sew', 'sew'], ['Merge', 'merge']]],
  ['CLEANUP', [['Delete', 'delete'], ['Dissolve', 'dissolve']]],
];
const modelingActions = new Set(['loop', 'ring', 'linked', 'grow', 'shrink', 'delete', 'dissolve']);

export function renderToolbox(app) {
  const groups = { object: objectGroups, modeling: modelingGroups }[app.input.active.toolbox];
  document.querySelector('#toolbox-title').textContent = 'Geometry';
  document.querySelector('#palette').innerHTML = groups.map(([name, entries]) => `
    <section class="tool-group"><div class="group-label">${icon('chevron')}<span>${name}</span></div>
      <div class="tool-grid">${entries.map(([label, id, verb, key]) => {
        const action = app.input.active.toolbox === 'modeling' && modelingActions.has(id);
        const reason = verb ? app.verbReason(verb) : action ? app.input.active.actionReason?.(id) || '' : 'Not in R3';
        const disabled = Boolean(reason);
        const dimmed = disabled && ['hollow', 'clip', 'opening'].includes(id);
        const active = app.verb.active?.def.id === id;
        const title = reason || (key ? `${label} (${key})` : label);
        return `<button class="tool ${active ? 'active' : ''}" data-tool="${id}"
          ${verb ? `data-verb="${verb}"` : ''} ${action ? `data-modeling-action="${id}"` : ''}
          ${dimmed ? 'aria-disabled="true"' : ''} ${disabled && !dimmed ? 'data-unavailable="true"' : ''}
          title="${title}">${key ? `<span class="key-tag">${key}</span>` : ''}
          ${icon(id)}<span class="tool-name">${label}</span></button>`;
      }).join('')}</div></section>`).join('');
}
