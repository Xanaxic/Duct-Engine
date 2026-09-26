const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { pathToFileURL } = require('node:url');

const r3 = path.resolve(__dirname, '..', 'r3');
const { chromium } = require(path.join(r3, 'node_modules', 'playwright'));
const shots = path.join(__dirname, 'shots');
fs.mkdirSync(shots, { recursive: true });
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
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  const state = () => page.evaluate(() => window.__r3Read());
  const shot = step => page.screenshot({ path: path.join(shots, `${step}.png`) });
  const center = box => ({ x: box.x + box.width / 2, y: box.y + box.height / 2 });
  const click = async locator => { const p = center(await locator.boundingBox()); await page.mouse.click(p.x, p.y); };
  const view = () => page.locator('#viewport').boundingBox();
  const report = {};
  let project;

  try {
    await page.goto('http://localhost:4390');
    await page.locator('#viewport').waitFor();
    const v = await view();
    report.viewport = v;
    const camera = new THREE.PerspectiveCamera(48, v.width / v.height, 0.05, 1000);
    camera.up.set(0, 0, 1);
    camera.position.set(9, -9, 7);
    camera.lookAt(new THREE.Vector3(2, 3.2, 1.2));
    camera.updateMatrixWorld(true);
    project = point => {
      const p = new THREE.Vector3(point[0], point[1], point[2]).project(camera);
      return { x: v.x + (p.x + 1) * v.width / 2, y: v.y + (1 - p.y) * v.height / 2 };
    };
    await shot('00-initial');

    await page.keyboard.press('b');
    const start = project([0, 0, 0]), end = project([4, 6.4, 0]);
    await page.mouse.move(start.x, start.y);
    await page.mouse.down();
    await page.mouse.move(end.x, end.y, { steps: 12 });
    await shot('01a-block-preview');
    await page.mouse.up();
    await page.keyboard.type('3.2');
    await page.keyboard.press('Tab');
    await page.keyboard.type('4');
    await page.keyboard.press('Tab');
    await page.keyboard.type('6.4');
    await page.keyboard.press('Enter');
    await shot('01-block');
    let s = await state();
    report.block = { name: s.scene.objects[0]?.name, faces: s.scene.objects[0]?.mesh.faces.length,
      params: s.lastOperation?.params, history: s.historyPosition };

    await click(page.locator('[data-verb="hollow"]'));
    await shot('02a-hollow-preview');
    await page.keyboard.press('Enter');
    await page.keyboard.press('f');
    await shot('02-hollow');
    s = await state();
    report.hollow = { faces: s.scene.objects[0]?.mesh.faces.length, status: s.status };

    await click(page.locator('[data-verb="opening"]'));
    const pa = project([1.2, 0, 0.16]), pb = project([2.2, 0, 1.9]);
    await page.mouse.move(pa.x, pa.y);
    await page.mouse.down();
    await page.mouse.move(pb.x, pb.y, { steps: 10 });
    await page.mouse.up();
    const doorStatus = (await state()).status;
    report.openingDrag = { start: [1.2, 0, 0.16], end: [2.2, 0, 1.9], status: doorStatus };
    await shot('03a-opening-preview');
    await page.keyboard.press('Enter');
    await click(page.locator('[data-param="width"]'));
    await page.keyboard.press('Control+A');
    await page.keyboard.type('1.12');
    await page.keyboard.press('Tab');
    await click(page.locator('[data-param="height"]'));
    await page.keyboard.press('Control+A');
    await page.keyboard.type('2.24');
    await page.keyboard.press('Tab');
    await shot('03-opening');
    s = await state();
    report.opening = { doorStatus, status: s.status, faces: s.scene.objects[0]?.mesh.faces.length,
      params: s.lastOperation?.params, history: s.historyPosition,
      inspector: await page.locator('#inspector-content').innerText() };

    const concrete = center(await page.locator('[data-material="Concrete"]').boundingBox());
    const wall = project([3.5, 0, 1.5]);
    await page.mouse.move(concrete.x, concrete.y);
    await page.mouse.down();
    await page.mouse.move(wall.x, wall.y, { steps: 12 });
    await page.mouse.up();
    await shot('04-material');
    s = await state();
    report.material = { concreteFaces: s.scene.objects[0].mesh.faces.filter(f => f.material === 'Concrete').length,
      totalFaces: s.scene.objects[0].mesh.faces.length, history: s.historyPosition };

    for (let i = 0; i < 3; i++) await page.keyboard.press('Control+Z');
    await shot('05-undo3-solid');
    s = await state();
    report.undo3 = { faces: s.scene.objects[0]?.mesh.faces.length, objects: s.scene.objects.length,
      history: s.historyPosition };
    await page.keyboard.press('Control+Z');
    await shot('06-undo-empty');
    s = await state();
    report.undoEmpty = { objects: s.scene.objects.length, history: s.historyPosition };
    for (let i = 0; i < 4; i++) await page.keyboard.press('Control+Y');
    await shot('07-redo-all');
    s = await state();
    report.redoAll = { objects: s.scene.objects.length,
      concreteFaces: s.scene.objects[0]?.mesh.faces.filter(f => f.material === 'Concrete').length,
      history: s.historyPosition };

    report.errors = errors;
    report.requests = await page.evaluate(() => performance.getEntriesByType('resource').map(e => e.name));

    const clipToolbox = async name => {
      const box = await page.locator('.toolbox').boundingBox();
      await page.screenshot({ path: path.join(shots, `${name}.png`), clip: box });
    };
    await clipToolbox('10-object-toolbox');
    await page.keyboard.press('Tab');
    await clipToolbox('11-modeling-toolbox');
    await page.keyboard.press('Tab');

    const disabled = page.locator('.tool:disabled').first();
    report.disabledTooltip = await disabled.getAttribute('title');
    await disabled.hover();
    await shot('12-hover-disabled');

    await page.click('#tris-toggle');
    await shot('13-tris-on');
    report.tris = (await state()).tris;

    const cjk = await page.evaluate(() => {
      const text = document.body.innerText + ' ' +
        [...document.querySelectorAll('*')].map(el => `${el.title || ''} ${el.placeholder || ''} ${el.alt || ''}`).join(' ');
      return text.match(/[\u4e00-\u9fff]/g) || [];
    });
    report.cjk = cjk;

    console.log(JSON.stringify(report, null, 2));
    console.log('WALKTHROUGH DONE');
  } finally {
    await browser.close();
  }
}

run().catch(error => { console.error(error); process.exitCode = 1; }).finally(() => server.kill());
