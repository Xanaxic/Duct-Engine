const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { pathToFileURL } = require('node:url');
const { spawn } = require('node:child_process');
const { chromium } = require('playwright');
const { decode, encode } = require('./png.cjs');

const root = path.resolve(__dirname, '..');
const output = path.join(root, 'test-output', 'parity');
fs.mkdirSync(output, { recursive: true });
const server = spawn(process.execPath, ['serve.cjs'], { cwd: root, stdio: 'ignore' });
const regions = [
  ['titlebar', '.titlebar'], ['projectbar', '.projectbar'], ['modebar', '.modebar'],
  ['rail', '.rail'], ['toolbox', '#toolbox'], ['viewport', '.center'],
  ['right', '.inspector'], ['dock', '.worktray'], ['statusbar', '.statusbar'],
];

async function waitForServer() {
  for (let attempt = 0; attempt < 50; attempt++) {
    try { if ((await fetch('http://localhost:4390')).ok) return; } catch {}
    await new Promise(resolve => setTimeout(resolve, 100));
  }
  throw new Error('Server did not start');
}

async function measure(page, selector) {
  return page.evaluate(query => {
    const rootElement = document.querySelector(query);
    const rect = rootElement.getBoundingClientRect();
    const visible = element => {
      const style = getComputedStyle(element);
      return style.display !== 'none' && style.visibility !== 'hidden' && element.getBoundingClientRect().width > 0;
    };
    const firstText = [rootElement, ...rootElement.querySelectorAll('*')].find(element =>
      !element.closest('.dock-grip') &&
      visible(element) && [...element.childNodes].some(node =>
        node.nodeType === Node.TEXT_NODE && node.textContent.trim()));
    const textStyle = getComputedStyle(firstText || rootElement);
    const icons = [...rootElement.querySelectorAll('svg.icon use')]
      .filter(use => visible(use.closest('svg.icon')))
      .map(use => use.getAttribute('href')).sort();
    return { rect: [rect.x, rect.y, rect.width, rect.height],
      background: getComputedStyle(rootElement).backgroundColor,
      fontSize: textStyle.fontSize, color: textStyle.color,
      icons: [...new Set(icons)] };
  }, selector);
}

function crop(source, rect) {
  const [rawX, rawY, rawWidth, rawHeight] = rect;
  const x = Math.round(rawX), y = Math.round(rawY);
  const width = Math.round(rawWidth), height = Math.round(rawHeight);
  const result = { width, height, data: Buffer.alloc(width * height * 4) };
  for (let row = 0; row < height; row++) {
    const start = ((row + y) * source.width + x) * 4;
    source.data.copy(result.data, row * width * 4, start, start + width * 4);
  }
  return result;
}

function comparePixels(a, b) {
  const width = Math.min(a.width, b.width), height = Math.min(a.height, b.height);
  const diff = { width, height, data: Buffer.alloc(width * height * 4) };
  let count = 0;
  for (let y = 0; y < height; y++) for (let x = 0; x < width; x++) {
    const ai = (y * a.width + x) * 4, bi = (y * b.width + x) * 4;
    const changed = [0, 1, 2, 3].some(channel => Math.abs(a.data[ai + channel] - b.data[bi + channel]) > 16);
    if (changed) count++;
    const index = (y * width + x) * 4;
    for (let channel = 0; channel < 3; channel++) diff.data[index + channel] = changed ? 255 : 0;
    diff.data[index + 3] = 255;
  }
  return { ratio: count / (width * height), diff };
}

function savePng(name, png) {
  fs.writeFileSync(path.join(output, name), encode(png));
}

async function run() {
  await waitForServer();
  const browser = await chromium.launch({ headless: true });
  const options = { viewport: { width: 1920, height: 1040 }, deviceScaleFactor: 1 };
  const r2 = await browser.newPage(options), r3 = await browser.newPage(options);
  try {
    const reference = path.resolve(root, '../prototype/duct_modeling_r2.html');
    await r2.goto(pathToFileURL(reference).href);
    await r2.locator('#new-scene').waitFor();
    const button = await r2.locator('#new-scene').boundingBox();
    await r2.mouse.click(button.x + button.width / 2, button.y + button.height / 2);
    const materialsSource = r2.locator('.source-row[data-folder="Content/Materials"]');
    const materialsBox = await materialsSource.boundingBox();
    await r2.mouse.click(materialsBox.x + materialsBox.width / 2, materialsBox.y + materialsBox.height / 2);
    await r3.goto('http://localhost:4390');
    await r3.locator('#viewport').waitFor();
    const r2Shot = decode(await r2.screenshot());
    const r3Shot = decode(await r3.screenshot());
    const rows = [];
    const failures = [];
    for (const [name, r2Selector] of regions) {
      const original = await measure(r2, r2Selector);
      const current = await measure(r3, `[data-region="${name}"]`);
      const deltas = original.rect.map((value, index) => Math.abs(value - current.rect[index]));
      const geometryPass = deltas.every(value => value <= 4);
      const stylePass = original.background === current.background &&
        original.fontSize === current.fontSize && original.color === current.color;
      const originalIcons = original.icons.filter(icon => icon?.startsWith('#i-'));
      const currentIcons = current.icons.filter(icon => icon?.startsWith('#i-'));
      const missing = originalIcons.filter(icon => !currentIcons.includes(icon));
      const extra = currentIcons.filter(icon => !originalIcons.includes(icon));
      // The locked R3.1 toolbox and Materials-only source tree intentionally differ from R2.
      const acceptedMissing = name === 'toolbox' ? ['#i-bevel'] : name === 'dock' ? ['#i-delete'] : [];
      const iconPass = missing.every(icon => acceptedMissing.includes(icon)) && extra.length === 0;
      let pixelPass = true, ratio = 0;
      if (name !== 'viewport') {
        const a = crop(r2Shot, original.rect), b = crop(r3Shot, current.rect);
        const compared = comparePixels(a, b);
        ratio = compared.ratio;
        savePng(`${name}-r2.png`, a);
        savePng(`${name}-r3.png`, b);
        savePng(`${name}-diff.png`, compared.diff);
        pixelPass = ratio <= 0.03;
      }
      const pass = geometryPass && stylePass && iconPass && pixelPass;
      rows.push({ name, r2: original.rect.map(Math.round).join(','), r3: current.rect.map(Math.round).join(','),
        delta: deltas.map(value => value.toFixed(1)).join(','), pixel: `${(ratio * 100).toFixed(2)}%`,
        icons: `-${missing.join(',') || 'none'} +${extra.join(',') || 'none'}`, result: pass ? 'PASS' : 'FAIL' });
      if (!pass) failures.push(`${name}: rect=${geometryPass}, style=${stylePass}, icons=${iconPass}, pixels=${pixelPass}`);
    }
    console.log('Region | R2 rect | R3 rect | Delta | Pixel diff | Icon delta | Result');
    for (const row of rows) console.log(Object.values(row).join(' | '));
    const invalidIcons = await r3.evaluate(() => [...document.querySelectorAll('svg.icon')]
      .filter(svg => !svg.querySelector('use[href^="#i-"]')).length);
    const unicodeIcons = await r3.evaluate(() => /[↖✥↻◇⬡✂▢◯]/.test(document.body.innerText));
    assert.equal(invalidIcons, 0, 'R3 icon without R2 symbol');
    assert.equal(unicodeIcons, false, 'R3 Unicode pictogram');
    assert.deepEqual(failures, []);
    console.log('Shell parity passed');
  } finally {
    await browser.close();
  }
}

run().catch(error => { console.error(error); process.exitCode = 1; }).finally(() => server.kill());
