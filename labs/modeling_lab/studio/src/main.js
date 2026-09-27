// Entry: build the app, hydrate icons, install input, seed a starter scene.
import { App } from './app.js';
import { installInput } from './input.js';
import { installTooltip } from './ui/chrome.js';
import { renderMaterials } from './ui/panels.js';
import { icon } from './icons.js';
import { boxMesh, clone } from './geo/mesh.js';
import { hollow, openWall, wallFrame } from './geo/level.js';
import { newObject } from './doc.js';

for (const el of document.querySelectorAll('[data-icon]')) {
  el.outerHTML = icon(el.dataset.icon, el.className || '');
}

const app = new App();
renderMaterials();
installTooltip();
installInput(app);

// Example: a small blockout — a hollowed room with a door, a pillar and a ramp-ish slab.
app.loadExample = () => {
  const before = clone(app.state), st = clone(app.state);
  st.objects = []; st.sel = []; st.csel = {}; st.level = 'object'; st.next = 1;
  const room = newObject(st, 'Room', hollow(boxMesh([-3.2, -2.4, 0], [6.4, 4.8, 3.2]), 0.16).mesh, [0, 0, 0]);
  const front = room.mesh.f.findIndex((f, i) => i < 6 && room.mesh.v[f.v[0]][1] < -2.39 && f.v.every(v => room.mesh.v[v][1] < -2.39));
  const fr = wallFrame(room.mesh, front);
  if (fr) {
    const r = openWall(room.mesh, front, { u0: fr.uRange[0] + 2.72, u1: fr.uRange[0] + 3.84, z0: fr.zRange[0], z1: fr.zRange[0] + 2.24 });
    if (r) room.mesh = r.mesh;
  }
  room.mesh.f.forEach((f, i) => { if (i % 7 === 0) f.m = 'Concrete'; });
  newObject(st, 'Pillar', boxMesh([-0.24, -0.24, 0], [0.48, 0.48, 3.2]), [5.2, 1.6, 0]);
  newObject(st, 'Crate', boxMesh([-0.5, -0.5, 0], [1, 1, 1]), [4.6, -2.2, 0]);
  const slab = newObject(st, 'Platform', boxMesh([-1.6, -1.2, 0], [3.2, 2.4, 0.64]), [-6.4, 0.8, 0]);
  slab.mesh.f.forEach(f => { f.m = 'Floor Tile'; });
  app.commit(before, st, 'Load Example');
  app.rig.frame({ center: [0, 0, 1.2], size: [16, 10, 3] }, true);
};

const params = new URLSearchParams(location.search);
if (!params.has('empty')) app.loadExample();
app.history.stack = []; app.history.at = 0; // the starter scene is not an undo step
app.savedJson = JSON.stringify(app.state.objects);
app.changed();
window.__studio = app;
import * as THREE from 'three'; app.THREE = THREE;
