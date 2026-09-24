// One optical family: 24-unit canvas, 1.5-unit strokes, geometric modeling symbols.
const cube =
  '<path d="m12 3 8 4.5v9L12 21l-8-4.5v-9L12 3Zm0 9 8-4.5M12 12 4 7.5M12 12v9"/>';
const paths = {
  flipNormals: '<path d="m3 15 9-4 9 4-9 5ZM12 11V3m-3 3 3-3 3 3M4 8V4m-2 2 2-2 2 2"/>',
  bridge: '<path d="M3 5v14M21 5v14M3 7h18M3 17h18M8 7v10m8-10v10"/><path d="M8 7h8v10H8Z" fill="currentColor" fill-opacity=".15"/>',
  fill: '<path d="m4 6 12-3 5 12-12 6-6-8Z" fill="currentColor" fill-opacity=".25"/><path d="m4 6 17 9M16 3 9 21" opacity=".4"/>',
  gridFill: '<path d="M3 3h18v18H3ZM9 3v18M15 3v18M3 9h18M3 15h18"/>',
  merge: '<circle cx="12" cy="12" r="2.5" fill="currentColor"/><path d="m3 3 6 6M3 21l6-6M21 3l-6 6m6 12-6-6"/><path d="M5 9h4V5m6 14v-4h4"/>',
  dissolve: '<path d="M3 4h18v16H3Z"/><path d="M12 4v5m0 6v5" stroke-dasharray="2 2"/><path d="m8 10 4 4 4-4"/>',
  cube,
  object: cube,
  modeling:
    '<path d="m12 3 8 4.5v9L12 21l-8-4.5v-9L12 3Zm0 9 8-4.5M12 12 4 7.5M12 12v9"/><path d="m4 7.5 8 9 8-9M12 3v9" opacity=".5"/>',
  vertex:
    cube +
    '<g fill="currentColor" stroke="var(--panel,#232629)"><circle cx="12" cy="3" r="2.2"/><circle cx="4" cy="7.5" r="2.2"/><circle cx="20" cy="7.5" r="2.2"/><circle cx="12" cy="12" r="2.2"/><circle cx="12" cy="21" r="2.2"/></g>',
  edge:
    '<g opacity=".4">' +
    cube +
    '</g><path d="m4 7.5 8 4.5 8-4.5M12 12v9" stroke-width="2.5"/>',
  face:
    cube +
    '<path d="m12 3 8 4.5-8 4.5-8-4.5Z" fill="currentColor" fill-opacity=".35"/>',
  select:
    '<path d="m6 3 12 10-6 1-3 6Z" fill="currentColor" fill-opacity=".15"/>',
  move: '<path d="M12 3v18M3 12h18m-12-6 3-3 3 3m-6 12 3 3 3-3M6 9l-3 3 3 3m12-6 3 3-3 3"/>',
  rotate: '<path d="M20 10a8 8 0 1 0-1 7M20 4v6h-6"/>',
  scale: '<path d="M13 4h7v7M20 4l-9 9M10 10H4v10h10v-6"/>',
  plus: '<path d="M12 5v14M5 12h14"/>',
  plane:
    '<path d="m3 15 8-10 10 4-8 10-10-4Z"/><path d="m7 17 8-10M7 10l10 5" opacity=".5"/>',
  cylinder:
    '<ellipse cx="12" cy="6" rx="7" ry="3"/><path d="M5 6v12c0 4 14 4 14 0V6M5 12c0 4 14 4 14 0"/>',
  sphere:
    '<circle cx="12" cy="12" r="9"/><ellipse cx="12" cy="12" rx="4" ry="9"/><path d="M3 12h18M5 7h14M5 17h14"/>',
  extrude:
    '<path d="m4 13 8-4 8 4-8 4-8-4Zm0 0v5l8 4 8-4v-5M12 17v5"/><path d="M12 12V2m-3 3 3-3 3 3" stroke-width="1.8"/>',
  loopCut:
    '<path d="m4 5 8-3 8 3v14l-8 3-8-3V5Zm0 0 8 4 8-4M12 9v13" opacity=".48"/><path d="m4 12 8 4 8-4" stroke-width="2.4"/><path d="m3 10-2 2 2 2m18-4 2 2-2 2"/>',
  region:
    '<path d="M3 8 9 5l6 3-6 3-6-3Zm6 3 6-3 6 3-6 3-6-3Zm-6-3v8l6 3 6-3v-8M15 8v8l6-3v-2"/><path d="M9 11v8" opacity=".5"/>',
  individual:
    '<path d="M3 9 9 6l5 3-6 3-5-3Zm11 4 5-3 3 2-5 3-3-2ZM3 9v7l5 3 6-3V9M8 12v7m6-6v5l3 2 5-3v-5m-5 3v5"/>',
  inset:
    '<path d="M4 4h16v16H4zM8 8h8v8H8zM4 4l4 4m8 8 4 4M20 4l-4 4M4 20l4-4"/>',
  bevel:
    '<path d="m8 3 12 5v9l-8 4-9-5V8l5-5Zm0 0v9l12-4M3 8l9 9 8-4M12 17v4M8 12l4 5"/>',
  loop: '<path d="M4 8v8c0 2.7 3.6 4.5 8 4.5s8-1.8 8-4.5V8" opacity=".35"/><path d="M4 8c0-2.7 3.6-4.5 8-4.5s8 1.8 8 4.5-3.6 4.5-8 4.5S4 10.7 4 8Z" stroke-width="2.3"/>',
  ring: '<path d="m4 7 8-4 8 4v10l-8 4-8-4V7Zm0 0 8 4 8-4M12 11v10" opacity=".35"/><path d="M4 7v10m8-6v10m8-14v10" stroke-width="2.3"/>',
  boundary:
    '<path d="M4 4h16v16H4z" fill="currentColor" fill-opacity=".1" stroke-width="2.3"/><path d="M12 4v16M4 12h16" opacity=".25"/>',
  all: '<path d="M8 3H3v5m13-5h5v5M3 16v5h5m8 0h5v-5M7 7h10v10H7z"/>',
  deselect: '<path d="M8 3H3v5m13-5h5v5M3 16v5h5m8 0h5v-5M8 8l8 8m0-8-8 8"/>',
  duplicate: '<path d="M8 8h12v12H8zM4 16V4h12"/>',
  join: '<path d="M9 3H3v18h6m6-18h6v18h-6M5 12h5m-2-2 2 2-2 2m11-2h-5m2-2-2 2 2 2"/>',
  separate: '<path d="M9 3H3v18h6m6-18h6v18h-6M10 12H5m2-2-2 2 2 2m7-2h5m-2-2 2 2-2 2"/>',
  origin: '<circle cx="12" cy="12" r="4"/><path d="M12 2v6m0 8v6M2 12h6m8 0h6"/>',
  'origin-bottom': '<path d="M4 4h16v16H4zM12 6v9m-3-3 3 3 3-3M7 20h10"/><circle cx="12" cy="20" r="2" fill="currentColor"/>',
  trash: '<path d="M3 6h18M9 6V3h6v3M5 6l1 15h12l1-15M10 10v7m4-7v7"/>',
  focus:
    '<path d="M8 3H3v5m13-5h5v5M3 16v5h5m8 0h5v-5"/><circle cx="12" cy="12" r="4"/><path d="M12 6v3m0 6v3M6 12h3m6 0h3"/>',
  isolate:
    '<path d="M7 3H3v4m14-4h4v4M3 17v4h4m10 0h4v-4"/><path d="m12 7 5 3v5l-5 3-5-3v-5l5-3Zm0 6 5-3m-10 0 5 3v5"/>',
  eye: '<path d="M2 12s4-7 10-7 10 7 10 7-4 7-10 7S2 12 2 12Z"/><circle cx="12" cy="12" r="3"/>',
  hidden:
    '<path d="m3 3 18 18M9 5c7-2 13 7 13 7a22 22 0 0 1-4 4M14 19C7 21 2 12 2 12a24 24 0 0 1 4-5"/>',
  grid: '<path d="M3 3h18v18H3zM9 3v18m6-18v18M3 9h18M3 15h18"/>',
  xray: '<rect x="3" y="3" width="12" height="12" rx="1"/><path d="M9 15v6h12V9h-6"/><path d="M9 15V9h6" stroke-dasharray="2 2"/><path d="M9 9h6v6H9z" fill="currentColor" fill-opacity=".16" stroke="none"/>',
  magnet:
    '<path d="M5 4v9a7 7 0 0 0 14 0V4h-5v9a2 2 0 0 1-4 0V4H5Zm0 4h5m4 0h5"/>',
  undo: '<path d="m9 5-6 6 6 6M3 11h11c8 0 8 10 0 10" transform="translate(0 -2)"/>',
  redo: '<path d="m15 5 6 6-6 6m6-6H10c-8 0-8 10 0 10" transform="translate(0 -2)"/>',
  folder: '<path d="M3 7V4h7l3 3h8v13H3V7Z"/>',
  save: '<path d="M4 3h13l4 4v14H3V3h1Zm3 0v6h9V3M7 21v-8h10v8"/>',
  search: '<circle cx="10.5" cy="10.5" r="6.5"/><path d="m16 16 5 5"/>',
  chevron: '<path d="m9 5 7 7-7 7"/>',
  down: '<path d="m6 9 6 6 6-6"/>',
  hierarchy:
    '<rect x="9" y="2" width="6" height="5" rx="1"/><path d="M12 7v5H5v5m7-5h7v5"/><rect x="2" y="17" width="6" height="5" rx="1"/><rect x="16" y="17" width="6" height="5" rx="1"/>',
  sliders:
    '<path d="M4 7h7m5 0h4M4 17h3m5 0h8"/><circle cx="13.5" cy="7" r="2.5"/><circle cx="9.5" cy="17" r="2.5"/>',
  history: '<path d="M3 11a9 9 0 1 1 3 8M3 4v7h7M12 7v6l4 2"/>',
  check: '<path d="m5 12 4 4L19 6"/>',
  close: '<path d="m6 6 12 12M18 6 6 18"/>',
  info: '<circle cx="12" cy="12" r="9"/><path d="M12 11v6M12 7v.2"/>',
  keyboard:
    '<rect x="2" y="5" width="20" height="14" rx="2"/><path d="M5 9h1m3 0h1m3 0h1m3 0h1M5 12h1m3 0h1m3 0h1m3 0h1M7 16h10"/>',
  material:
    '<circle cx="12" cy="12" r="9"/><path d="M12 3a9 9 0 0 1 0 18Z" fill="currentColor" fill-opacity=".45"/>',
  orthographic: '<path d="m12 3 9 5v8l-9 5-9-5V8l9-5Zm0 10 9-5M3 8l9 5v8"/>',
  wire: cube + '<path d="m4 7.5 16 9M20 7.5l-16 9M12 3v18" opacity=".45"/>',
  reset: '<path d="M4 9a8 8 0 1 1 0 7M4 3v6h6"/>',
};

export function icon(name, className = "") {
  return `<svg class="icon ${className}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${paths[name] || paths.cube}</svg>`;
}

export function hydrateIcons(root = document) {
  root.querySelectorAll("[data-icon]").forEach((el) => {
    el.innerHTML = icon(el.dataset.icon);
  });
}
