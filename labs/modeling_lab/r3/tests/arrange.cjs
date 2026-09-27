const assert = require('node:assert/strict');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { chromium } = require('playwright');

const root = path.resolve(__dirname, '..');
const server = spawn(process.execPath, ['serve.cjs'], { cwd: root, stdio: 'ignore' });

async function waitForServer() {
  for (let attempt = 0; attempt < 50; attempt++) {
    try { if ((await fetch('http://localhost:4390')).ok) return; } catch {}
    await new Promise(resolve => setTimeout(resolve, 100));
  }
  throw new Error('Server did not start');
}

const state = page => page.evaluate(() => window.__r3Read());
const close = (actual, expected, label) =>
  assert.ok(Math.abs(actual - expected) < 1e-6, `${label}: ${actual} != ${expected}`);

function matrixPoint(matrix, point) {
  return [0, 1, 2, 3].map(row => matrix[row] * point[0] + matrix[row + 4] * point[1] +
    matrix[row + 8] * point[2] + matrix[row + 12] * point[3]);
}

async function worldPoint(page, point) {
  const camera = (await state(page)).camera;
  const bounds = await page.locator('#viewport').boundingBox();
  const view = matrixPoint(camera.view, [...point, 1]);
  const clip = matrixPoint(camera.projection, view);
  return { x: bounds.x + (clip[0] / clip[3] + 1) * camera.canvas.width / 2,
    y: bounds.y + (1 - clip[1] / clip[3]) * camera.canvas.height / 2 };
}

async function click(page, locator) {
  const box = await locator.boundingBox();
  assert.ok(box, 'Control must be visible');
  await page.mouse.click(box.x + box.width / 2, box.y + box.height / 2);
}

async function drag(page, from, to) {
  await page.mouse.move(from.x, from.y);
  await page.mouse.down();
  await page.mouse.move(to.x, to.y, { steps: 12 });
  await page.mouse.up();
}

async function createBlock(page, start, end) {
  await page.keyboard.press('b');
  await drag(page, await worldPoint(page, [...start, 0]), await worldPoint(page, [...end, 0]));
  await page.keyboard.type('2');
  await page.keyboard.press('Tab');
  await page.keyboard.type('2');
  await page.keyboard.press('Tab');
  await page.keyboard.type('2');
  await page.keyboard.press('Enter');
}

async function field(page, name, axis, value) {
  const selector = `input[data-transform="${name}"][data-axis="${axis}"]`;
  await click(page, page.locator(selector));
  await page.keyboard.press('Control+A');
  await page.keyboard.type(String(value));
  await page.keyboard.press('Enter');
}

async function handle(page, kind, axis) {
  const read = (await state(page)).gizmo;
  assert.ok(read, `${kind} gizmo must exist`);
  const part = read.handles.find(item => item.kind === kind && item.axis === axis);
  assert.ok(part, `${kind} ${axis} handle must exist`);
  const bounds = await page.locator('#viewport').boundingBox();
  return { x: bounds.x + part.screen.x, y: bounds.y + part.screen.y };
}

