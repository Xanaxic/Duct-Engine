const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { pathToFileURL } = require('node:url');
const { state, worldPoint, click, createBlock, start } = require('./input-helpers.cjs');

const fixture = path.resolve(__dirname, '.p2-loop-box.json');

function chosen(scene, mode) {
  const field = { vertex: 'vertices', edge: 'edges', face: 'faces' }[mode];
  return scene.componentSelection.byObject['block-1']?.[field] || [];
}

function visibleEdges(scene, camera) {
  const object = scene.objects[0], mesh = object.mesh;
  const world = point => point.map((value, axis) => value + object.transform.position[axis]);
  const visible = new Set();
  for (const face of mesh.faces) {
    const a = world(mesh.vertices[face.verts[0]]), b = world(mesh.vertices[face.verts[1]]);
    const c = world(mesh.vertices[face.verts[2]]);
    const u = b.map((value, axis) => value - a[axis]), v = c.map((value, axis) => value - a[axis]);
    const normal = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2],
      u[0] * v[1] - u[1] * v[0]];
    const toward = camera.position.map((value, axis) => value - a[axis]);
    if (normal.reduce((sum, value, axis) => sum + value * toward[axis], 0) > 0) {
      face.verts.forEach(index => visible.add(index));
    }
  }
  const edges = new Set();
  for (const face of mesh.faces) for (let i = 0; i < face.verts.length; i++) {
    const a = face.verts[i], b = face.verts[(i + 1) % face.verts.length];
    edges.add([Math.min(a, b), Math.max(a, b)].join(':'));
  }
  return [...edges].filter(key => key.split(':').every(index => visible.has(Number(index)))).length;
}

async function freshBlock(page) {
  await page.goto('http://localhost:4390');
  await page.locator('#viewport').waitFor();
  await createBlock(page, [0, 0], [4, 4], 4);
  await page.keyboard.press('Tab');
}

