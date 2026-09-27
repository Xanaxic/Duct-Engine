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
      visible(element) && [...element.childNodes].some(node =>
        node.nodeType === Node.TEXT_NODE && node.textContent.trim()));
    const textStyle = getComputedStyle(firstText || rootElement);
    const icons = [...rootElement.querySelectorAll('svg.icon use')]
      .map(use => use.getAttribute('href')).sort();
    return { rect: [rect.x, rect.y, rect.width, rect.height],
      background: getComputedStyle(rootElement).backgroundColor,
      fontSize: textStyle.fontSize, color: textStyle.color,
      icons: [...new Set(icons)] };
  }, selector);
}

async function elements(page, selector) {
  return page.evaluate(query => {
    const rootElement = document.querySelector(query);
    const classes = ['.tool', '.context-btn', '.menu-button', '.workspace-tab', '.rail-btn',
      '.hierarchy-row', '.section-title', '.axis-field'];
    const nodes = [...rootElement.querySelectorAll('[id], ' + classes.join(', '))];
    const classCounts = Object.fromEntries(classes.map(item => [item, 0]));
    return nodes.map(element => {
      let key = element.id ? `#${element.id}` : '';
      if (!key) {
        const kind = classes.find(item => element.matches(item));
        key = `${kind}:${classCounts[kind]++}`;
      }
      const rect = element.getBoundingClientRect();
      const style = getComputedStyle(element);
      return { key, tool: element.dataset.tool || '',
        rect: [rect.x, rect.y, rect.width, rect.height],
        color: style.color, background: style.backgroundColor,
        fontSize: style.fontSize, opacity: style.opacity };
    });
  }, selector);
}

