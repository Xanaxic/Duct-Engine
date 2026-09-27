const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { chromium } = require('playwright');
const { decode, encode } = require('./png.cjs');

const root = path.resolve(__dirname, '..');
const output = path.join(root, 'test-output', 'viewport');
fs.mkdirSync(output, { recursive: true });
const server = spawn(process.execPath, ['serve.cjs'], { cwd: root, stdio: 'ignore' });

async function waitForServer() {
  for (let attempt = 0; attempt < 50; attempt++) {
    try { if ((await fetch('http://localhost:4390')).ok) return; } catch {}
    await new Promise(resolve => setTimeout(resolve, 100));
  }
  throw new Error('Server did not start');
}

function pixel(image, x, y) {
  const index = (Math.round(y) * image.width + Math.round(x)) * 4;
  return [image.data[index], image.data[index + 1], image.data[index + 2]];
}

function brightness(image, x, y) {
  const [red, green, blue] = pixel(image, x, y);
  return (red + green + blue) / 3;
}

function median(values) {
  const sorted = values.slice().sort((left, right) => left - right);
  return sorted[Math.floor(sorted.length / 2)];
}

function transform(matrix, point) {
  return [0, 1, 2, 3].map(row =>
    matrix[row] * point[0] + matrix[row + 4] * point[1] +
    matrix[row + 8] * point[2] + matrix[row + 12] * point[3]);
}

function cameraEye(view) {
  const translation = view.slice(12, 15);
  return [0, 1, 2].map(axis =>
    -(view[axis * 4] * translation[0] + view[axis * 4 + 1] * translation[1] +
      view[axis * 4 + 2] * translation[2]));
}

function distance(first, second) {
  return Math.hypot(...first.map((value, index) => value - second[index]));
}

async function worldPoint(page, position) {
  const camera = await page.evaluate(() => window.__r3Read().camera);
  const bounds = await page.locator('#viewport').boundingBox();
  const view = transform(camera.view, [...position, 1]);
  const clip = transform(camera.projection, view);
  return { x: bounds.x + (clip[0] / clip[3] + 1) * camera.canvas.width / 2,
    y: bounds.y + (1 - clip[1] / clip[3]) * camera.canvas.height / 2 };
}

function sample(image, point) {
  const values = [];
  const left = Math.round(point.x) - 12, top = Math.round(point.y) - 12;
  for (let y = top; y < top + 24; y++) for (let x = left; x < left + 24; x++) {
    values.push(brightness(image, x, y));
  }
  const mean = values.reduce((total, value) => total + value, 0) / values.length;
  const variance = values.reduce((total, value) => total + (value - mean) ** 2, 0) / values.length;
  return { x: left, y: top, width: 24, height: 24, mean, stddev: Math.sqrt(variance) };
}

function outline(image, box, rgb) {
  for (let x = box.x; x < box.x + box.width; x++) {
    for (const y of [box.y, box.y + box.height - 1]) {
      const index = (y * image.width + x) * 4;
      rgb.forEach((value, channel) => { image.data[index + channel] = value; });
    }
  }
  for (let y = box.y; y < box.y + box.height; y++) {
    for (const x of [box.x, box.x + box.width - 1]) {
      const index = (y * image.width + x) * 4;
      rgb.forEach((value, channel) => { image.data[index + channel] = value; });
    }
  }
}

async function click(page, locator) {
  const box = await locator.boundingBox();
  assert.ok(box, 'Control must be visible');
  await page.mouse.click(box.x + box.width / 2, box.y + box.height / 2);
}

