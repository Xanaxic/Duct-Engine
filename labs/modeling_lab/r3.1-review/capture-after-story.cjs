const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { chromium } = require(path.resolve(__dirname, '../r3/node_modules/playwright'));

const root = path.resolve(__dirname, '../r3');
const server = spawn(process.execPath, ['serve.cjs'], { cwd: root, stdio: 'ignore' });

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
  await page.mouse.click(box.x + box.width / 2, box.y + box.height / 2);
}

async function dragWorld(page, start, end) {
  const a = await worldPoint(page, start), b = await worldPoint(page, end);
  await page.mouse.move(a.x, a.y);
  await page.mouse.down();
  await page.mouse.move(b.x, b.y, { steps: 12 });
  await page.mouse.up();
}

(async () => {
  for (let attempt = 0; attempt < 50; attempt++) {
    try { if ((await fetch('http://localhost:4390')).ok) break; } catch {}
    await new Promise(resolve => setTimeout(resolve, 100));
  }
  const browser = await chromium.launch({ headless: true });
  const page = await browser.newPage({ viewport: { width: 1920, height: 1040 }, deviceScaleFactor: 1 });
  await page.goto('http://localhost:4390');
  await page.locator('#viewport').waitFor();

  await page.keyboard.press('b');
  await dragWorld(page, [0, 0, 0], [4, 6.4, 0]);
  await page.keyboard.type('3.2');
  await page.keyboard.press('Tab');
  await page.keyboard.type('4');
  await page.keyboard.press('Tab');
  await page.keyboard.type('6.4');
  await page.keyboard.press('Enter');

  await click(page, page.locator('[data-verb="hollow"]'));
  await page.keyboard.press('Enter');

  await click(page, page.locator('[data-verb="opening"]'));
  const start = await worldPoint(page, [2, 0, 0.36]);
  const end = await worldPoint(page, [3, 0, 2.2]);
  await page.mouse.move(start.x, start.y);
  await page.mouse.down();
  await page.mouse.move(end.x, end.y, { steps: 12 });
  await page.mouse.up();
  await page.keyboard.press('Enter');
  await click(page, page.locator('[data-param="width"]'));
  await page.keyboard.press('Control+A');
  await page.keyboard.type('1.12');
  await page.keyboard.press('Enter');
  await click(page, page.locator('[data-param="height"]'));
  await page.keyboard.press('Control+A');
  await page.keyboard.type('2.24');
  await page.keyboard.press('Enter');

  const concrete = await page.locator('[data-material="Concrete"]').boundingBox();
  const wall = await worldPoint(page, [0.5, 0, 2.7]);
  await page.mouse.move(concrete.x + concrete.width / 2, concrete.y + concrete.height / 2);
  await page.mouse.down();
  await page.mouse.move(wall.x, wall.y, { steps: 12 });
  await page.mouse.up();

  const state = await page.evaluate(() => window.__r3Read());
  console.log('level', state.level, 'activeVerb', state.activeVerb, 'historyPosition', state.historyPosition);
  await page.evaluate(() => document.activeElement && document.activeElement.blur());
  await page.screenshot({ path: path.join(__dirname, 'r3-after-story.png') });
  fs.writeFileSync(path.join(__dirname, 'r3-after-story-state.json'), JSON.stringify({
    level: state.level, activeVerb: state.activeVerb, historyPosition: state.historyPosition,
    objects: state.scene.objects.map(object => ({ name: object.name, faces: object.mesh.faces.length })),
    status: state.status,
  }, null, 2));
  await browser.close();
  server.kill();
})().catch(error => { console.error(error); server.kill(); process.exitCode = 1; });