async function run() {
  const session = await start();
  const { page } = session;
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  try {
    await freshBlock(page);
    const top = await worldPoint(page, [2, 2, 4]);
    const front = await worldPoint(page, [2, 0, 2]);
    await page.mouse.click(top.x, top.y);
    await page.keyboard.down('Shift');
    await page.mouse.click(front.x, front.y);
    await page.keyboard.up('Shift');
    assert.equal(chosen((await state(page)).scene, 'face').length, 2);
    await page.keyboard.press('2');
    assert.equal(chosen((await state(page)).scene, 'edge').length, 7);
    await page.keyboard.press('1');
    assert.equal(chosen((await state(page)).scene, 'vertex').length, 6);
    console.log('PASS two faces convert to seven edges and six vertices');

    await page.keyboard.press('2');
    const current = await state(page);
    const projected = await Promise.all(current.scene.objects[0].mesh.vertices.map(vertex =>
      worldPoint(page, vertex.map((value, axis) => value + current.scene.objects[0].transform.position[axis]))));
    const minX = Math.min(...projected.map(point => point.x)) - 30;
    const minY = Math.min(...projected.map(point => point.y)) - 30;
    const maxX = Math.max(...projected.map(point => point.x)) + 30;
    const maxY = Math.max(...projected.map(point => point.y)) + 30;
    await page.mouse.move(minX, minY);
    await page.mouse.down();
    await page.mouse.move(maxX, maxY, { steps: 12 });
    await page.mouse.up();
    assert.equal(chosen((await state(page)).scene, 'edge').length, visibleEdges(current.scene, current.camera));
    console.log('PASS edge marquee selects camera-visible edges only');

    await page.keyboard.press('Tab');
    await page.keyboard.press('h');
    await page.keyboard.press('Enter');
    await page.keyboard.press('Tab');
    await page.keyboard.press('3');
    const outer = await worldPoint(page, [2, 0, 2]);
    await page.mouse.move(outer.x, outer.y);
    await page.keyboard.press('l');
    assert.equal(chosen((await state(page)).scene, 'face').length, 6);
    console.log('PASS L selects six connected outer Hollow faces without inner faces');

    const { loopBoxScene } = await import(pathToFileURL(path.resolve(__dirname, 'fixture-mesh.mjs')).href);
    fs.writeFileSync(fixture, JSON.stringify(loopBoxScene()));
    await page.goto('http://localhost:4390/?fixture=loop-box');
    for (let attempt = 0; attempt < 40 && !(await state(page)).scene.objects.length; attempt++) {
      await new Promise(resolve => setTimeout(resolve, 50));
    }
    await page.keyboard.press('Tab');
    await page.keyboard.press('2');
    const sideEdge = await worldPoint(page, [4, 0, 1.5]);
    await page.keyboard.down('Alt');
    await page.mouse.click(sideEdge.x, sideEdge.y);
    await page.keyboard.up('Alt');
    const loop = chosen((await state(page)).scene, 'edge');
    assert.equal(loop.length, 4);
    // D87: Alt on a vertical side edge = edge loop = the vertical column of 4 edges at that corner (all dz != 0).
    const mesh = (await state(page)).scene.objects[0].mesh;
    const delta = key => { const [a, c] = key.split(':').map(Number); return mesh.vertices[c].map((v, i) => v - mesh.vertices[a][i]); };
    assert.ok(loop.every(key => Math.abs(delta(key)[2]) > 1e-6 && Math.abs(delta(key)[0]) < 1e-6 && Math.abs(delta(key)[1]) < 1e-6),
      'Alt loop must run straight up the corner column');
    await page.keyboard.down('Control');
    await page.keyboard.down('Alt');
    await page.mouse.click(sideEdge.x, sideEdge.y);
    await page.keyboard.up('Alt');
    await page.keyboard.up('Control');
    const ring = chosen((await state(page)).scene, 'edge');
    assert.equal(ring.length, 4);
    assert.notDeepEqual([...ring].sort(), [...loop].sort());
    // D87: Ctrl+Alt = edge ring = the 4 parallel vertical edges at the same height, one per corner (same z range).
    const zRange = key => key.split(':').map(Number).map(v => mesh.vertices[v][2]).sort((x, y) => x - y).join(',');
    assert.ok(ring.every(key => Math.abs(delta(key)[2]) > 1e-6) && new Set(ring.map(zRange)).size === 1,
      'Ctrl+Alt ring must be the parallel vertical edges around the box at one height');
    console.log('PASS Alt = edge loop up the corner, Ctrl+Alt = parallel edge ring around the box (D87)');
    await page.keyboard.press('3');
    const sideFace = await worldPoint(page, [2, 0, 1.5]);
    await page.keyboard.down('Alt');
    await page.mouse.click(sideFace.x, sideFace.y);
    await page.keyboard.up('Alt');
    const faceRing = chosen((await state(page)).scene, 'face');
    assert.ok(faceRing.length > 1 && faceRing.length < 18);
    console.log('PASS Alt face selection follows a bounded quad face ring');

    await freshBlock(page);
    const topAgain = await worldPoint(page, [2, 2, 4]);
    await page.mouse.click(topAgain.x, topAgain.y);
    const before = await state(page);
    const topIndices = before.scene.objects[0].mesh.faces[1].verts;
    const oldZ = topIndices.map(index => before.scene.objects[0].mesh.vertices[index][2]);
    await page.keyboard.press('g');
    await page.keyboard.press('z');
    await page.keyboard.type('0.32');
    await page.keyboard.press('Enter');
    const after = await state(page);
    topIndices.forEach((index, position) => assert.ok(Math.abs(
      after.scene.objects[0].mesh.vertices[index][2] - oldZ[position] - 0.32) < 1e-6));
    assert.equal(after.historyPosition, before.historyPosition + 1);
    console.log('PASS G Z 0.32 raises the four top vertices as one Modeling history step');
    await page.keyboard.press('r');
    assert.ok((await state(page)).status.startsWith('Rotate ·'));
    await page.keyboard.press('Escape');
    await click(page, page.locator('[data-rail="scale"]'));
    assert.ok((await state(page)).gizmo.handles.some(handle => handle.kind === 'scale'));
    console.log('PASS Modeling R starts modal Rotate and the Scale rail shows component handles');

    await freshBlock(page);
    await page.keyboard.press('1');
    const raisedCorner = await worldPoint(page, [4, 0, 4]);
    await page.mouse.click(raisedCorner.x, raisedCorner.y);
    const cornerIndex = chosen((await state(page)).scene, 'vertex')[0];
    await page.keyboard.press('g');
    await page.keyboard.press('z');
    await page.keyboard.type('0.32');
    await page.keyboard.press('Enter');
    const deformed = await state(page);
    assert.equal(deformed.scene.objects[0].mesh.vertices[cornerIndex][2], 4.32);
    const { validateMesh } = await import(pathToFileURL(path.resolve(__dirname, '../src/validate.js')).href);
    assert.equal(validateMesh(deformed.scene.objects[0].mesh, false), '');
    console.log('PASS one-vertex move keeps a valid triangulatable non-planar quad');

    await freshBlock(page);
    await page.keyboard.press('2');
    const edge = await worldPoint(page, [2, 0, 4]);
    await page.mouse.click(edge.x, edge.y);
    const facesBefore = (await state(page)).scene.objects[0].mesh.faces.length;
    await page.keyboard.press('g');
    await page.keyboard.press('y');
    await page.keyboard.type('4');
    await page.keyboard.press('Enter');
    const welded = await state(page);
    assert.ok(welded.scene.objects[0].mesh.faces.length < facesBefore);
    assert.equal(validateMesh(welded.scene.objects[0].mesh, false), '');
    console.log('PASS moving a top edge onto its opposite welds vertices and removes degenerate faces');

    await freshBlock(page);
    const deleteTop = await worldPoint(page, [2, 2, 4]);
    await page.mouse.click(deleteTop.x, deleteTop.y);
    await page.keyboard.press('x');
    await click(page, page.locator('[data-component-delete="delete"]'));
    const deleted = await state(page);
    assert.equal(deleted.scene.objects[0].mesh.faces.length, 5);
    assert.equal(validateMesh(deleted.scene.objects[0].mesh, false), '');
    await page.keyboard.press('Control+Z');
    assert.equal((await state(page)).scene.objects[0].mesh.faces.length, 6);
    console.log('PASS X Faces opens the mesh and undo restores six faces');

    await page.keyboard.press('2');
    const topEdge = await worldPoint(page, [2, 0, 4]);
    await page.mouse.click(topEdge.x, topEdge.y);
    const position = (await state(page)).historyPosition;
    await page.keyboard.press('x');
    await click(page, page.locator('[data-component-delete="dissolve"]'));
    const skipped = await state(page);
    assert.equal(skipped.historyPosition, position);
    assert.equal(skipped.status, '1 edges skipped');
    console.log('PASS non-coplanar Dissolve Edges skips one edge without history');

    await freshBlock(page);
    await page.keyboard.press('2');
    const removedEdge = await worldPoint(page, [2, 0, 4]);
    await page.mouse.click(removedEdge.x, removedEdge.y);
    await page.keyboard.press('x');
    await click(page, page.locator('[data-component-delete="delete"]'));
    assert.equal((await state(page)).scene.objects[0].mesh.faces.length, 4);
    console.log('PASS Delete Edges removes its incident faces');

    await freshBlock(page);
    await page.keyboard.press('1');
    const corner = await worldPoint(page, [4, 0, 4]);
    await page.mouse.click(corner.x, corner.y);
    assert.equal(chosen((await state(page)).scene, 'vertex').length, 1);
    await page.keyboard.press('x');
    await click(page, page.locator('[data-component-delete="delete"]'));
    assert.equal((await state(page)).scene.objects[0].mesh.faces.length, 3);
    console.log('PASS Delete Vertices removes all faces using the vertex');

    await page.goto('http://localhost:4390/?fixture=loop-box');
    for (let attempt = 0; attempt < 40 && !(await state(page)).scene.objects.length; attempt++) {
      await new Promise(resolve => setTimeout(resolve, 50));
    }
    await page.keyboard.press('Tab');
    const low = await worldPoint(page, [2, 0, 0.5]);
    const high = await worldPoint(page, [2, 0, 1.5]);
    await page.mouse.click(low.x, low.y);
    await page.keyboard.down('Shift');
    await page.mouse.click(high.x, high.y);
    await page.keyboard.up('Shift');
    await page.keyboard.press('x');
    await click(page, page.locator('[data-component-delete="dissolve"]'));
    assert.equal((await state(page)).scene.objects[0].mesh.faces.length, 17);
    console.log('PASS Dissolve Faces merges adjacent coplanar quad patches');

    await page.goto('http://localhost:4390/?fixture=loop-box');
    for (let attempt = 0; attempt < 40 && !(await state(page)).scene.objects.length; attempt++) {
      await new Promise(resolve => setTimeout(resolve, 50));
    }
    await page.keyboard.press('Tab');
    await page.keyboard.press('2');
    const seam = await worldPoint(page, [2, 0, 1]);
    await page.mouse.click(seam.x, seam.y);
    await page.keyboard.press('x');
    await click(page, page.locator('[data-component-delete="dissolve"]'));
    assert.equal((await state(page)).scene.objects[0].mesh.faces.length, 17);
    console.log('PASS Dissolve Edges merges coplanar neighbors');
    assert.deepEqual(errors, []);
  } finally {
    await session.close();
    if (fs.existsSync(fixture)) fs.unlinkSync(fixture);
  }
}

run().catch(error => { console.error(error); process.exitCode = 1; });
