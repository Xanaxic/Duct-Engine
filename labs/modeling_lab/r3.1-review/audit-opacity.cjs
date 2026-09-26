const path = require('node:path');
const { pathToFileURL } = require('node:url');
const { spawn } = require('node:child_process');
const { chromium } = require(path.resolve(__dirname, '../r3/node_modules/playwright'));

const root = path.resolve(__dirname, '../r3');
const server = spawn(process.execPath, ['serve.cjs'], { cwd: root, stdio: 'ignore' });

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
  const nb = await r2.locator('#new-scene').boundingBox();
  await r2.mouse.click(nb.x + nb.width / 2, nb.y + nb.height / 2);
  await r3.goto('http://localhost:4390');
  await r3.locator('#viewport').waitFor();
  await r3.waitForTimeout(200);

  const read = (page, selector) => page.evaluate(query => {
    const element = document.querySelector(query);
    if (!element) return 'missing';
    const s = getComputedStyle(element);
    return JSON.stringify({ disabled: element.disabled ?? null, ariaDisabled: element.getAttribute('aria-disabled'),
      opacity: s.opacity, color: s.color, background: s.backgroundColor, border: s.borderColor });
  }, selector);

  for (const selector of ['#undo-btn', '#redo-btn', '[data-tool="cylinder"]', '[data-tool="hollow"]',
    '[data-tool="block"]', '#snap-size', '.asset-action', '#asset-add', '#asset-import']) {
    console.log(`\n${selector}`);
    console.log('  R2', await read(r2, selector));
    console.log('  R3', await read(r3, selector));
  }
  const chevron = (page, selector) => page.evaluate(query => {
    const svg = document.querySelector(query);
    if (!svg) return 'missing';
    const s = getComputedStyle(svg);
    return JSON.stringify({ cls: svg.getAttribute('class'), width: s.width, height: s.height });
  }, selector);
  console.log('\n#space-btn svg');
  console.log('  R2', await chevron(r2, '#space-btn svg'));
  console.log('  R3', await chevron(r3, '#space-btn svg'));
  await browser.close();
  server.kill();
})().catch(e => { console.error(e); server.kill(); process.exitCode = 1; });
