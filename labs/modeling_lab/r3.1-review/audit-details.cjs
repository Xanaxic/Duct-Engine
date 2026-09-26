const path = require('node:path');
const fs = require('node:fs');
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
  await r3.waitForTimeout(300);

  const dump = async (page, selector) => page.evaluate(query => {
    const element = document.querySelector(query);
    if (!element) return 'MISSING';
    const s = getComputedStyle(element);
    return JSON.stringify({
      tag: element.tagName, cls: element.className,
      rect: [Math.round(element.getBoundingClientRect().x), Math.round(element.getBoundingClientRect().y),
        Math.round(element.getBoundingClientRect().width), Math.round(element.getBoundingClientRect().height)],
      color: s.color, background: s.backgroundColor, border: s.border, fontSize: s.fontSize,
      opacity: s.opacity, html: element.outerHTML.slice(0, 260),
    });
  }, selector);

  for (const selector of ['.document-title', '#snap-size', '.snap-control', '.snap-control select', '#snap-btn', '#pivot-btn', '#space-btn']) {
    console.log(`\n=== ${selector}`);
    console.log('R2', await dump(r2, selector));
    console.log('R3', await dump(r3, selector));
  }

  const paneHeads = async (page, paneSelector) => page.evaluate(query => {
    const pane = document.querySelector(query);
    const head = pane.querySelector('.pane-head');
    const buttons = [...head.querySelectorAll('button')].map(button => ({
      label: button.getAttribute('aria-label'), html: button.outerHTML.slice(0, 200),
      color: getComputedStyle(button.querySelector('svg,.icon,span') || button).color,
    }));
    return JSON.stringify({ headHtml: head.outerHTML.slice(0, 300), buttons });
  }, paneSelector);
  console.log('\n=== hierarchy pane head');
  console.log('R2', await paneHeads(r2, '.inspector'));
  console.log('R3', await paneHeads(r3, '[data-region="right"]'));

  await browser.close();
  server.kill();
})().catch(e => { console.error(e); server.kill(); process.exitCode = 1; });
