const assert = require('node:assert/strict');
const fs = require('node:fs');
const { spawn } = require('node:child_process');
const path = require('node:path');
const { chromium } = require('playwright');
const { decode } = require('./png.cjs');

const root = path.resolve(__dirname, '..');
const output = path.join(root, 'test-output', 'hollow-feel');
fs.mkdirSync(output, { recursive: true });
const server = spawn(process.execPath, ['serve.cjs'], { cwd: root, stdio: 'ignore' });
const adjustingStatus = 'Hollow · move to set thickness · Click/Enter confirm · Esc cancel';
const appliedStatus = 'Hollow applied · drag handle to fine-tune';

async function waitForServer() {
  for (let attempt = 0; attempt < 50; attempt++) {
    try { if ((await fetch('http://localhost:4390')).ok) return; } catch {}
    await new Promise(resolve => setTimeout(resolve, 100));
  }
  throw new Error('Server did not start');
}

function transform(matrix, point) {
  return [0, 1, 2, 3].map(row => matrix[row] * point[0] + matrix[row + 4] * point[1] +
    matrix[row + 8] * point[2] + matrix[row + 12] * point[3]);
}

async function state(page) { return page.evaluate(() => window.__r3Read()); }

async function worldPoint(page, point) {
  const camera = (await state(page)).camera;
  const bounds = await page.locator('#viewport').boundingBox();
  const view = transform(camera.view, [...point, 1]);
  const clip = transform(camera.projection, view);
  return { x: bounds.x + (clip[0] / clip[3] + 1) * camera.canvas.width / 2,
    y: bounds.y + (1 - clip[1] / clip[3]) * camera.canvas.height / 2 };
}

async function lineTarget(page, thickness) {
  const handle = (await state(page)).overlay.find(item =>
    item.kind === 'hollow-follow' || item.kind === 'hollow-handle');
  assert.ok(handle, 'Hollow measurement line must be exposed');
  const [origin, direction] = handle.world;
  const point = origin.map((value, axis) => value + (direction[axis] - value) * thickness);
  const projected = await worldPoint(page, point);
  return { x: Math.round(projected.x), y: Math.round(projected.y) };
}

async function dragTarget(page, handle, thicknessChange) {
  const canvas = await page.locator('#viewport').boundingBox();
  const origin = await worldPoint(page, handle.world[0]);
  const direction = await worldPoint(page, handle.world[1]);
  const scale = thicknessChange / 0.2;
  return { x: Math.round(canvas.x + handle.screen[2][0] + (direction.x - origin.x) * scale),
    y: Math.round(canvas.y + handle.screen[2][1] + (direction.y - origin.y) * scale) };
}

async function click(page, locator) {
  const box = await locator.boundingBox();
  assert.ok(box, 'Control must be visible');
  await page.mouse.click(box.x + box.width / 2, box.y + box.height / 2);
}

function brightness(image, x, y) {
  const index = (y * image.width + x) * 4;
  return (image.data[index] + image.data[index + 1] + image.data[index + 2]) / 3;
}

function median(values) {
  const sorted = values.slice().sort((left, right) => left - right);
  return sorted[Math.floor(sorted.length / 2)];
}

async function emptyViewportChecks(page) {
  await click(page, page.locator('[data-verb="hollow"]'));
  assert.equal((await state(page)).status, 'Hollow: select one or more boxes');
  await click(page, page.locator('[data-tool="cylinder"]'));
  assert.equal((await state(page)).status, 'Not in R3');
  await page.waitForTimeout(3100);
  assert.equal((await state(page)).status,
    'Ready · Q select · W move · E rotate · R scale · B H O verbs · / focus · F frame');
  const before = (await state(page)).camera.view;
  await page.keyboard.press('f');
  assert.deepEqual((await state(page)).camera.view, before);
  assert.equal((await state(page)).status, 'F · nothing selected');
  const bounds = await page.locator('#viewport').boundingBox();
  const image = decode(await page.screenshot({ path: path.join(output, 'empty.png') }));
  const lineCounts = [];
  for (const fraction of [0.12, 0.22, 0.32]) {
    const y = Math.round(bounds.y + bounds.height * fraction);
    const values = Array.from({ length: Math.floor(bounds.width) }, (_, index) =>
      brightness(image, Math.floor(bounds.x) + index, y));
    const baseline = median(values);
    let bright = false, count = 0;
    for (const value of values) {
      const high = value > baseline + 10;
      if (high && !bright) count++;
      bright = high;
    }
    lineCounts.push(count);
    assert.ok(count <= 60, `Upper-third grid exceeds one-meter line density at ${fraction}: ${count}`);
  }
  console.log(`PASS empty upper-third grid has no fine lines: ${lineCounts.join(', ')}`);
}

