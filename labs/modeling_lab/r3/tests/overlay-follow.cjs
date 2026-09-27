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

async function click(page, locator) {
  const box = await locator.boundingBox();
  assert.ok(box, 'Control must be visible');
  await page.mouse.click(box.x + box.width / 2, box.y + box.height / 2);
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
}

async function verifyOpening(page) {
  const current = await state(page);
  const outline = current.overlay.find(item => item.kind === 'opening-outline');
  assert.ok(outline, 'Opening outline must be exposed');
  assert.equal(outline.world.length, 4);
  assert.equal(outline.screen.length, 4);
  const bounds = await page.locator('#viewport').boundingBox();
  const drawn = (await page.locator('.opening-outline polygon').getAttribute('points'))
    .trim().split(/\s+/).map(pair => pair.split(',').map(Number));
  assert.equal(drawn.length, 4);
  for (let index = 0; index < 4; index++) {
    const world = outline.world[index];
    assert.ok(Math.abs(world[1]) < 1e-6, `Opening corner ${index} left the front wall plane`);
    const projection = await worldPoint(page, world);
    const screen = outline.screen[index];
    const error = Math.hypot(projection.x - bounds.x - screen[0], projection.y - bounds.y - screen[1]);
    const domError = Math.hypot(drawn[index][0] - screen[0], drawn[index][1] - screen[1]);
    assert.ok(error <= 1, `Opening corner ${index} projection error ${error.toFixed(3)} px`);
    assert.ok(domError <= 1, `Opening corner ${index} DOM error ${domError.toFixed(3)} px`);
  }
}

async function run() {
  await waitForServer();
  const browser = await chromium.launch({ headless: true });
  const page = await browser.newPage({ viewport: { width: 1920, height: 1040 }, deviceScaleFactor: 1 });
  try {
    await page.goto('http://localhost:4390');
    await page.locator('#viewport').waitFor();
    await createBlock(page);
    await click(page, page.locator('[data-verb="hollow"]'));
    await page.keyboard.press('Enter');
    await click(page, page.locator('[data-verb="opening"]'));
    const start = await worldPoint(page, [2, 0, 0.36]);
    const end = await worldPoint(page, [3, 0, 2.2]);
    await page.mouse.move(start.x, start.y);
    await page.mouse.down();
    await page.mouse.move(end.x, end.y, { steps: 12 });
    await page.mouse.up();
    await verifyOpening(page);
    console.log('PASS Opening outline initially projects onto the front wall');

    await page.mouse.down({ button: 'right' });
    await page.keyboard.down('w');
    await page.keyboard.down('d');
    await page.waitForTimeout(500);
    await page.keyboard.up('w');
    await page.keyboard.up('d');
    await page.mouse.up({ button: 'right' });
    await verifyOpening(page);
    console.log('PASS Opening outline follows 500 ms RMB W+D flight within 1 px');

    const bounds = await page.locator('#viewport').boundingBox();
    const centerX = bounds.x + bounds.width / 2, centerY = bounds.y + bounds.height / 2;
    await page.mouse.move(centerX, centerY);
    await page.keyboard.down('Shift');
    await page.mouse.down({ button: 'middle' });
    await page.mouse.move(centerX + 200, centerY, { steps: 10 });
    await page.mouse.up({ button: 'middle' });
    await page.keyboard.up('Shift');
    await verifyOpening(page);
    console.log('PASS Opening outline follows 200 px Shift+middle-mouse pan within 1 px');

    // D82: plain middle drag orbits around the view target, keeping the camera-to-target distance.
    const before = (await page.evaluate(() => window.__r3Read())).camera;
    await page.mouse.move(centerX, centerY);
    await page.mouse.down({ button: 'middle' });
    await page.mouse.move(centerX + 160, centerY - 60, { steps: 10 });
    await page.mouse.up({ button: 'middle' });
    const after = (await page.evaluate(() => window.__r3Read())).camera;
    const dist = c => Math.hypot(...c.position.map((v, i) => v - c.target[i]));
    if (Math.abs(dist(before) - dist(after)) > 1e-4) throw new Error('Middle drag changed orbit radius');
    if (before.target.some((v, i) => Math.abs(v - after.target[i]) > 1e-6)) throw new Error('Middle drag moved the target');
    if (Math.hypot(...before.position.map((v, i) => v - after.position[i])) < 0.1) throw new Error('Middle drag did not orbit');
    await verifyOpening(page);
    console.log('PASS Middle drag orbits around the target and the outline follows within 1 px');
    console.log('Overlay follow passed');
  } finally { await page.close(); await browser.close(); }
}

run().catch(error => { console.error(error); process.exitCode = 1; }).finally(() => server.kill());
