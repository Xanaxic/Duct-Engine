import { addFace, emptyScene } from '../src/mesh.js';
import { validateMesh } from '../src/validate.js';

export function loopBoxScene() {
  const scene = emptyScene();
  const mesh = { vertices: [], faces: [] };
  const corner = level => [[-2, -2, level], [2, -2, level], [2, 2, level], [-2, 2, level]];
  addFace(mesh, [...corner(0)].reverse());
  addFace(mesh, corner(4));
  for (let level = 0; level < 4; level++) {
    const low = corner(level), high = corner(level + 1);
    for (let side = 0; side < 4; side++) {
      const next = (side + 1) % 4;
      addFace(mesh, [low[side], low[next], high[next], high[side]]);
    }
  }
  const reason = validateMesh(mesh, true);
  if (reason) throw new Error(`Loop fixture: ${reason}`);
  scene.objects.push({ id: 'block-1', name: 'Loop_Box', mesh,
    transform: { position: [2, 2, 0], rotation: [0, 0, 0], scale: [1, 1, 1] } });
  scene.objectSelection = { ids: ['block-1'], primaryId: 'block-1' };
  scene.nextBlockId = 2;
  return scene;
}
