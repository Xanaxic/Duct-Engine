const path = require('node:path');
const { pathToFileURL } = require('node:url');
const { spawn } = require('node:child_process');
const { chromium } = require(path.resolve(__dirname, '../r3/node_modules/playwright'));

const root = path.resolve(__dirname, '../r3');
const server = spawn(process.execPath, ['serve.cjs'], { cwd: root, stdio: 'ignore' });

function transform(matrix, point) {
  return [0, 1, 2, 3].map(row =>
    matrix[row] * point[0] + matrix[row + 4] * point[1] +
    matrix[row + 8] * point[2] + matrix[row + 12] * point[3]);
}

(async () => {
  for (let i = 0; i < 50; i++) {
    try { if ((await fetch('http://localhost:4390')).ok) break; } catch {}
    await new Promise(r => setTimeout(r, 100));
  }
  const browser = await chromium.launch({ headless: true });
  const options = { viewport: { width: 1920, height: 1040 }, deviceScaleFactor: 1 };
  const r2 = await browser.newPage(options), r3 = await browser.newPage(options);
  await r2.goto(pathToFileURL(path.resolve(root, '../prototype/duct_modeling_r2.html')).href);
  await r2.locator('#new-scene').waitFor();
  await r2.waitForTimeout(300);
  await r3.goto('http://localhost:4390');
  await r3.locator('#viewport').waitFor();

  const camera = await r3.evaluate(() => window.__r3Read().camera);
  const bounds = await r3.locator('#viewport').boundingBox();
  const world = position => {
    const view = transform(camera.view, [...position, 1]);
    const clip = transform(camera.projection, view);
    return { x: bounds.x + (clip[0] / clip[3] + 1) * camera.canvas.width / 2,
      y: bounds.y + (1 - clip[1] / clip[3]) * camera.canvas.height / 2 };
  };
  const a = world([0, 0, 0]), b = world([4, 6.4, 0]);
  await r3.keyboard.press('b');
  await r3.mouse.move(a.x, a.y);
  await r3.mouse.down();
  await r3.mouse.move(b.x, b.y, { steps: 12 });
  await r3.mouse.up();
  await r3.keyboard.press('Enter');
  await r3.waitForTimeout(200);
  await r3.keyboard.press('Escape');
  await r3.waitForTimeout(200);

  const selectors = ['.section-title', '.axis-field', '.axis-field input', '.material-card', '.mat-name',
    '.mat-sub', '.hierarchy-row', '.hierarchy-row.selected', '.ins-section', '.properties-pane',
    '.right-scroll', '.ins-field-label', '.unit-label', '.object-meta', '.hierarchy-subtabs button',
    '.hierarchy-subtabs button.active'];
  const styles = page => page.evaluate(list => list.map(selector => {
    const element = document.querySelector(selector);
    if (!element) return `${selector}: MISSING`;
    const s = getComputedStyle(element);
    return `${selector}: color=${s.color} bg=${s.backgroundColor} minHeight=${s.minHeight} borderTopColor=${s.borderTopColor} borderColor=${s.borderColor}`;
  }), selectors);
  console.log('R2 (demo scene, Wall_Module_A selected)');
  for (const line of await styles(r2)) console.log('  ', line);
  console.log('\nR3 (block created + selected)');
  for (const line of await styles(r3)) console.log('  ', line);
  await browser.close();
  server.kill();
})().catch(e => { console.error(e); server.kill(); process.exitCode = 1; });