async function createBlock(page) {
  await page.keyboard.press('b');
  const start = await worldPoint(page, [0, 0, 0]);
  const end = await worldPoint(page, [4, 6.4, 0]);
  await page.mouse.move(start.x, start.y);
  await page.mouse.down();
  await page.mouse.move(end.x, end.y, { steps: 12 });
  await page.mouse.up();
  await page.keyboard.type('3.2');
  await page.keyboard.press('Tab');
  await page.keyboard.type('4');
  await page.keyboard.press('Tab');
  await page.keyboard.type('6.4');
  await page.keyboard.press('Enter');
  assert.equal((await state(page)).scene.objects[0].mesh.faces.length, 6);
}

async function assertProjectedHandle(page) {
  const current = await state(page);
  const handle = current.overlay.find(item => item.kind === 'hollow-handle');
  assert.ok(handle, 'Completed Hollow handle must remain visible');
  const projected = await worldPoint(page, handle.world[2]);
  const canvas = await page.locator('#viewport').boundingBox();
  const error = Math.hypot(projected.x - canvas.x - handle.screen[2][0],
    projected.y - canvas.y - handle.screen[2][1]);
  assert.ok(error <= 1, `Handle reprojection error ${error.toFixed(3)} px`);
}

async function run() {
  await waitForServer();
  const browser = await chromium.launch({ headless: true });
  const page = await browser.newPage({ viewport: { width: 1920, height: 1040 }, deviceScaleFactor: 1 });
  try {
    await page.goto('http://localhost:4390');
    await page.locator('#viewport').waitFor();
    assert.equal(await page.locator('[data-verb="hollow"]').getAttribute('title'),
      'Hollow: select one or more boxes');
    await emptyViewportChecks(page);
    await createBlock(page);
    const hollow = page.locator('[data-verb="hollow"]');
    const button = await hollow.boundingBox();
    await page.mouse.move(button.x + button.width / 2, button.y + button.height / 2);
    await page.mouse.down();
    const pressed = await page.evaluate(() => {
      const style = getComputedStyle(document.querySelector('[data-verb="hollow"]'));
      return { transform: style.transform, background: style.backgroundColor };
    });
    assert.equal(pressed.transform, 'matrix(1, 0, 0, 1, 0, 1)');
    assert.equal(pressed.background, 'rgb(31, 32, 33)');
    await page.mouse.up();
    assert.equal((await state(page)).status, adjustingStatus);
    assert.ok((await hollow.getAttribute('class')).includes('active'));
    assert.equal(await page.locator('.hollow-follow').count(), 1);

    await page.mouse.move(...Object.values(await lineTarget(page, 0.16)));
    assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.16 m');
    const shortMove = await lineTarget(page, 0.80);
    const anchor = await lineTarget(page, 0.16);
    assert.ok(Math.hypot(shortMove.x - anchor.x, shortMove.y - anchor.y) <= 30);
    await page.mouse.move(shortMove.x, shortMove.y);
    assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.32 m');
    await page.mouse.move(...Object.values(await lineTarget(page, 1.76)));
    assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.48 m');
    console.log('PASS button Hollow follows the three-dimensional measurement line at 0.48 m');

    await page.mouse.move(...Object.values(await lineTarget(page, 0.96)));
    assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.32 m');
    await page.keyboard.down('Control');
    await page.mouse.move(...Object.values(await lineTarget(page, 1.38)));
    await page.keyboard.up('Control');
    assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.40 m');
    console.log('PASS grid snap and Ctrl unsnap use the same measurement line');

    await page.mouse.move(button.x + button.width / 2, button.y + button.height / 2);
    assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.40 m');
    await page.mouse.move(...Object.values(await lineTarget(page, 2.5)));
    assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.40 m');
    console.log('PASS pointer movement outside the canvas preserves Hollow thickness');

    await page.keyboard.type('0.64');
    assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.64 m');
    await page.mouse.move(...Object.values(await lineTarget(page, 1.76)));
    assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.64 m');
    console.log('PASS typed thickness stops pointer following for this Hollow operation');

    const beforeConfirm = await state(page);
    await page.mouse.down();
    const applied = await state(page);
    assert.equal(applied.activeVerb, null);
    assert.equal(applied.completedHollow, true);
    assert.equal(applied.historyPosition, beforeConfirm.historyPosition + 1);
    assert.equal(applied.status, appliedStatus);
    assert.ok(!(await hollow.getAttribute('class')).includes('active'));
    assert.ok(applied.overlay.some(item => item.kind === 'hollow-handle'));
    await page.mouse.up();
    console.log('PASS viewport mouse-down enters completed Hollow with a persistent handle');

    const canvas = await page.locator('#viewport').boundingBox();
    await page.mouse.move(canvas.x + canvas.width / 2, canvas.y + canvas.height / 2);
    await page.mouse.down({ button: 'right' });
    await page.keyboard.down('w');
    await page.waitForTimeout(400);
    await page.keyboard.up('w');
    await page.mouse.up({ button: 'right' });
    assert.equal((await state(page)).completedHollow, true);
    await assertProjectedHandle(page);
    console.log('PASS completed Hollow survives camera flight and handle projection stays within 1 px');

    const beforeFineTune = await state(page);
    const handle = beforeFineTune.overlay.find(item => item.kind === 'hollow-handle');
    await page.mouse.move(canvas.x + handle.screen[2][0], canvas.y + handle.screen[2][1]);
    await page.mouse.down();
    const smallDrag = await dragTarget(page, handle, 0.16);
    await page.mouse.move(smallDrag.x, smallDrag.y, { steps: 4 });
    assert.equal((await state(page)).lastOperation.params.thickness, 0.8);
    const target = await dragTarget(page, handle, -0.32);
    await page.mouse.move(target.x, target.y, { steps: 12 });
    await page.mouse.up();
    const tuned = await state(page);
    assert.equal(tuned.completedHollow, true);
    assert.equal(tuned.historyPosition, beforeFineTune.historyPosition);
    assert.equal(tuned.historyLength, beforeFineTune.historyLength);
    assert.equal(tuned.lastOperation.params.thickness, 0.32);
    assert.equal(await page.locator('[data-param="thickness"]').inputValue(), '0.32');
    console.log('PASS completed handle fine-tunes the same history step and LAST OPERATION');

    const handleBeforeCancel = tuned.overlay.find(item => item.kind === 'hollow-handle');
    await page.mouse.move(canvas.x + handleBeforeCancel.screen[2][0],
      canvas.y + handleBeforeCancel.screen[2][1]);
    await page.mouse.down();
    const cancelTarget = await dragTarget(page, handleBeforeCancel, 0.16);
    await page.mouse.move(cancelTarget.x, cancelTarget.y, { steps: 8 });
    await page.keyboard.press('Escape');
    await page.mouse.up();
    assert.equal((await state(page)).lastOperation.params.thickness, 0.32);
    assert.equal((await state(page)).completedHollow, true);
    console.log('PASS Escape during completed handle drag restores its starting thickness');

    await page.mouse.click(canvas.x + canvas.width - 80, canvas.y + 150);
    let current = await state(page);
    assert.equal(current.completedHollow, false);
    assert.ok(!current.overlay.some(item => item.kind === 'hollow-handle'));
    const positionAfterClear = current.historyPosition;
    await page.mouse.click(canvas.x + canvas.width - 80, canvas.y + 150);
    assert.equal((await state(page)).historyPosition, positionAfterClear);
    console.log('PASS another viewport click ends completed Hollow; empty selection click adds no step');

    await page.keyboard.press('Control+Z');
    current = await state(page);
    assert.equal(current.status, 'Undo: Select');
    await page.keyboard.press('Control+Z');
    assert.equal((await state(page)).status, 'Undo: Hollow');
    assert.equal((await state(page)).scene.objects[0].mesh.faces.length, 6);
    console.log('PASS undo names the selection and Hollow history steps');

    await page.mouse.move(button.x + button.width / 2, button.y + button.height / 2);
    await page.keyboard.press('h');
    assert.equal((await state(page)).status, adjustingStatus);
    await page.mouse.move(...Object.values(await lineTarget(page, 0.16)));
    await page.mouse.move(...Object.values(await lineTarget(page, 1.76)));
    assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.48 m');
    await page.keyboard.press('Escape');
    assert.equal((await state(page)).scene.objects[0].mesh.faces.length, 6);
    assert.equal((await state(page)).completedHollow, false);
    console.log('PASS H from Toolbox follows the same 3D line and Escape restores the solid box');

    await page.keyboard.press('Control+Y');
    assert.equal((await state(page)).status, 'Redo: Hollow');
    assert.equal(await hollow.getAttribute('title'), 'Hollow: Block_01 is not a solid box');
    console.log('PASS selected Hollow mesh reports its name as a non-solid box');

    await page.keyboard.press('Control+Z');
    await click(page, hollow);
    await click(page, page.locator('[data-tool="cylinder"]'));
    assert.equal((await state(page)).status, 'Not in R3');
    assert.equal((await state(page)).activeVerb, 'hollow');
    await page.waitForTimeout(3100);
    assert.equal((await state(page)).status, adjustingStatus);
    await page.keyboard.press('Escape');
    console.log('PASS gray Toolbox feedback restores the active Hollow prompt after three seconds');

    const positionBeforeButton = (await state(page)).historyPosition;
    await click(page, hollow);
    await click(page, hollow);
    assert.equal((await state(page)).historyPosition, positionBeforeButton + 1);
    assert.equal((await state(page)).completedHollow, true);
    await page.keyboard.press('Control+Z');
    await click(page, hollow);
    await click(page, page.locator('[data-verb="opening"]'));
    assert.equal((await state(page)).activeVerb, null);
    assert.equal((await state(page)).historyPosition, positionBeforeButton);
    console.log('PASS same button confirms Hollow; another verb cancels without starting');

    await click(page, hollow);
    await click(page, page.locator('[data-param="thickness"]'));
    await page.keyboard.press('Control+A');
    await page.keyboard.type('0.32');
    assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.32 m');
    await page.keyboard.press('Enter');
    assert.equal((await state(page)).lastOperation.params.thickness, 0.32);
    await page.keyboard.press('Control+Z');
    assert.equal((await state(page)).lastOperation.id, 'block');
    assert.equal((await state(page)).lastOperation.readOnly, false);
    await page.keyboard.press('Control+Z');
    assert.equal((await state(page)).lastOperation, null);
    assert.ok(await page.evaluate(() => document.querySelector('#operation').classList.contains('hidden')));
    await page.keyboard.press('Control+Y');
    assert.equal((await state(page)).lastOperation.id, 'block');
    await page.keyboard.press('Control+Y');
    assert.equal((await state(page)).lastOperation.id, 'hollow');
    console.log('PASS active LAST OPERATION input and undo/redo restore the top operation');
    console.log('Hollow feel passed');
  } finally { await page.close(); await browser.close(); }
}

run().catch(error => { console.error(error); process.exitCode = 1; }).finally(() => server.kill());
