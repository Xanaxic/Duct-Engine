const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { state, worldPoint, click, createBlock, start } = require('./input-helpers.cjs');
const { decode } = require('./png.cjs');

function darkNear(image, point, radius = 3) {
  let count = 0;
  for (let y = Math.round(point.y) - radius; y <= Math.round(point.y) + radius; y++) {
    for (let x = Math.round(point.x) - radius; x <= Math.round(point.x) + radius; x++) {
      const i = (y * image.width + x) * 4;
      if (Math.max(...image.data.slice(i, i + 3)) < 55) count++;
    }
  }
  return count;
}

async function run(width, height) {
  const output = path.resolve(`test-output/usability/${width}x${height}`);
  fs.mkdirSync(output, { recursive: true });
  const session = await start();
  const { page } = session;
  try {
    await page.setViewportSize({ width, height });
    console.log(`Viewport ${width}x${height}`);
    await createBlock(page, [0, 0], [4, 4], 4);
    await page.keyboard.press('f');
    await page.keyboard.press('Tab');
    await page.keyboard.press('2');
    const bounds = await page.locator('#viewport').boundingBox();
    await page.mouse.move(bounds.x + 25, bounds.y + 35);
    const edge = await worldPoint(page, [2, 0, 4]);
    const file = path.join(output, 'unselected-edges.png');
    await page.screenshot({ path: file });
    assert.ok(darkNear(decode(fs.readFileSync(file)), edge) >= 3, 'Unselected front-top edge must be visible');
    console.log('PASS Edge mode exposes unselected topology before hovering or selecting');
    assert.equal(await page.locator('[data-modeling-action="linked"]').getAttribute('title'), 'Select components first');
    await page.mouse.click(edge.x, edge.y);
    assert.equal((await state(page)).scene.componentSelection.byObject['block-1'].edges.length, 1);
    await page.mouse.move(bounds.x + 25, bounds.y + 35);
    await click(page, page.locator('[data-modeling-action="linked"]'));
    assert.equal((await state(page)).scene.componentSelection.byObject['block-1'].edges.length, 12);
    assert.equal(await page.locator('[data-modeling-action="linked"]').getAttribute('title'), 'Linked');
    console.log('PASS Toolbox Linked acts on the selection after the pointer leaves the mesh');

    await page.mouse.click(bounds.x + 25, bounds.y + 35);
    await page.keyboard.press('1');
    assert.equal(await page.locator('[data-modeling-action="loop"]').getAttribute('title'), 'Loop: select edges or faces');
    const vertex = await worldPoint(page, [4, 0, 4]);
    const vertexFile = path.join(output, 'unselected-vertices.png');
    await page.screenshot({ path: vertexFile });
    assert.ok(darkNear(decode(fs.readFileSync(vertexFile)), vertex) >= 8, 'Unselected corner vertex must be visible');
    await page.mouse.click(vertex.x, vertex.y);
    assert.equal((await state(page)).scene.componentSelection.byObject['block-1'].vertices.length, 1);
    console.log('PASS Vertex mode exposes unselected points and clicking a visible point selects it');

    await page.keyboard.press('3');
    const top = await worldPoint(page, [2, 2, 4]);
    await page.mouse.click(top.x, top.y);
    const before = (await state(page)).scene;
    await page.keyboard.press('g');
    await page.keyboard.press('z');
    await page.keyboard.type('0.32');
    assert.match(await page.locator('.transform-dimension').textContent(), /Move.*Z world.*0.32/);
    await page.screenshot({ path: path.join(output, 'move-feedback.png') });
    await click(page, page.locator('[data-mode="object"]'));
    await click(page, page.locator('[data-component="edge"]'));
    await click(page, page.locator('[data-rail="scale"]'));
    await page.keyboard.press('Tab');
    assert.equal((await state(page)).level, 'modeling');
    assert.equal((await state(page)).scene.componentSelection.mode, 'face');
    await page.keyboard.press('Escape');
    assert.deepEqual((await state(page)).scene, before);
    assert.equal(await page.locator('.transform-dimension').count(), 0);
    console.log('PASS Transform shows its axis/value, owns mode/tool input, and Escape restores the exact scene');

    await page.keyboard.press('x');
    await click(page, page.locator('[data-mode="object"]'));
    assert.equal((await state(page)).level, 'modeling');
    assert.equal(await page.locator('.component-delete-menu').count(), 0);
    await page.keyboard.press('x');
    await page.keyboard.press('Escape');
    assert.equal(await page.locator('.component-delete-menu').count(), 0);
    console.log('PASS Outside menu click and Escape only dismiss the menu');

    await page.mouse.move(top.x, top.y);
    await page.keyboard.press('g');
    await page.keyboard.press('z');
    await page.mouse.move(top.x, top.y - 25, { steps: 4 });
    const preview = (await state(page)).scene;
    await page.mouse.down({ button: 'right' });
    await page.mouse.move(top.x + 80, top.y - 35, { steps: 8 });
    await page.mouse.up({ button: 'right' });
    await page.mouse.move(top.x + 80, top.y - 35);
    assert.deepEqual((await state(page)).scene, preview);
    await page.mouse.wheel(0, 100);
    await page.mouse.move(top.x + 80, top.y - 35);
    assert.deepEqual((await state(page)).scene, preview);
    await page.mouse.down({ button: 'right' });
    await page.keyboard.press('Escape');
    await page.mouse.up({ button: 'right' });
    assert.deepEqual((await state(page)).scene, before);
    console.log('PASS Camera navigation preserves a transform preview; Escape during RMB still cancels it');

    await page.keyboard.press('f');
    await page.keyboard.press('w');
    let snapshot = await state(page);
    const handle = snapshot.gizmo.handles.find(item => item.kind === 'plane' && item.axis === 'xy');
    const from = await worldPoint(page, handle.world);
    const to = await worldPoint(page, handle.world.map((v, i) => v + [0.64, 0.32, 0][i]));
    await page.mouse.move(from.x, from.y);
    await page.mouse.down();
    await page.keyboard.down('Control');
    await page.mouse.move(to.x, to.y, { steps: 8 });
    await page.mouse.up();
    await page.keyboard.up('Control');
    snapshot = await state(page);
    const indices = before.objects[0].mesh.faces[1].verts;
    for (const index of indices) {
      const delta = snapshot.scene.objects[0].mesh.vertices[index].map((v, i) => v - before.objects[0].mesh.vertices[index][i]);
      assert.ok(Math.abs(delta[0] - 0.64) < 0.03 && Math.abs(delta[1] - 0.32) < 0.03 && Math.abs(delta[2]) < 1e-6);
    }
    await page.keyboard.press('Control+Z');
    console.log('PASS XY component handle follows the pointer in its plane and preserves Z');

    await page.keyboard.press('Tab');
    await click(page, page.locator('[data-transform="rotation"][data-axis="2"]'));
    await page.keyboard.press('Control+A');
    await page.keyboard.type('45');
    await page.keyboard.press('Enter');
    await page.keyboard.press('Tab');
    await click(page, page.locator('#space-btn'));
    assert.equal(await page.locator('#space-label').textContent(), 'Local');
    snapshot = await state(page);
    const localBefore = snapshot.scene;
    const localHandle = snapshot.gizmo.handles.find(item => item.kind === 'move' && item.axis === 'x');
    const localPoint = await worldPoint(page, localHandle.world);
    await page.mouse.move(localPoint.x, localPoint.y);
    await page.mouse.down();
    await page.keyboard.type('1');
    await page.mouse.up();
    snapshot = await state(page);
    for (const index of indices) {
      const delta = snapshot.scene.objects[0].mesh.vertices[index].map((v, i) => v - localBefore.objects[0].mesh.vertices[index][i]);
      assert.ok(Math.abs(delta[0] - 1) < 1e-6 && Math.abs(delta[1]) < 1e-6 && Math.abs(delta[2]) < 1e-6);
    }
    console.log('PASS Local component handle moves along the rotated object axis');
    await click(page, page.locator('[data-rail="scale"]'));
    snapshot = await state(page);
    const scaleBefore = snapshot.scene;
    const center = await worldPoint(page, snapshot.gizmo.center);
    await page.mouse.move(center.x, center.y);
    await page.mouse.down();
    await page.mouse.move(center.x + 8, center.y, { steps: 4 });
    snapshot = await state(page);
    const span = scene => {
      const points = indices.map(i => scene.objects[0].mesh.vertices[i][0]);
      return Math.max(...points) - Math.min(...points);
    };
    assert.ok(Math.abs(span(snapshot.scene) / span(scaleBefore) - 1.1) < 1e-6);
    await page.keyboard.press('Escape');
    await page.mouse.up();
    assert.deepEqual((await state(page)).scene, scaleBefore);
    console.log('PASS Center scale handle changes gradually and Escape cancels its drag');

    await page.goto('http://localhost:4390');
    await page.locator('#viewport').waitFor();
    await createBlock(page, [0, 0], [4, 4], 4);
    await createBlock(page, [3.5, -1], [4.5, 1], 5);
    await page.keyboard.press('Control+A');
    await page.keyboard.press('f');
    await page.keyboard.press('Tab');
    await page.keyboard.press('2');
    const exposed = await worldPoint(page, [2, 0, 4]);
    await page.mouse.click(exposed.x, exposed.y);
    snapshot = await state(page);
    assert.equal(snapshot.scene.componentSelection.activeObjectId, 'block-1');
    assert.equal(snapshot.scene.componentSelection.byObject['block-1'].edges.length, 1);
    console.log('PASS Visible edge segment remains selectable when another mesh occludes an endpoint');
  } finally { await session.close(); }
}

run(1920, 1040).then(() => run(1366, 768)).catch(error => { console.error(error); process.exitCode = 1; });