async function run() {
  await waitForServer();
  const browser = await chromium.launch({ headless: true });
  const page = await browser.newPage({ viewport: { width: 1920, height: 1040 }, deviceScaleFactor: 1 });
  try {
    await page.goto('http://localhost:4390');
    await page.locator('#viewport').waitFor();
    const bounds = await page.locator('#viewport').boundingBox();
    const empty = decode(await page.screenshot({ path: path.join(output, 'empty.png') }));
    const lower = [];
    const left = Math.ceil(bounds.x), right = Math.floor(bounds.x + bounds.width);
    const top = Math.ceil(bounds.y + bounds.height / 2), bottom = Math.floor(bounds.y + bounds.height);
    for (let y = top; y < bottom; y++) for (let x = left; x < right; x++) lower.push(brightness(empty, x, y));
    const center = median(lower);
    const deviation = lower.filter(value => Math.abs(value - center) > 10).length / lower.length;
    assert.ok(deviation >= 0.03, `Grid contrast ${(deviation * 100).toFixed(2)}% < 3%`);
    const lineCounts = [];
    for (const fraction of [0.47, 0.50, 0.53, 0.56, 0.59]) {
      const y = Math.round(bounds.y + bounds.height * fraction);
      const values = Array.from({ length: right - left }, (_, index) => brightness(empty, left + index, y));
      const baseline = median(values);
      let count = 0, bright = false;
      for (const value of values) {
        const high = value > baseline + 10;
        if (high && !bright) count++;
        bright = high;
      }
      lineCounts.push(count);
      assert.ok(count >= 4, `Grid scanline at ${fraction}: ${count} oscillations < 4`);
    }
    console.log(`PASS grid contrast ${(deviation * 100).toFixed(2)}%; scanlines ${lineCounts.join(', ')}`);

    await page.keyboard.press('b');
    const start = await worldPoint(page, [0, 0, 0]);
    const end = await worldPoint(page, [4, 6.4, 0]);
    await page.mouse.move(start.x, start.y);
    await page.mouse.down();
    await page.mouse.move(end.x, end.y, { steps: 12 });
    await page.mouse.up();
    await page.keyboard.type('3.2');
    await page.keyboard.press('Tab');
    await page.keyboard.type('4');
    await page.keyboard.press('Tab');
    await page.keyboard.type('6.4');
    await page.keyboard.press('Enter');
    await click(page, page.locator('[data-verb="hollow"]'));
    await page.keyboard.press('Enter');
    await click(page, page.locator('#snap-size'));
    await page.keyboard.press('ArrowUp');
    await page.keyboard.press('Enter');
    assert.equal((await page.evaluate(() => window.__r3Read())).snapSize, 0.08);
    await click(page, page.locator('#snap-size'));
    await page.keyboard.press('ArrowDown');
    await page.keyboard.press('Enter');
    assert.equal((await page.evaluate(() => window.__r3Read())).snapSize, 0.16);
    const state = await page.evaluate(() => window.__r3Read());
    assert.equal(state.scene.objects[0].mesh.faces.length, 12);
    const scene = decode(await page.screenshot({ path: path.join(output, 'scene.png') }));
    const points = {
      top: [2, 3.2, 3.2], front: [2, 0, 1.6], side: [4, 3.2, 1.6],
    };
    const boxes = {};
    for (const [name, position] of Object.entries(points)) {
      boxes[name] = sample(scene, await worldPoint(page, position));
    }
    const marked = { width: scene.width, height: scene.height, data: Buffer.from(scene.data) };
    [['top', [255, 98, 50]], ['front', [86, 220, 110]], ['side', [72, 154, 255]]]
      .forEach(([name, color]) => outline(marked, boxes[name], color));
    fs.writeFileSync(path.join(output, 'samples.png'), encode(marked));
    fs.writeFileSync(path.join(output, 'sample-boxes.json'), JSON.stringify(boxes, null, 2));
    for (const [name, box] of Object.entries(boxes)) {
      assert.ok(box.mean >= 70 && box.mean <= 200,
        `${name} brightness ${box.mean.toFixed(2)} outside 70–200`);
      assert.ok(box.stddev <= 12, `${name} checker stddev ${box.stddev.toFixed(2)} > 12`);
    }
    const values = Object.values(boxes);
    for (let first = 0; first < values.length; first++) for (let second = first + 1; second < values.length; second++) {
      const delta = Math.abs(values[first].mean - values[second].mean);
      assert.ok(delta >= 20, `Face brightness delta ${delta.toFixed(2)} < 20`);
    }
    console.log(`PASS face brightness ${Object.entries(boxes).map(([name, box]) =>
      `${name}=${box.mean.toFixed(2)}±${box.stddev.toFixed(2)}`).join(', ')}`);
    await click(page, page.locator('#snap-size'));
    await page.keyboard.press('ArrowDown');
    await page.keyboard.press('Enter');
    assert.equal((await page.evaluate(() => window.__r3Read())).snapSize, 0.32);
    await page.keyboard.press('b');
    const snapStart = await worldPoint(page, [-0.5, -0.5, 0]);
    const snapEnd = await worldPoint(page, [0.1, 0.1, 0]);
    await page.mouse.move(snapStart.x, snapStart.y);
    await page.mouse.down();
    await page.mouse.move(snapEnd.x, snapEnd.y, { steps: 12 });
    await page.mouse.up();
    await page.keyboard.type('0.64');
    await page.keyboard.press('Enter');
    const snapState = await page.evaluate(() => window.__r3Read());
    assert.equal(snapState.scene.objects.length, 2);
    assert.deepEqual([snapState.lastOperation.params.width, snapState.lastOperation.params.depth], [0.64, 0.32]);
    console.log('PASS 32 cm dropdown changes Block snapping');
    await page.keyboard.press('f');
    const framed = await page.evaluate(() => window.__r3Read().camera);
    const selected = snapState.scene.objects.find(object =>
      snapState.scene.objectSelection.ids.includes(object.id));
    const { worldMesh } = await import('../src/transform.js');
    const centerPoint = [0, 1, 2].map(axis => {
      const values = worldMesh(selected).vertices.map(vertex => vertex[axis]);
      return (Math.min(...values) + Math.max(...values)) / 2;
    });
    const projectedCenter = await worldPoint(page, centerPoint);
    const viewport = await page.locator('#viewport').boundingBox();
    assert.ok(Math.abs(projectedCenter.x - (viewport.x + viewport.width / 2)) < 2);
    assert.ok(Math.abs(projectedCenter.y - (viewport.y + viewport.height / 2)) < 2);
    await page.keyboard.press('f');
    const framedAgain = await page.evaluate(() => window.__r3Read().camera);
    assert.ok(distance(framed.view, framedAgain.view) < 1e-6, 'Repeated frame must be stable');
    const navX = viewport.x + viewport.width / 2, navY = viewport.y + viewport.height / 2;
    await page.mouse.move(navX, navY);
    await page.mouse.down({ button: 'right' });
    await page.mouse.move(navX + 80, navY - 30, { steps: 8 });
    await page.mouse.up({ button: 'right' });
    await page.mouse.down({ button: 'right' });
    await page.keyboard.down('w');
    await page.waitForTimeout(120);
    await page.keyboard.up('w');
    await page.mouse.up({ button: 'right' });
    await page.keyboard.press('f');
    const reframed = await worldPoint(page, centerPoint);
    assert.ok(Math.abs(reframed.x - (viewport.x + viewport.width / 2)) < 2);
    assert.ok(Math.abs(reframed.y - (viewport.y + viewport.height / 2)) < 2);
    console.log('PASS F frames the selected mesh, including after RMB and WASD');

    const navigation = await browser.newPage({ viewport: { width: 1920, height: 1040 }, deviceScaleFactor: 1 });
    try {
      await navigation.goto('http://localhost:4390');
      await navigation.locator('#viewport').waitFor();
      const area = await navigation.locator('#viewport').boundingBox();
      const x = area.x + area.width / 2, y = area.y + area.height * 0.6;
      const before = await navigation.evaluate(() => window.__r3Read().camera);
      await navigation.mouse.move(x, y);
      await navigation.mouse.down({ button: 'right' });
      await navigation.mouse.move(x - 200, y - 75, { steps: 12 });
      await navigation.mouse.up({ button: 'right' });
      const turned = await navigation.evaluate(() => window.__r3Read().camera);
      assert.ok(distance(cameraEye(before.view), cameraEye(turned.view)) < 1e-6,
        'RMB look must rotate in place');
      assert.ok(distance(before.view.slice(0, 12), turned.view.slice(0, 12)) > 0.1,
        'RMB look must change direction');
      const horizon = decode(await navigation.screenshot({ path: path.join(output, 'horizon.png') }));
      let redPixels = 0, widestRedRow = 0;
      for (let row = Math.ceil(area.y + area.height * 0.55); row < area.y + area.height * 0.85; row++) {
        let rowRed = 0;
        for (let column = Math.ceil(area.x); column < area.x + area.width; column++) {
          const [red, green, blue] = pixel(horizon, column, row);
          if (red > 90 && red > green * 1.5 && red > blue * 1.2) rowRed++;
        }
        redPixels += rowRed;
        widestRedRow = Math.max(widestRedRow, rowRed);
      }
      assert.ok(redPixels > 20, 'Horizon test must include the red axis');
      assert.ok(widestRedRow <= 12, `Red axis spreads to ${widestRedRow} pixels near the horizon`);
      await navigation.mouse.down({ button: 'right' });
      await navigation.keyboard.down('w');
      await navigation.waitForTimeout(180);
      await navigation.keyboard.up('w');
      await navigation.mouse.up({ button: 'right' });
      const moved = await navigation.evaluate(() => window.__r3Read().camera);
      assert.ok(distance(cameraEye(turned.view), cameraEye(moved.view)) > 0.1,
        'W during RMB must move the camera');
      assert.ok(distance(turned.view.slice(0, 12), moved.view.slice(0, 12)) < 1e-6,
        'W during RMB must keep the look direction');
      console.log(`PASS RMB look, WASD translation, horizon red width ${widestRedRow} px`);
    } finally {
      await navigation.close();
    }
    console.log('Viewport look passed');
  } finally {
    await page.close();
    await browser.close();
  }
}

run().catch(error => { console.error(error); process.exitCode = 1; }).finally(() => server.kill());