async function run() {
  await waitForServer();
  const browser = await chromium.launch({ headless: true });
  const page = await browser.newPage({ viewport: { width: 1920, height: 1040 }, deviceScaleFactor: 1 });
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  try {
    await page.goto('http://localhost:4390');
    await page.locator('#viewport').waitFor();
    await createBlock(page, [0, 0], [2, 2]);
    await createBlock(page, [4, 0], [6, 2]);
    let current = await state(page);
    assert.equal(current.scene.objects.length, 2);
    assert.deepEqual(current.scene.objects.map(object => object.transform.position), [[1, 1, 0], [5, 1, 0]]);
    console.log('PASS two 2 × 2 × 2 local-mesh Blocks at (0, 0) and (4, 0)');

    const a = await worldPoint(page, [1, 0, 1]);
    const b = await worldPoint(page, [5, 0, 1]);
    await page.mouse.move(a.x, a.y);
    assert.equal((await state(page)).hoverFaceCount, 0);
    await page.keyboard.press('Tab');
    await page.mouse.move(a.x + 2, a.y + 2);
    assert.equal((await state(page)).hoverFaceCount, 0);
    await page.mouse.move(b.x + 2, b.y + 2);
    assert.ok((await state(page)).hoverFaceCount > 0);
    await page.keyboard.press('Tab');
    assert.equal((await state(page)).hoverFaceCount, 0);
    console.log('PASS Object hover has no face tint; Modeling retains face hover');
    await page.mouse.click(a.x, a.y);
    await page.keyboard.down('Shift');
    await page.mouse.click(b.x, b.y);
    await page.keyboard.up('Shift');
    current = await state(page);
    assert.deepEqual(current.scene.objectSelection.ids, ['block-1', 'block-2']);
    assert.equal(current.scene.objectSelection.primaryId, 'block-2');
    await page.keyboard.down('Shift');
    await page.mouse.click(a.x, a.y);
    await page.keyboard.up('Shift');
    current = await state(page);
    assert.deepEqual(current.scene.objectSelection.ids, ['block-2']);
    assert.equal(current.scene.objectSelection.primaryId, 'block-2');
    console.log('PASS click and Shift-click toggle with last-click primary');

    const corners = [];
    for (const x of [0, 2, 4, 6]) for (const y of [0, 2]) for (const z of [0, 2]) {
      corners.push(await worldPoint(page, [x, y, z]));
    }
    const area = { left: Math.min(...corners.map(point => point.x)) - 12,
      top: Math.min(...corners.map(point => point.y)) - 12,
      right: Math.max(...corners.map(point => point.x)) + 12,
      bottom: Math.max(...corners.map(point => point.y)) + 12 };
    await drag(page, { x: area.left, y: area.top }, { x: area.right, y: area.bottom });
    current = await state(page);
    assert.deepEqual(current.scene.objectSelection.ids, ['block-1', 'block-2']);
    await page.mouse.click(area.left, area.top);
    assert.deepEqual((await state(page)).scene.objectSelection.ids, []);
    const history = (await state(page)).historyPosition;
    await page.mouse.click(area.left, area.top);
    assert.equal((await state(page)).historyPosition, history);
    await page.keyboard.press('Control+A');
    assert.equal((await state(page)).scene.objectSelection.ids.length, 2);
    console.log('PASS marquee, empty-click no-op history, and Ctrl+A');

    await page.keyboard.press('w');
    current = await state(page);
    assert.equal(current.tool, 'move');
    const center = current.gizmo.center;
    const projected0 = await worldPoint(page, center);
    const projected1 = await worldPoint(page, [center[0] + 2.08, center[1], center[2]]);
    const dx = projected1.x - projected0.x, dy = projected1.y - projected0.y;
    const move = await handle(page, 'move', 'x');
    const beforeMove = current.historyPosition;
    await drag(page, move, { x: move.x + dx, y: move.y + dy });
    current = await state(page);
    current.scene.objects.forEach((object, index) => close(object.transform.position[0],
      [1, 5][index] + 2.08, `Move object ${index}`));
    assert.equal(current.historyPosition, beforeMove + 1);
    assert.equal(current.historyNames.at(-1), 'Move');
    console.log('PASS snapped Move X 2.08 m as one history step');

    const moveAgain = await handle(page, 'move', 'x');
    await page.mouse.move(moveAgain.x, moveAgain.y);
    await page.mouse.down();
    await page.mouse.move(moveAgain.x + dx, moveAgain.y + dy, { steps: 12 });
    await page.keyboard.press('Escape');
    await page.mouse.up();
    current = await state(page);
    current.scene.objects.forEach((object, index) => close(object.transform.position[0],
      [1, 5][index] + 2.08, `Cancel object ${index}`));
    assert.equal(current.historyPosition, beforeMove + 1);
    console.log('PASS Escape restores a live Move without history');

    await page.keyboard.press('e');
    current = await state(page);
    assert.equal(current.tool, 'rotate');
    const ringCenter = current.gizmo.center;
    const ringHandle = current.gizmo.handles.find(item => item.kind === 'rotate' && item.axis === 'z');
    const radius = Math.hypot(...ringCenter.map((value, index) => value - ringHandle.world[index]));
    const ringStart = await worldPoint(page, [ringCenter[0] + radius / Math.SQRT2,
      ringCenter[1] - radius / Math.SQRT2, ringCenter[2]]);
    const ringMiddle = await worldPoint(page, ringCenter);
    const angle = Math.atan2(ringStart.y - ringMiddle.y, ringStart.x - ringMiddle.x);
    const ringRadius = Math.hypot(ringStart.x - ringMiddle.x, ringStart.y - ringMiddle.y);
    const rotateTo = degrees => ({ x: ringMiddle.x + ringRadius * Math.cos(angle + degrees * Math.PI / 180),
      y: ringMiddle.y + ringRadius * Math.sin(angle + degrees * Math.PI / 180) });
    await drag(page, ringStart, rotateTo(50));
    current = await state(page);
    current.scene.objects.forEach(object => close(object.transform.rotation[2], 45, 'Snapped Rotate Z'));
    assert.equal(current.historyNames.at(-1), 'Rotate');
    await page.keyboard.down('Control');
    await drag(page, ringStart, rotateTo(23));
    await page.keyboard.up('Control');
    current = await state(page);
    assert.ok(current.scene.objects.every(object => Math.abs(object.transform.rotation[2] / 15 -
      Math.round(object.transform.rotation[2] / 15)) > 0.01));
    console.log('PASS Rotate Z snaps to 45° and Ctrl bypasses 15° snap');

    await page.keyboard.press('w');
    await click(page, page.locator('#space-btn'));
    current = await state(page);
    assert.equal(current.space, 'local');
    const localX = current.gizmo.handles.find(item => item.kind === 'move' && item.axis === 'x');
    const localAngle = Math.atan2(localX.world[1] - current.gizmo.center[1],
      localX.world[0] - current.gizmo.center[0]) * 180 / Math.PI;
    close(localAngle, current.scene.objects[1].transform.rotation[2], 'Local X axis');
    await click(page, page.locator('#space-btn'));
    assert.equal((await state(page)).space, 'world');
    console.log('PASS World / Local uses primary object rotation for handle axes');

    await page.keyboard.press('r');
    current = await state(page);
    assert.equal(current.tool, 'scale');
    const scaleHandle = await handle(page, 'scale', 'uniform');
    await drag(page, scaleHandle, { x: scaleHandle.x + 40, y: scaleHandle.y });
    current = await state(page);
    assert.notEqual(current.scene.objects[0].transform.scale[0], 1);
    assert.deepEqual(current.scene.objects[0].transform.scale, current.scene.objects[1].transform.scale);
    assert.equal(current.historyNames.at(-1), 'Scale');
    console.log('PASS uniform Scale changes both objects equally');

    await field(page, 'position', 0, 3.2);
    current = await state(page);
    close(current.scene.objects[1].transform.position[0], 3.2, 'Inspector primary X');
    assert.equal(current.historyNames.at(-1), 'Transform');
    console.log('PASS Inspector edits only the primary object and commits Transform');

    const previousX = current.scene.objects[1].transform.position[0];
    const historyBeforeCancel = current.historyPosition;
    await click(page, page.locator('input[data-transform="position"][data-axis="0"]'));
    await page.keyboard.press('Control+A');
    await page.keyboard.type('9.9');
    close((await state(page)).scene.objects[1].transform.position[0], 9.9, 'Live Inspector value');
    await page.keyboard.press('Escape');
    current = await state(page);
    close(current.scene.objects[1].transform.position[0], previousX, 'Inspector Escape');
    assert.equal(current.historyPosition, historyBeforeCancel);
    const previousY = current.scene.objects[1].transform.position[1];
    const label = await page.locator('[data-inspector-field="position"][data-inspector-axis="1"]').boundingBox();
    await drag(page, { x: label.x + label.width / 2, y: label.y + label.height / 2 },
      { x: label.x + label.width / 2 + 40, y: label.y + label.height / 2 });
    current = await state(page);
    close(current.scene.objects[1].transform.position[1], previousY + 0.4, 'Inspector label drag');
    assert.equal(current.historyNames.at(-1), 'Transform');
    console.log('PASS Inspector live input, Escape rollback, and Y label drag');

    const count = current.scene.objects.length;
    await page.keyboard.press('Control+D');
    current = await state(page);
    assert.equal(current.scene.objects.length, count + 2);
    assert.deepEqual(current.scene.objects.slice(-2).map(object => object.name), ['Block_03', 'Block_04']);
    assert.deepEqual(current.scene.objectSelection.ids, ['block-3', 'block-4']);
    assert.equal(current.historyNames.at(-1), 'Duplicate');
    await page.keyboard.press('Delete');
    current = await state(page);
    assert.equal(current.scene.objects.length, count);
    assert.equal(current.historyNames.at(-1), 'Delete');
    console.log('PASS Ctrl+D duplicates two Blocks and Delete removes them');

    await click(page, page.locator('[data-object="block-1"]'));
    await click(page, page.locator('input[data-transform="position"][data-axis="0"]'));
    await page.keyboard.press('/');
    assert.equal((await state(page)).focus.active, false);
    const first = (await state(page)).scene.objects[0];
    const objectCenter = await worldPoint(page, [first.transform.position[0],
      first.transform.position[1], first.transform.position[2] + first.transform.scale[2]]);
    await page.mouse.click(objectCenter.x, objectCenter.y);
    assert.equal(await page.evaluate(() => document.activeElement?.id), 'viewport');
    await page.keyboard.press('/');
    current = await state(page);
    assert.deepEqual(current.focus.ids, ['block-1']);
    assert.equal(await page.locator('#focus-btn.active').count(), 1);
    await page.keyboard.press('Slash');
    assert.equal((await state(page)).focus.active, false);
    const enteredFrom = (await state(page)).camera;
    await page.keyboard.press('/');
    assert.equal((await state(page)).focus.active, true);
    const focusCamera = current.camera.view;
    const viewport = await page.locator('#viewport').boundingBox();
    await page.mouse.move(viewport.x + viewport.width / 2, viewport.y + viewport.height / 2);
    await page.mouse.wheel(0, 100);
    assert.notDeepEqual((await state(page)).camera.view, focusCamera);
    const second = current.scene.objects[1];
    const otherPoint = await worldPoint(page, [second.transform.position[0],
      second.transform.position[1], second.transform.position[2] + second.transform.scale[2]]);
    await page.mouse.click(otherPoint.x, otherPoint.y);
    assert.ok(!(await state(page)).scene.objectSelection.ids.includes('block-2'));
    await click(page, page.locator('#focus-menu'));
    await click(page, page.locator('[data-focus-mode="ghost"]'));
    current = await state(page);
    assert.equal(current.focus.mode, 'ghost');
    await page.mouse.click(otherPoint.x, otherPoint.y);
    assert.ok(!(await state(page)).scene.objectSelection.ids.includes('block-2'));
    await page.keyboard.press('/');
    const exited = await state(page);
    assert.equal(exited.focus.active, false);
    // D88: leaving focus returns the camera to exactly where it was before entering.
    assert.ok(exited.camera.position.every((v, i) => Math.abs(v - enteredFrom.position[i]) < 1e-6),
      'Exiting focus must restore the camera position from before focus');
    assert.ok(exited.camera.target.every((v, i) => Math.abs(v - enteredFrom.target[i]) < 1e-6),
      'Exiting focus must restore the camera target from before focus');
    console.log('PASS Focus Hide and Ghost exclude other objects from picking; exit restores the camera (D88)');

    const empty = await page.locator('#viewport').boundingBox();
    await page.mouse.click(empty.x + 20, empty.y + 35);
    current = await state(page);
    assert.deepEqual(current.scene.objectSelection.ids, []);
    const cameraBefore = current.camera.view;
    await page.keyboard.press('/');
    current = await state(page);
    assert.equal(current.focus.active, false);
    assert.deepEqual(current.camera.view, cameraBefore);
    assert.ok(current.status.includes('nothing selected'));
    console.log('PASS empty Focus preserves camera and visibility with status feedback');

    await click(page, page.locator('[data-object="block-1"]'));
    await field(page, 'rotation', 2, 90);
    await page.keyboard.press('h');
    current = await state(page);
    assert.equal(current.activeVerb, 'hollow');
    const toolDuringHollow = current.tool;
    const objectsDuringHollow = current.scene.objects;
    await page.keyboard.press('w');
    current = await state(page);
    assert.equal(current.tool, toolDuringHollow);
    assert.deepEqual(current.scene.objects, objectsDuringHollow);
    await page.keyboard.press('Enter');
    current = await state(page);
    assert.equal(current.scene.objects[0].mesh.faces.length, 12);
    console.log('PASS rotated Block hollows; W cannot switch tools during Hollow');

    await click(page, page.locator('[data-object="block-2"]'));
    await field(page, 'position', 0, 8);
    await field(page, 'position', 1, 1);
    await field(page, 'rotation', 2, 0);
    for (const axis of [0, 1, 2]) await field(page, 'scale', axis, 1);
    await page.keyboard.press('o');
    const openingStart = await worldPoint(page, [8, 0, 0.32]);
    const openingEnd = await worldPoint(page, [8.6, 0, 1.6]);
    await drag(page, openingStart, openingEnd);
    current = await state(page);
    const outline = current.overlay.find(item => item.kind === 'opening-outline');
    assert.ok(outline, 'Opening must show a wall outline on moved Block');
    assert.equal(outline.world.length, 4);
    outline.world.forEach((point, index) => close(point[1], 0, `Opening wall corner ${index}`));
    await page.keyboard.press('Enter');
    current = await state(page);
    assert.ok(current.scene.objects[1].mesh.faces.length > 6);
    console.log('PASS Opening on moved Block stays on its world wall plane');

    assert.deepEqual(errors, []);
  } finally {
    await browser.close();
    server.kill();
  }
}

run().catch(error => { console.error(error); server.kill(); process.exitCode = 1; });
