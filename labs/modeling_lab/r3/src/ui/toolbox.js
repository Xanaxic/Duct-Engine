import { icon } from '../icon-view.js';

const objectGroups = [
  ['CREATE', [['Block', 'block', 'block', 'B'], ['Cylinder', 'cylinder'],
    ['Wedge', 'wedge'], ['Stairs', 'stairs'], ['Arch', 'arch']]],
  ['SHAPE', [['Hollow', 'hollow', 'hollow'], ['Clip', 'clip'], ['Opening', 'opening', 'opening']]],
];
const modelingGroups = [
  ['SELECT', [['Loop', 'loop'], ['Ring', 'ring'], ['Linked', 'linked'], ['Grow', 'grow'], ['Shrink', 'shrink']]],
  ['EDIT', [['Extrude', 'extrude'], ['Inset', 'inset'], ['Bevel', 'bevel'],
    ['Loop Cut', 'loopcut'], ['Spin', 'spin']]],
  ['CONNECT', [['Bridge', 'bridge'], ['Sew', 'sew'], ['Merge', 'merge']]],
  ['CLEANUP', [['Delete', 'delete'], ['Dissolve', 'dissolve']]],
];

export function renderToolbox(app) {
  const groups = app.level === 'object' ? objectGroups : modelingGroups;
  document.querySelector('#toolbox-title').textContent = 'Geometry';
  document.querySelector('#palette').innerHTML = groups.map(([name, entries]) => `
    <section class="tool-group"><div class="group-label">${icon('chevron')}<span>${name}</span></div>
      <div class="tool-grid">${entries.map(([label, id, verb, key]) => {
        const reason = verb ? app.verbReason(verb) : 'Not in R3';
        const disabled = !verb || Boolean(reason);
        return `<button class="tool" data-tool="${id}" data-verb="${verb || ''}"
          aria-disabled="${disabled}" ${disabled ? 'disabled title="Not in R3"' : `title="${label}"`}>
          <span class="key-tag">${key || ''}</span>${icon(id)}<span class="tool-name">${label}</span></button>`;
      }).join('')}</div></section>`).join('');
}
