const path = require('node:path');
const fs = require('node:fs');
const { pathToFileURL } = require('node:url');
const { spawn } = require('node:child_process');
const { chromium } = require(path.resolve(__dirname, '../r3/node_modules/playwright'));
const { decode, encode } = require(path.resolve(__dirname, '../r3/tests/png.cjs'));

const root = path.resolve(__dirname, '../r3');
const server = spawn(process.execPath, ['serve.cjs'], { cwd: root, stdio: 'ignore' });

async function waitForServer() {
  for (let i = 0; i < 50; i++) {
    try { if ((await fetch('http://localhost:4390')).ok) return; } catch {}
    await new Promise(r => setTimeout(r, 100));
  }
  throw new Error('server did not start');
}

function compare(a, b) {
  const width = Math.min(a.width, b.width), height = Math.min(a.height, b.height);
  let count = 0;
  for (let y = 0; y < height; y++) for (let x = 0; x < width; x++) {
    const ai = (y * a.width + x) * 4, bi = (y * b.width + x) * 4;
    if ([0, 1, 2, 3].some(c => Math.abs(a.data[ai + c] - b.data[bi + c]) > 16)) count++;
  }
  return { ratio: count / (width * height), width, height };
}

(async () => {
  await waitForServer();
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

  const tools = ['block', 'cylinder', 'wedge', 'stairs', 'arch', 'hollow', 'clip', 'opening'];
  console.log('Tool | R2 box | R3 box | pixel diff | R2 border | R3 border | R2 bg | R3 bg | R2 label | R3 label');
  for (const tool of tools) {
    const a = r2.locator(`[data-tool="${tool}"]`), b = r3.locator(`[data-tool="${tool}"]`);
    const ab = await a.boundingBox(), bb = await b.boundingBox();
    if (!ab || !bb) { console.log(`${tool}: missing`); continue; }
    const shotA = decode(await a.screenshot()), shotB = decode(await b.screenshot());
    const { ratio } = compare(shotA, shotB);
    const styles = await Promise.all([a, b].map(async locator => locator.evaluate(element => {
      const s = getComputedStyle(element);
      const label = getComputedStyle(element.querySelector('.tool-name'));
      const icon = getComputedStyle(element.querySelector('.icon'));
      return [s.borderColor, s.backgroundColor, label.color, label.fontSize, label.fontWeight,
        icon.width + 'x' + icon.height, icon.strokeWidth].join(' / ');
    })));
    console.log(`${tool} | ${ab.width}x${ab.height}@${Math.round(ab.x)},${Math.round(ab.y)} | ${bb.width}x${bb.height}@${Math.round(bb.x)},${Math.round(bb.y)} | ${(ratio * 100).toFixed(1)}%`);
    console.log(`   R2 ${styles[0]}`);
    console.log(`   R3 ${styles[1]}`);
    if (ratio > 0.01) {
      const stacked = Buffer.alloc(0);
      fs.writeFileSync(path.join(__dirname, `tool-${tool}-r2.png`), encode(shotA));
      fs.writeFileSync(path.join(__dirname, `tool-${tool}-r3.png`), encode(shotB));
    }
  }
  await browser.close();
  server.kill();
})().catch(e => { console.error(e); server.kill(); process.exitCode = 1; });
