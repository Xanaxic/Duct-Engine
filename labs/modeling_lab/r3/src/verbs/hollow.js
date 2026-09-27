import { addFace, bounds, clone, isAxisAlignedBox } from '../mesh.js';

export function hollowMesh(source, requested) {
  const mesh = clone(source);
  const box = bounds(source);
  const limit = Math.min(...box.map(([low, high]) => high - low)) / 2 - 0.01;
  const thickness = Math.min(Math.max(requested, 0.01), limit);
  const [x0, x1] = box[0], [y0, y1] = box[1], [z0, z1] = box[2];
  const a = x0 + thickness, b = x1 - thickness;
  const c = y0 + thickness, d = y1 - thickness;
  const e = z0 + thickness, f = z1 - thickness;
  addFace(mesh, [[a, c, e], [b, c, e], [b, d, e], [a, d, e]]);
  addFace(mesh, [[a, d, f], [b, d, f], [b, c, f], [a, c, f]]);
  addFace(mesh, [[a, c, f], [b, c, f], [b, c, e], [a, c, e]]);
  addFace(mesh, [[b, c, f], [b, d, f], [b, d, e], [b, c, e]]);
  addFace(mesh, [[b, d, f], [a, d, f], [a, d, e], [b, d, e]]);
  addFace(mesh, [[a, d, f], [a, c, f], [a, c, e], [a, d, e]]);
  return { mesh, thickness, clamped: thickness < requested };
}

function selectionThicknessLimit(scene) {
  return Math.min(...scene.objects.filter(object => scene.objectSelection.ids.includes(object.id))
    .flatMap(object => bounds(object.mesh).map(([low, high]) => high - low))) / 2 - 0.01;
}

export default {
  id: 'hollow', name: 'Hollow', level: 'object',
  params: [{ key: 'thickness', label: 'Thickness', unit: 'm', min: 0.01, step: 0.16,
    max: ctx => selectionThicknessLimit(ctx.before) }],
  unavailable(ctx) {
    const selected = ctx.scene.objectSelection.ids.map(id => ctx.scene.objects.find(object => object.id === id))
      .filter(Boolean);
    if (!selected.length) return 'Hollow: select one or more boxes';
    const invalid = selected.find(object => !isAxisAlignedBox(object.mesh));
    return invalid ? `Hollow: ${invalid.name} is not a solid box` : '';
  },
  begin(ctx) {
    ctx.phase = 'adjust';
    ctx.params = { thickness: 0.16 };
    ctx.field = 0;
    ctx.typed = {};
  },
  pointer(ctx, ev) {
    if (ev.type !== 'move' || ev.thickness === null) return;
    if ('thickness' in ctx.typed) return;
    const snapped = ev.snap ? Math.round(ev.thickness / ev.grid) * ev.grid : ev.thickness;
    ctx.params.thickness = Math.min(this.params[0].max(ctx), Math.max(0.01, snapped));
  },
  build(ctx, params) {
    const scene = clone(ctx.before);
    for (const object of scene.objects) {
      if (scene.objectSelection.ids.includes(object.id)) {
        const result = hollowMesh(object.mesh, params.thickness);
        object.mesh = result.mesh;
      }
    }
    return scene;
  },
};
