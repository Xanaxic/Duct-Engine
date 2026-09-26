const path = require('node:path');
const { pathToFileURL } = require('node:url');
const { spawn } = require('node:child_process');
const { chromium } = require(path.resolve(__dirname, '../r3/node_modules/playwright'));

const root = path.resolve(__dirname, '..');
const regions = [
  ['titlebar', '.titlebar'], ['projectbar', '.projectbar'], ['modebar', '.modebar'],
  ['rail', '.rail'], ['toolbox', '#toolbox'], ['viewport', '.center'],
  ['right', '.inspector'], ['dock', '.worktray'], ['statusbar', '.statusbar'],
];

const server = spawn(process.execPath, [path.join(root, 'r3/serve.cjs')], { cwd: path.join(root, 'r3'), stdio: 'ignore' });

async function waitForServer() {
  for (let i = 0; i < 50; i++) {
    try { if ((await fetch('http://localhost:4390')).ok) return; } catch {}
    await new Promise(r => setTimeout(r, 100));
  }
  throw new Error('server did not start');
}

async function collect(page, selector) {
  return page.evaluate(query => {
    const rootElement = document.querySelector(query);
    const visible = el => {
      const s = getComputedStyle(el);
      if (s.display === 'none' || s.visibility === 'hidden' || s.opacity === '0') return false;
      const r = el.getBoundingClientRect();
      return r.width > 0 && r.height > 0;
    };
    const all = [...rootElement.querySelectorAll('svg.icon use')];
    const name = use => (use.getAttribute('href') || '').replace(/^#i-/, '');
    return {
      all: [...new Set(all.map(name))].sort(),
      visible: [...new Set(all.filter(u => visible(u.closest('svg.icon'))).map(name))].sort(),
      bareIconSvg: [...rootElement.querySelectorAll('svg.icon')]
        .filter(svg => !svg.querySelector('use[href^="#i-"]')).length,
      unicodeText: [...rootElement.innerText].filter(c => '↖✥↻◇⬡✂▢◯▣◈✕⛶⤢'.includes(c)),
    };
  }, selector);
}

(async () => {
  await waitForServer();
  const browser = await chromium.launch({ headless: true });
  const options = { viewport: { width: 1920, height: 1040 }, deviceScaleFactor: 1 };
  const r2 = await browser.newPage(options), r3 = await browser.newPage(options);
  await r2.goto(pathToFileURL(path.resolve(root, 'prototype/duct_modeling_r2.html')).href);
  await r2.locator('#new-scene').waitFor();
  const b = await r2.locator('#new-scene').boundingBox();
  await r2.mouse.click(b.x + b.width / 2, b.y + b.height / 2);
  const mat = r2.locator('.source-row[data-folder="Content/Materials"]');
  const mb = await mat.boundingBox();
  await r2.mouse.click(mb.x + mb.width / 2, mb.y + mb.height / 2);
  await r3.goto('http://localhost:4390');
  await r3.locator('#viewport').waitFor();

  console.log('region | r2 all-count | r3 all-count | r2 visible-count | r3 visible-count');
  for (const [name, selector] of regions) {
    const a = await collect(r2, selector), c = await collect(r3, `[data-region="${name}"]`);
    const missingAll = a.all.filter(x => !c.all.includes(x));
    const extraAll = c.all.filter(x => !a.all.includes(x));
    const missingVisible = a.visible.filter(x => !c.visible.includes(x));
    const extraVisible = c.visible.filter(x => !a.visible.includes(x));
    console.log(`\n[${name}]`);
    console.log(`  all:  r2=${a.all.length} r3=${c.all.length} | missing=${JSON.stringify(missingAll)} extra=${JSON.stringify(extraAll)}`);
    console.log(`  R2 names: ${a.all.join(',')}`);
    console.log(`  R3 names: ${c.all.join(',')}`);
    console.log(`  vis:  r2=${a.visible.length} r3=${c.visible.length} | missing=${JSON.stringify(missingVisible)} extra=${JSON.stringify(extraVisible)}`);
    if (a.bareIconSvg || c.bareIconSvg) console.log(`  bare svg.icon (no use): r2=${a.bareIconSvg} r3=${c.bareIconSvg}`);
    if (a.unicodeText.length || c.unicodeText.length) console.log(`  unicode text r2=${JSON.stringify(a.unicodeText)} r3=${JSON.stringify(c.unicodeText)}`);
  }
  const bodyUnicode = await r3.evaluate(() => ({
    innerText: [...document.body.innerText].filter(c => !/[\x20-\x7e\n\r\t]/.test(c)),
    textContent: [...document.body.textContent].filter(c => !/[\x20-\x7e\n\r\t]/.test(c)),
  }));
  console.log('\nR3 body non-ASCII (innerText):', JSON.stringify(bodyUnicode.innerText));
  console.log('R3 body non-ASCII (textContent):', JSON.stringify(bodyUnicode.textContent));
  await browser.close();
  server.kill();
})().catch(e => { console.error(e); server.kill(); process.exitCode = 1; });
