const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { chromium } = require('playwright');
const { decode } = require('./png.cjs');

const root = path.resolve(__dirname, '..');
const output = path.join(root, 'test-output', 'hollow-feel');
const idleStatus = 'Ready · B Block · H Hollow · O Opening · F frame selection · RMB fly';
fs.mkdirSync(output, { recursive: true });
const server = spawn(process.execPath, ['serve.cjs'], { cwd: root, stdio: 'ignore' });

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

async function worldPoint(page, position) {
  const camera = await page.evaluate(() => window.__r3Read().camera);
  const bounds = await page.locator('#viewport').boundingBox();
  const view = transform(camera.view, [...position, 1]);
  const clip = transform(camera.projection, view);
  return { x: bounds.x + (clip[0] / clip[3] + 1) * camera.canvas.width / 2,
    y: bounds.y + (1 - clip[1] / clip[3]) * camera.canvas.height / 2 };
}

async function click(page, locator) {
  const box = await locator.boundingBox();
  assert.ok(box, 'Control must be visible');
  await page.mouse.click(box.x + box.width / 2, box.y + box.height / 2);
}

async function state(page) { return page.evaluate(() => window.__r3Read()); }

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
  assert.deepEqual([...(await state(page)).scene.objects[0].mesh.faces].length, 6);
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
  const hollow = page.locator('[data-verb="hollow"]');
  assert.equal(await hollow.getAttribute('title'), 'Hollow: select one or more boxes');
  assert.equal(await page.locator('[data-verb="opening"]').getAttribute('title'),
    'Opening: select an object with a wall');
  await click(page, hollow);
  assert.equal((await state(page)).status, 'Hollow: select one or more boxes');
  await click(page, page.locator('[data-tool="cylinder"]'));
  assert.equal((await state(page)).status, 'Not in R3');
  await page.waitForTimeout(3100);
  assert.equal((await state(page)).status, idleStatus);
  console.log('PASS unavailable Toolbox reason, Not in R3 feedback, and three-second return');

  const before = (await state(page)).camera.view;
  await page.keyboard.press('f');
  const after = await state(page);
  assert.deepEqual(after.camera.view, before);
  assert.equal(after.status, 'F · nothing selected');
  console.log('PASS F with empty selection leaves camera unchanged');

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

async function handleDragCheck(page) {
  const start = await worldPoint(page, [2, 0.16, 3.04]);
  const end = await worldPoint(page, [2, 0.32, 3.2]);
  const handle = await page.locator('.hollow-handle').boundingBox();
  assert.ok(Math.hypot(start.x - handle.x - handle.width / 2,
    start.y - handle.y - handle.height / 2) < 2, 'Handle must project to inner top edge');
  const history = (await state(page)).historyPosition;
  await page.mouse.move(start.x, start.y);
  await page.mouse.down();
  assert.equal((await state(page)).historyPosition, history);
  await page.mouse.move(end.x, end.y, { steps: 12 });
  await page.mouse.up();
  const preview = await state(page);
  assert.equal(preview.activeVerb, 'hollow');
  assert.equal(preview.historyPosition, history);
  assert.ok(Math.abs(preview.scene.objects[0].mesh.faces.length - 6) < 1e-6);
  assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.32 m');
  const viewport = await page.locator('#viewport').boundingBox();
  await page.mouse.click(viewport.x + viewport.width - 80, viewport.y + 150);
  const confirmed = await state(page);
  assert.equal(confirmed.activeVerb, null, confirmed.status);
  assert.equal(confirmed.historyPosition, history + 1);
  assert.equal(confirmed.lastOperation.params.thickness, 0.32);
  console.log('PASS projected handle drag adjusts thickness without confirming, then viewport click confirms');
}

