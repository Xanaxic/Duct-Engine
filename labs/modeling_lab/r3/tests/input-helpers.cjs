const { spawn } = require('node:child_process');
const { chromium } = require('playwright');

const state = page => page.evaluate(() => window.__r3Read());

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
  if (!box) throw new Error('Control is not visible');
  await page.mouse.click(box.x + box.width / 2, box.y + box.height / 2);
}

async function createBlock(page, start, end, height) {
  await page.keyboard.press('b');
  const a = await worldPoint(page, [...start, 0]);
  const b = await worldPoint(page, [...end, 0]);
  await page.mouse.move(a.x, a.y);
  await page.mouse.down();
  await page.mouse.move(b.x, b.y, { steps: 12 });
  await page.mouse.up();
  await page.keyboard.type(String(height));
  await page.keyboard.press('Tab');
  await page.keyboard.type(String(end[0] - start[0]));
  await page.keyboard.press('Tab');
  await page.keyboard.type(String(end[1] - start[1]));
  await page.keyboard.press('Enter');
}

async function start(url = 'http://localhost:4390') {
  const server = spawn(process.execPath, ['serve.cjs'], { cwd: process.cwd(), stdio: 'ignore' });
  for (let attempt = 0; attempt < 50; attempt++) {
    try { if ((await fetch('http://localhost:4390')).ok) break; } catch {}
    await new Promise(resolve => setTimeout(resolve, 100));
  }
  const browser = await chromium.launch({ headless: true });
  const page = await browser.newPage({ viewport: { width: 1920, height: 1040 }, deviceScaleFactor: 1 });
  await page.goto(url);
  await page.locator('#viewport').waitFor();
  return { server, browser, page, close: async () => { await browser.close(); server.kill(); } };
}

module.exports = { state, worldPoint, click, createBlock, start };
