const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { chromium } = require('playwright');

const root = path.resolve(__dirname, '..');
const output = path.join(root, 'test-output');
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
  return [0, 1, 2, 3].map(row =>
    matrix[row] * point[0] + matrix[row + 4] * point[1] +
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
  assert.ok(box, 'Clickable control must be visible');
  await page.mouse.click(box.x + box.width / 2, box.y + box.height / 2);
}

async function dragWorld(page, start, end) {
  const a = await worldPoint(page, start), b = await worldPoint(page, end);
  await page.mouse.move(a.x, a.y);
  await page.mouse.down();
  await page.mouse.move(b.x, b.y, { steps: 12 });
  await page.mouse.up();
}

async function runAt(browser, width, height) {
  const page = await browser.newPage({ viewport: { width, height }, deviceScaleFactor: 1 });
  const errors = [], requests = [];
  page.on('pageerror', error => errors.push(error.message));
  page.on('request', request => requests.push(request.url()));
  const snapshot = () => page.evaluate(() => window.__r3Read());
  const image = step => page.screenshot({ path: path.join(output, `${width}x${height}-step-${step}.png`) });
  try {
    await page.goto('http://localhost:4390');
    await page.locator('#viewport').waitFor();
    await image(0);
    await page.keyboard.press('b');
    const start = await worldPoint(page, [0, 0, 0]);
    await page.mouse.move(start.x, start.y);
    assert.equal(await page.locator('.snap-crosshair').count(), 1);
    await dragWorld(page, [0, 0, 0], [4, 6.4, 0]);
    assert.ok((await page.locator('#view-overlay').innerText()).includes('m'));
    await page.keyboard.type('3.2');
    await page.keyboard.press('Tab');
    await page.keyboard.type('4');
    await page.keyboard.press('Tab');
    await page.keyboard.type('6.4');
    await page.keyboard.press('Enter');
    let state = await snapshot();
    assert.equal(state.scene.objects[0].name, 'Block_01');
    assert.equal(state.scene.objects[0].mesh.faces.length, 6);
    assert.deepEqual([state.lastOperation.params.width, state.lastOperation.params.depth,
      state.lastOperation.params.height], [4, 6.4, 3.2]);
    await image(1);
    console.log(`PASS ${width}x${height} Block via world-projected drag and numeric fields`);

    await click(page, page.locator('[data-verb="hollow"]'));
    await page.keyboard.press('Enter');
    state = await snapshot();
    assert.equal(state.scene.objects[0].mesh.faces.length, 12);
    assert.equal(state.historyPosition, 2);
    await image(2);
    console.log(`PASS ${width}x${height} Hollow via Toolbox and Enter`);

    await click(page, page.locator('[data-verb="opening"]'));
    const doorStart = await worldPoint(page, [2, 0, 0.36]);
    const doorEnd = await worldPoint(page, [3, 0, 2.2]);
    await page.mouse.move(doorStart.x, doorStart.y);
    await page.mouse.down();
    await page.mouse.move(doorEnd.x, doorEnd.y, { steps: 12 });
    assert.equal(await page.locator('.opening-outline polygon').count(), 1);
    state = await snapshot();
    assert.ok(state.status.includes('door'), `Expected door preview: ${state.status}`);
    await page.mouse.up();
    await image(3);
    await page.keyboard.press('Enter');
    await click(page, page.locator('[data-param="width"]'));
    await page.keyboard.press('Control+A');
    await page.keyboard.type('1.12');
    state = await snapshot();
    assert.ok(Math.abs(state.lastOperation.params.width - 1.12) < 1e-6, state.status);
    await page.keyboard.press('Enter');
    await click(page, page.locator('[data-param="height"]'));
    await page.keyboard.press('Control+A');
    await page.keyboard.type('2.24');
    state = await snapshot();
    assert.ok(Math.abs(state.lastOperation.params.height - 2.24) < 1e-6, state.status);
    await page.keyboard.press('Enter');
    state = await snapshot();
    assert.equal(state.historyPosition, 3);
    await click(page, page.locator('[data-param="width"]'));
    await page.keyboard.press('Control+A');
    await page.keyboard.type('1.6');
    assert.ok(Math.abs((await snapshot()).lastOperation.params.width - 1.6) < 1e-6);
    await page.keyboard.press('Escape');
    assert.ok(Math.abs((await snapshot()).lastOperation.params.width - 1.12) < 1e-6);
    assert.equal(await page.evaluate(() => document.activeElement?.id), 'viewport');
    assert.ok((await page.locator('#right-content').textContent()).includes('Valid'));
    if (width === 1920) {
      const palette = await page.evaluate(() => {
        const element = document.querySelector('#palette');
        return [element.scrollHeight, element.clientHeight];
      });
      assert.ok(palette[0] <= palette[1], `Object toolbox scrolls: ${palette}`);
    }
    await image(4);
    console.log(`PASS ${width}x${height} Opening door snap and immediate Last Operation edit`);

    const concrete = await page.locator('[data-material="Concrete"]').boundingBox();
    const wall = await worldPoint(page, [0.5, 0, 2.7]);
    await page.mouse.move(concrete.x + concrete.width / 2, concrete.y + concrete.height / 2);
    await page.mouse.down();
    await page.mouse.move(wall.x, wall.y, { steps: 12 });
    await page.mouse.up();
    state = await snapshot();
    assert.equal(state.historyPosition, 4);
    assert.equal(state.scene.objects[0].mesh.faces.filter(face => face.material === 'Concrete').length, 1);
    await image(5);
    console.log(`PASS ${width}x${height} Concrete drag applies to one face`);

    for (let step = 0; step < 3; step++) await page.keyboard.press('Control+Z');
    state = await snapshot();
    assert.equal(state.scene.objects[0].mesh.faces.length, 6);
    await image(6);
    await page.keyboard.press('Control+Z');
    state = await snapshot();
    assert.equal(state.scene.objects.length, 0);
    await image(7);
    for (let step = 0; step < 4; step++) await page.keyboard.press('Control+Y');
    state = await snapshot();
    assert.equal(state.scene.objects[0].mesh.faces.filter(face => face.material === 'Concrete').length, 1);
    assert.equal(state.historyPosition, 4);
    await image(8);
    console.log(`PASS ${width}x${height} Four undo and redo steps restore the scene`);

    await page.keyboard.press('Tab');
    await page.keyboard.press('3');
    const frontFace = await worldPoint(page, [0.5, 0, 1.5]);
    const sideFace = await worldPoint(page, [4, 3, 1.5]);
    await page.mouse.click(frontFace.x, frontFace.y);
    await page.keyboard.down('Shift');
    await page.mouse.click(sideFace.x, sideFace.y);
    await page.keyboard.up('Shift');
    state = await snapshot();
    assert.equal(state.level, 'modeling');
    assert.equal(Object.values(state.scene.componentSelection.byObject)
      .reduce((count, part) => count + part.faces.length, 0), 2);
    if (width === 1920) {
      const palette = await page.evaluate(() => {
        const element = document.querySelector('#palette');
        return [element.scrollHeight, element.clientHeight];
      });
      assert.ok(palette[0] <= palette[1], `Modeling toolbox scrolls: ${palette}`);
    }
    await page.keyboard.press('Control+A');
    state = await snapshot();
    assert.equal(Object.values(state.scene.componentSelection.byObject)
      .reduce((count, part) => count + part.faces.length, 0), state.scene.objects[0].mesh.faces.length);
    await page.keyboard.press('Control+Z');
    state = await snapshot();
    assert.equal(Object.values(state.scene.componentSelection.byObject)
      .reduce((count, part) => count + part.faces.length, 0), 0);
    assert.equal(state.historyPosition, 4);
    console.log(`PASS ${width}x${height} Face selection, Shift toggle, Select All, selection undo`);

    await page.keyboard.press('Tab');
    await page.keyboard.press('b');
    await page.keyboard.press('Tab');
    state = await snapshot();
    assert.equal(state.level, 'object');
    assert.equal(state.activeVerb, 'block');
    await page.mouse.move(frontFace.x, frontFace.y);
    await page.mouse.down({ button: 'right' });
    await page.keyboard.down('w');
    await page.mouse.move(frontFace.x + 20, frontFace.y + 5);
    await page.keyboard.up('w');
    await page.mouse.up({ button: 'right' });
    assert.equal((await snapshot()).activeVerb, 'block');
    await page.keyboard.press('Escape');
    assert.equal((await snapshot()).activeVerb, null);
    console.log(`PASS ${width}x${height} Modal Tab, right mouse flight, Escape cancel`);
    assert.deepEqual(errors, []);
    assert.ok(requests.every(url => new URL(url).hostname === 'localhost'));
    console.log(`PASS ${width}x${height} Zero page errors and localhost-only requests`);
  } finally {
    await page.close();
  }
}

async function run() {
  await waitForServer();
  const browser = await chromium.launch({ headless: true });
  try {
    await runAt(browser, 1920, 1040);
    await runAt(browser, 1366, 768);
    console.log('Story 1 passed at both resolutions');
  } finally { await browser.close(); }
}

run().catch(error => { console.error(error); process.exitCode = 1; }).finally(() => server.kill());