async function hollowChecks(page) {
  const hollow = page.locator('[data-verb="hollow"]');
  const opening = page.locator('[data-verb="opening"]');
  const viewport = await page.locator('#viewport').boundingBox();
  assert.equal(await hollow.getAttribute('title'), 'Hollow (H)');
  assert.equal(await opening.getAttribute('title'), 'Opening (O)');
  assert.equal(await page.locator('[data-verb="block"] .key-tag').textContent(), 'B');
  assert.equal(await page.locator('[data-verb="hollow"] .key-tag').textContent(), 'H');
  assert.equal(await page.locator('[data-verb="opening"] .key-tag').textContent(), 'O');
  assert.equal(await page.locator('[data-tool="clip"] .key-tag').count(), 0);
  const firstBox = await hollow.boundingBox();
  await page.mouse.move(firstBox.x + firstBox.width / 2, firstBox.y + firstBox.height / 2);
  await page.mouse.down();
  const pressed = await page.evaluate(() => {
    const style = getComputedStyle(document.querySelector('[data-verb="hollow"]'));
    return { transform: style.transform, background: style.backgroundColor };
  });
  assert.equal(pressed.transform, 'matrix(1, 0, 0, 1, 0, 1)');
  assert.equal(pressed.background, 'rgb(31, 32, 33)');
  await page.mouse.up();
  assert.equal(await hollow.getAttribute('class'), 'tool active');
  assert.ok((await state(page)).status.includes('Click/Enter confirm · Esc cancel'));
  await page.screenshot({ path: path.join(output, 'hollow-preview.png') });
  await page.mouse.move(viewport.x + viewport.width / 2, viewport.y + viewport.height / 2);
  await page.mouse.move(viewport.x + viewport.width - 30, viewport.y + viewport.height / 2);
  assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.16 m');
  await click(page, hollow);
  let current = await state(page);
  assert.equal(current.activeVerb, null, `${current.status} | disabled=${await hollow.getAttribute('aria-disabled')}` +
    ` unavailable=${await hollow.getAttribute('data-unavailable')}`);
  assert.equal(current.historyPosition, 2);
  assert.equal(current.lastOperation.params.thickness, 0.16);
  assert.equal(current.status, idleStatus);
  assert.ok(!(await hollow.getAttribute('class')).includes('active'));
  console.log('PASS button Hollow ignores pointer movement; same button confirms and restores idle state');

  await page.mouse.move(viewport.x + viewport.width - 40, viewport.y + 70);
  await page.mouse.down();
  await page.mouse.move(viewport.x + viewport.width - 80, viewport.y + 90);
  await page.mouse.up();
  current = await state(page);
  assert.equal(current.scene.objects.length, 1);
  assert.equal(current.historyPosition, 2);
  console.log('PASS post-confirm viewport drag does not create another object or history step');

  await page.keyboard.press('Control+Z');
  assert.equal((await state(page)).scene.objects[0].mesh.faces.length, 6);
  await click(page, hollow);
  await handleDragCheck(page);
  await page.keyboard.press('Control+Z');

  await page.mouse.move(viewport.x + viewport.width / 2, viewport.y + viewport.height / 2);
  await page.keyboard.press('h');
  await page.mouse.move(viewport.x + viewport.width / 2 + 100, viewport.y + viewport.height / 2);
  assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.64 m');
  await page.keyboard.press('Escape');
  assert.equal((await state(page)).scene.objects[0].mesh.faces.length, 6);
  assert.equal((await state(page)).status, idleStatus);
  console.log('PASS H inside viewport uses keydown position and Escape restores solid block');

  const button = await hollow.boundingBox();
  await page.mouse.move(button.x + button.width / 2, button.y + button.height / 2);
  await page.keyboard.press('h');
  await page.mouse.move(viewport.x + viewport.width / 2, viewport.y + viewport.height / 2);
  await page.mouse.move(viewport.x + viewport.width - 30, viewport.y + viewport.height / 2);
  assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.16 m');
  await page.keyboard.press('Escape');
  console.log('PASS H outside viewport falls back to button-style fixed thickness');

  await click(page, hollow);
  const unsnappedStart = await worldPoint(page, [2, 0.16, 3.04]);
  const unsnappedEnd = await worldPoint(page, [2, 0.25, 3.2]);
  await page.mouse.move(unsnappedStart.x, unsnappedStart.y);
  await page.mouse.down();
  await page.keyboard.down('Control');
  await page.mouse.move(unsnappedEnd.x, unsnappedEnd.y, { steps: 12 });
  await page.mouse.up();
  await page.keyboard.up('Control');
  assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.25 m');
  await page.keyboard.press('Escape');
  console.log('PASS Ctrl handle drag temporarily disables snapping');

  await click(page, hollow);
  const beforeFly = await page.locator('.hollow-handle').boundingBox();
  await page.mouse.move(viewport.x + viewport.width / 2, viewport.y + viewport.height / 2);
  await page.mouse.down({ button: 'right' });
  await page.keyboard.down('w');
  await page.waitForTimeout(160);
  await page.keyboard.up('w');
  await page.mouse.up({ button: 'right' });
  const afterFly = await page.locator('.hollow-handle').boundingBox();
  assert.ok(Math.hypot(afterFly.x - beforeFly.x, afterFly.y - beforeFly.y) > 1);
  await page.keyboard.press('Escape');
  console.log('PASS Hollow handle follows the camera during RMB flight');

  await click(page, hollow);
  const handle = await page.locator('.hollow-handle').boundingBox();
  await page.mouse.click(handle.x + handle.width / 2, handle.y + handle.height / 2);
  assert.equal((await state(page)).activeVerb, 'hollow');
  await page.mouse.click(viewport.x + viewport.width - 80, viewport.y + 150);
  assert.equal((await state(page)).historyPosition, 2);
  await page.keyboard.press('Control+Z');
  console.log('PASS handle press and release keeps preview until another viewport click');

  await click(page, hollow);
  await click(page, opening);
  current = await state(page);
  assert.equal(current.activeVerb, null);
  assert.equal(current.scene.objects[0].mesh.faces.length, 6);
  assert.equal(current.historyPosition, 1);
  console.log('PASS clicking another verb cancels Hollow without starting Opening');

  await click(page, hollow);
  await click(page, page.locator('[data-param="thickness"]'));
  await page.keyboard.press('Control+A');
  await page.keyboard.type('0.32');
  current = await state(page);
  assert.equal(current.activeVerb, 'hollow');
  assert.equal(current.historyPosition, 1);
  assert.equal(await page.locator('.hollow-handle-label').textContent(), '0.32 m');
  assert.ok((await hollow.getAttribute('class')).includes('active'));
  await page.keyboard.press('Enter');
  current = await state(page);
  assert.equal(current.activeVerb, null);
  assert.equal(current.lastOperation.params.thickness, 0.32);
  console.log('PASS active LAST OPERATION input changes preview and Enter confirms');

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
  console.log('PASS undo and redo restore editable top operation or hide it in empty scene');
}

async function run() {
  await waitForServer();
  const browser = await chromium.launch({ headless: true });
  const page = await browser.newPage({ viewport: { width: 1920, height: 1040 }, deviceScaleFactor: 1 });
  try {
    await page.goto('http://localhost:4390');
    await page.locator('#viewport').waitFor();
    await emptyViewportChecks(page);
    await createBlock(page);
    await hollowChecks(page);
    console.log('Hollow feel passed');
  } finally { await page.close(); await browser.close(); }
}

run().catch(error => { console.error(error); process.exitCode = 1; }).finally(() => server.kill());
