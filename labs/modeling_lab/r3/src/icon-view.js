import { ICONS } from './icons.js';

export function icon(name, extraClass = '') {
  if (!Object.hasOwn(ICONS, name)) throw new Error(`Unknown R2 icon: ${name}`);
  return `<svg class="icon ${extraClass}" viewBox="0 0 24 24" aria-hidden="true">
    <use href="#i-${name}"></use></svg>`;
}

export function installIcons() {
  document.querySelector('#icon-defs').innerHTML = Object.entries(ICONS)
    .map(([name, markup]) => `<symbol id="i-${name}" viewBox="0 0 24 24">${markup}</symbol>`).join('');
  for (const placeholder of document.querySelectorAll('[data-icon]')) {
    placeholder.outerHTML = icon(placeholder.dataset.icon,
      `${placeholder.className || ''} ${placeholder.dataset.size || ''}`);
  }
}
