import { blockMesh, clone } from '../mesh.js';

function snapped(value, enabled, grid) {
  return enabled ? Math.round(value / grid) * grid : value;
}

export default {
  id: 'block', name: 'Block', level: 'object',
  params: [
    { key: 'width', label: 'Width', unit: 'm', min: 0.01, step: 0.16 },
    { key: 'depth', label: 'Depth', unit: 'm', min: 0.01, step: 0.16 },
    { key: 'height', label: 'Height', unit: 'm', min: 0, step: 0.16 },
  ],
  unavailable() { return ''; },
  begin(ctx) {
    ctx.phase = 'ready';
    ctx.params = { width: 0.16, depth: 0.16, height: 0 };
    ctx.field = 0;
    ctx.typed = {};
  },
  pointer(ctx, ev) {
    if (ev.type === 'down' || ev.type === 'move') { ctx.snap = ev.snap; ctx.grid = ev.grid || 0.16; }
    if (ev.type === 'move' && ctx.phase === 'ready' && ev.ground) {
      ctx.cursor = ev.ground.map((value, axis) => axis === 2 ? 0 : snapped(value, ev.snap, ctx.grid));
    } else if (ev.type === 'down' && ctx.phase === 'ready' && ev.ground) {
      ctx.start = ev.ground.map((value, axis) => axis === 2 ? 0 : snapped(value, ev.snap, ctx.grid));
      ctx.phase = 'base';
    } else if (ev.type === 'move' && ctx.phase === 'base' && ev.ground) {
      for (const [key, axis] of [['width', 0], ['depth', 1]]) {
        if (!(key in ctx.typed)) ctx.params[key] = snapped(ev.ground[axis] - ctx.start[axis], ev.snap, ctx.grid);
      }
    } else if (ev.type === 'up' && ctx.phase === 'base') {
      ctx.phase = 'height';
      ctx.field = 2;
      ctx.heightY = ev.y;
    } else if (ev.type === 'move' && ctx.phase === 'height' && !('height' in ctx.typed)) {
      ctx.params.height = Math.max(0, snapped((ctx.heightY - ev.y) * 0.02, ev.snap, ctx.grid));
    }
  },
  build(ctx, params) {
    if (!ctx.start || Math.abs(params.width) < (ctx.snap ? ctx.grid || 0.16 : 0.01) - 1e-7 ||
        Math.abs(params.depth) < (ctx.snap ? ctx.grid || 0.16 : 0.01) - 1e-7) return clone(ctx.before);
    const scene = clone(ctx.before);
    const number = scene.nextBlockId++;
    const id = `block-${number}`;
    const end = [ctx.start[0] + params.width, ctx.start[1] + params.depth, ctx.start[2]];
    const min = [Math.min(ctx.start[0], end[0]), Math.min(ctx.start[1], end[1]), ctx.start[2]];
    const size = [Math.abs(params.width), Math.abs(params.depth)];
    const position = [min[0] + size[0] / 2, min[1] + size[1] / 2, 0];
    scene.objects.push({ id, name: `Block_${String(number).padStart(2, '0')}`,
      mesh: blockMesh(min.map((value, axis) => value - position[axis]), size[0], size[1], params.height),
      transform: { position, rotation: [0, 0, 0], scale: [1, 1, 1] } });
    scene.selectedObjectIds = [id];
    scene.selectedFaces = [];
    scene.primaryId = id;
    return scene;
  },
};