function compareElements(name, original, current, selected = false) {
  const failures = [];
  const opacityWhitelist = new Set([
    'data-tool:cylinder', 'data-tool:wedge', 'data-tool:stairs', 'data-tool:arch',
    '#asset-add', '#asset-import', '#asset-filter',
  ]);
  const currentByKey = new Map(current.map(element => [element.key, element]));
  for (const before of original) {
    const after = currentByKey.get(before.key);
    if (!after) {
      if (!selected) failures.push(`${name} ${before.key}: missing element`);
      continue;
    }
    if (!selected) for (let index = 0; index < 4; index++) {
      if (name === 'statusbar' && before.key === '#status-hints' && index === 2) continue;
      const delta = Math.abs(before.rect[index] - after.rect[index]);
      if (delta > 2) failures.push(`${name} ${before.key} rect[${index}]: ${delta.toFixed(2)} px`);
    }
    for (const property of ['color', 'background', 'fontSize', 'opacity']) {
      if (before[property] !== after[property]) {
        const identity = after.tool ? `data-tool:${after.tool}` : after.key;
        if (property === 'opacity' && opacityWhitelist.has(identity)) continue;
        failures.push(`${name} ${before.key} ${property}: ${before[property]} -> ${after[property]}`);
      }
    }
  }
  return failures;
}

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
  assert.ok(box, 'Control must be visible');
  await page.mouse.click(box.x + box.width / 2, box.y + box.height / 2);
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
  const r2 = await browser.newPage(options), r2Clean = await browser.newPage(options);
  const r3 = await browser.newPage(options);
  try {
    const reference = path.resolve(root, '../prototype/duct_modeling_r2.html');
    await r2Clean.goto(pathToFileURL(reference).href);
    await r2Clean.locator('#viewport').waitFor();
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
    const r2CleanShot = decode(await r2Clean.screenshot());
    const r3Shot = decode(await r3.screenshot());
    const rows = [];
    const failures = [];
    for (const [name, r2Selector] of regions) {
      const sourcePage = ['titlebar', 'projectbar'].includes(name) ? r2Clean : r2;
      const sourceShot = sourcePage === r2Clean ? r2CleanShot : r2Shot;
      const original = await measure(sourcePage, r2Selector);
      const current = await measure(r3, `[data-region="${name}"]`);
      const deltas = original.rect.map((value, index) => Math.abs(value - current.rect[index]));
      const geometryPass = deltas.every(value => value <= 4);
      const stylePass = original.background === current.background &&
        original.fontSize === current.fontSize && original.color === current.color;
      const originalIcons = original.icons.filter(icon => icon?.startsWith('#i-'));
      const currentIcons = current.icons.filter(icon => icon?.startsWith('#i-'));
      const missing = originalIcons.filter(icon => !currentIcons.includes(icon));
      const extra = currentIcons.filter(icon => !originalIcons.includes(icon));
      const acceptedMissing = name === 'dock' ? ['#i-delete'] : [];
      const iconPass = missing.every(icon => acceptedMissing.includes(icon)) && extra.length === 0;
      let pixelPass = true, ratio = 0;
      if (name !== 'viewport') {
        const a = crop(sourceShot, original.rect), b = crop(r3Shot, current.rect);
        const compared = comparePixels(a, b);
        ratio = compared.ratio;
        savePng(`${name}-r2.png`, a);
        savePng(`${name}-r3.png`, b);
        savePng(`${name}-diff.png`, compared.diff);
        pixelPass = ratio <= 0.03;
        if (name === 'statusbar') {
          const left = comparePixels(crop(a, [0, 0, 95, a.height]), crop(b, [0, 0, 95, b.height]));
          const rightX = 800;
          const right = comparePixels(crop(a, [rightX, 0, a.width - rightX, a.height]),
            crop(b, [rightX, 0, b.width - rightX, b.height]));
          const hint = await r3.evaluate(() => document.querySelector('#status-hints').textContent);
          const expected = 'Ready · Q select · W move · E rotate · R scale · B H O verbs · / focus · F frame';
          pixelPass = left.ratio <= 0.03 && right.ratio <= 0.03 && hint === expected;
          ratio = Math.max(left.ratio, right.ratio);
        }
      }
      const pass = geometryPass && stylePass && iconPass && pixelPass;
      rows.push({ name, r2: original.rect.map(Math.round).join(','), r3: current.rect.map(Math.round).join(','),
        delta: deltas.map(value => value.toFixed(1)).join(','), pixel: `${(ratio * 100).toFixed(2)}%`,
        icons: `-${missing.join(',') || 'none'} +${extra.join(',') || 'none'}`, result: pass ? 'PASS' : 'FAIL' });
      if (!pass) failures.push(`${name}: rect=${geometryPass}, style=${stylePass}, icons=${iconPass}, pixels=${pixelPass}`);
      const internal = compareElements(name, await elements(sourcePage, r2Selector),
        await elements(r3, `[data-region="${name}"]`));
      failures.push(...internal);
    }
    const r2Selection = r2Clean.locator('.hierarchy-row').filter({ hasText: 'Wall_Module_A' });
    const r2SelectionBox = await r2Selection.boundingBox();
    await r2Clean.mouse.click(r2SelectionBox.x + r2SelectionBox.width / 2,
      r2SelectionBox.y + r2SelectionBox.height / 2);
    await r2Clean.mouse.move(800, 400);
    await r3.keyboard.press('b');
    const start = await worldPoint(r3, [0, 0, 0]);
    const end = await worldPoint(r3, [4, 6.4, 0]);
    await r3.mouse.move(start.x, start.y);
    await r3.mouse.down();
    await r3.mouse.move(end.x, end.y, { steps: 12 });
    await r3.mouse.up();
    await r3.keyboard.type('3.2');
    await r3.keyboard.press('Tab');
    await r3.keyboard.type('4');
    await r3.keyboard.press('Tab');
    await r3.keyboard.type('6.4');
    await r3.keyboard.press('Enter');
    await click(r3, r3.locator('[data-verb="hollow"]'));
    await r3.keyboard.press('Enter');
    await click(r3, r3.locator('[data-verb="opening"]'));
    const doorStart = await worldPoint(r3, [2, 0, 0.36]);
    const doorEnd = await worldPoint(r3, [3, 0, 2.2]);
    await r3.mouse.move(doorStart.x, doorStart.y);
    await r3.mouse.down();
    await r3.mouse.move(doorEnd.x, doorEnd.y, { steps: 12 });
    await r3.mouse.up();
    await r3.keyboard.press('Enter');
    const concrete = await r3.locator('[data-material="Concrete"]').boundingBox();
    const wall = await worldPoint(r3, [0.5, 0, 2.7]);
    await r3.mouse.move(concrete.x + concrete.width / 2, concrete.y + concrete.height / 2);
    await r3.mouse.down();
    await r3.mouse.move(wall.x, wall.y, { steps: 12 });
    await r3.mouse.up();
    await click(r3, r3.locator('.hierarchy-row').filter({ hasText: 'Block_01' }));
    const selectedOriginal = await elements(r2Clean, '.inspector');
    const selectedCurrent = await elements(r3, '[data-region="right"]');
    const selectedKeys = new Set(selectedCurrent.map(element => element.key));
    for (const key of ['.hierarchy-row:0', '.section-title:0', '.axis-field:0']) {
      assert.ok(selectedOriginal.some(element => element.key === key) && selectedKeys.has(key),
        `Selected right comparison lacks ${key}`);
    }
    const selectedFailures = compareElements('right selected', selectedOriginal, selectedCurrent, true);
    failures.push(...selectedFailures);
    if (!selectedFailures.length) console.log('Selected right styles passed');
    for (const failure of failures) console.log('DIFF', failure);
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
