const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { pathToFileURL } = require('node:url');

const r3 = path.resolve(__dirname, '..', 'r3');
const { chromium } = require(path.join(r3, 'node_modules', 'playwright'));
const server = spawn(process.execPath, ['serve.cjs'], { cwd: r3, stdio: 'ignore' });

async function waitForServer() {
  for (let attempt = 0; attempt < 50; attempt++) {
    try { if ((await fetch('http://localhost:4390')).ok) return; } catch {}
    await new Promise(resolve => setTimeout(resolve, 100));
  }
  throw new Error('Server did not start');
}

async function run() {
  const THREE = await import(pathToFileURL(path.join(r3, 'node_modules', 'three', 'build', 'three.module.js')).href);
  await waitForServer();
  const browser = await chromium.launch({ headless: true });
  const page = await browser.newPage({ viewport: { width: 1920, height: 1040 }, deviceScaleFactor: 1 });
  const state = () => page.evaluate(() => window.__r3Read());
  const click = async locator => { const b = await locator.boundingBox(); await page.mouse.click(b.x + b.width / 2, b.y + b.height / 2); };
  let project;
  try {
    await page.goto('http://localhost:4390');
    await page.locator('#viewport').waitFor();
    const v = await page.locator('#viewport').boundingBox();
    const camera = new THREE.PerspectiveCamera(48, v.width / v.height, 0.05, 1000);
    camera.up.set(0, 0, 1); camera.position.set(9, -9, 7);
    camera.lookAt(new THREE.Vector3(2, 3.2, 1.2)); camera.updateMatrixWorld(true);
    project = p => { const q = new THREE.Vector3(p[0], p[1], p[2]).project(camera);
      return { x: v.x + (q.x + 1) * v.width / 2, y: v.y + (1 - q.y) * v.height / 2 }; };

    await page.keyboard.press('b');
    let a = project([0, 0, 0]), b = project([4, 6.4, 0]);
    await page.mouse.move(a.x, a.y); await page.mouse.down();
    await page.mouse.move(b.x, b.y, { steps: 12 }); await page.mouse.up();
    await page.keyboard.type('3.2'); await page.keyboard.press('Tab');
    await page.keyboard.type('4'); await page.keyboard.press('Tab');
    await page.keyboard.type('6.4'); await page.keyboard.press('Enter');

    await click(page.locator('[data-verb="hollow"]'));
    await page.keyboard.press('Enter');

    const variants = [[1.2, 0, 0.08], [1.2, 0, 0.16], [1.2, 0, 0.4], [1.5, 0, 0.5], [2.0, 0, 1.0], [1.0, 0, 0.5]];
    for (const [x, y, z] of variants) {
      await click(page.locator('[data-verb="opening"]'));
      const st0 = (await state()).status;
      const p = project([x, y, z]), q = project([x + 1, y, z + 1.5]);
      await page.mouse.move(p.x, p.y);
      await page.mouse.down();
      const afterDown = (await state()).status;
      await page.mouse.move(q.x, q.y, { steps: 8 });
      await page.mouse.up();
      const afterUp = (await state()).status;
      console.log(JSON.stringify({ start: [x, y, z], screen: [Math.round(p.x), Math.round(p.y)], st0, afterDown, afterUp }));
      await page.keyboard.press('Escape');
      await page.keyboard.press('Escape');
    }
  } finally {
    await browser.close();
  }
}

run().catch(e => { console.error(e); process.exitCode = 1; }).finally(() => server.kill());
