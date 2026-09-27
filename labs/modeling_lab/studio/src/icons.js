// Icon registry. Base icons come from Duct's editor icon set (icons-duct.js, generated).
// Modeling verbs have no Duct icon yet, so they are drawn here in the same language:
// 20x20 grid, 1.5 stroke, miter joins, currentColor, a filled square marks the "subject".
import { ICONS as DUCT } from './icons-duct.js';

const s = 'fill="none" stroke="currentColor" stroke-width="1.5" stroke-linejoin="miter"';
const f = 'fill="currentColor"';

const VERBS = {
  block: `<path d="M3.5 7 10 3.5 16.5 7v6.5L10 17l-6.5-3.5Z" ${s}/><path d="M3.5 7 10 10.5 16.5 7M10 10.5V17" ${s}/>`,
  hollow: `<path d="M3.5 7 10 3.5 16.5 7v6.5L10 17l-6.5-3.5Z" ${s}/><path d="M6.5 8.2 10 6.3l3.5 1.9v3.9L10 14l-3.5-1.9Z" ${s}/>`,
  opening: `<path d="M3 3.5h14v13H3Z" ${s}/><path d="M7.5 16.5V9h5v7.5" ${s}/>`,
  extrude: `<path d="M4 12.5 10 15.5l6-3" ${s}/><path d="M4 12.5 10 9.5l6 3" ${s} opacity=".45"/>` +
    `<path d="M10 9.5V2.5M7.5 5 10 2.5 12.5 5" ${s}/>`,
  inset: `<path d="M3 3h14v14H3Z" ${s}/><path d="M6.5 6.5h7v7h-7Z" ${s}/><path d="M3 3l3.5 3.5M17 3l-3.5 3.5M3 17l3.5-3.5M17 17l-3.5-3.5" ${s} opacity=".55"/>`,
  bevel: `<path d="M3 17V8l5-5h9" ${s}/><path d="M3 17h14V3" ${s} opacity=".45"/><path d="M5.2 5.8 8 3" stroke="currentColor" stroke-width="3"/>`,
  loopcut: `<path d="M3 4h14v12H3Z" ${s}/><path d="M10 2v16" stroke="currentColor" stroke-width="1.5" stroke-dasharray="2 1.6"/>`,
  merge: `<path d="M3 4l5 6-5 6M17 4l-5 6 5 6" ${s}/><rect x="8.5" y="8.5" width="3" height="3" ${f}/>`,
  bridge: `<path d="M2.5 5h5v10h-5M17.5 5h-5v10h5" ${s}/><path d="M7.5 7.5h5M7.5 12.5h5" ${s} opacity=".6"/>`,
  delete: `<path d="M4 6h12M8 6V4h4v2M5.5 6l.8 10.5h7.4L14.5 6" ${s}/>`,
  dissolve: `<path d="M3 4h14v12H3Z" ${s}/><path d="M10 4v12" stroke="currentColor" stroke-width="1.5" stroke-dasharray="1.2 2.2"/>`,
  edge: `<path d="M4 16 16 4" ${s}/><rect x="2.5" y="14.5" width="3" height="3" ${f}/><rect x="14.5" y="2.5" width="3" height="3" ${f}/>`,
  face: `<path d="M4 15 7.5 4.5l8.5 3.4-3.4 8.2Z" ${s}/><path d="M6.8 13.2 8.8 7l5 2-2 5Z" ${f} opacity=".55"/>`,
  loop: `<ellipse cx="10" cy="10" rx="7" ry="3.5" ${s}/><path d="M3 10v0M17 10v0" ${s}/>` +
    `<rect x="8.5" y="5" width="3" height="3" ${f}/>`,
  ring: `<path d="M5 4v12M10 3v14M15 4v12" ${s}/><path d="M3 10h14" ${s} opacity=".45"/>`,
  linked: `<path d="M7.5 12.5 12.5 7.5" ${s}/><path d="M9 5.5l1.5-1.5a3.5 3.5 0 0 1 5 5L14 10.5M11 14.5 9.5 16a3.5 3.5 0 0 1-5-5L6 9.5" ${s}/>`,
  grow: `<path d="M3 3h14v14H3Z" ${s} opacity=".45"/><path d="M7 7h6v6H7Z" ${f} opacity=".6"/><path d="M4.5 10H2M18 10h-2.5M10 4.5V2M10 18v-2.5" ${s}/>`,
  shrink: `<path d="M3 3h14v14H3Z" ${s} opacity=".45"/><path d="M8 8h4v4H8Z" ${f}/><path d="M3.5 3.5l3 3M16.5 3.5l-3 3M3.5 16.5l3-3M16.5 16.5l-3-3" ${s}/>`,
  focus: `<path d="M3 7V3h4M13 3h4v4M17 13v4h-4M7 17H3v-4" ${s}/><rect x="8" y="8" width="4" height="4" ${f}/>`,
  frame: `<path d="M3 7V3h4M13 3h4v4M17 13v4h-4M7 17H3v-4" ${s}/><path d="M10 7v6M7 10h6" ${s}/>`,
  snap: `<path d="M3 3h14v14H3Z" ${s} opacity=".45"/><path d="M10 3v14M3 10h14" ${s} opacity=".45"/><rect x="8" y="8" width="4" height="4" ${f}/>`,
  wire: `<path d="M3.5 7 10 3.5 16.5 7v6.5L10 17l-6.5-3.5Z" ${s}/><path d="M3.5 7 10 10.5 16.5 7M10 10.5V17M3.5 13.5 10 10.5l6.5 3" ${s} opacity=".5"/>`,
  keyboard: `<path d="M2.5 5.5h15v9h-15Z" ${s}/><path d="M5 8h1M8 8h1M11 8h1M14 8h1M6 11.5h8" ${s}/>`,
};

export const ICONS = { ...DUCT, ...VERBS };

export function icon(name, cls = '') {
  const body = ICONS[name];
  if (!body) throw new Error(`Unknown icon: ${name}`);
  return `<svg class="icon ${cls}" viewBox="0 0 20 20" aria-hidden="true">${body}</svg>`;
}
