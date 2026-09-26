const fs = require('node:fs');
const path = require('node:path');
const { decode, encode } = require(path.resolve(__dirname, '../r3/tests/png.cjs'));

const dir = path.resolve(__dirname, '../r3/test-output/parity');
const out = path.join(__dirname, 'zoom');
fs.mkdirSync(out, { recursive: true });

function crop(src, x, y, width, height) {
  const result = { width, height, data: Buffer.alloc(width * height * 4) };
  for (let row = 0; row < height; row++) {
    src.data.copy(result.data, row * width * 4, ((row + y) * src.width + x) * 4,
      ((row + y) * src.width + x + width) * 4);
  }
  return result;
}

function scale(src, factor) {
  const result = { width: src.width * factor, height: src.height * factor, data: Buffer.alloc(src.width * factor * src.height * factor * 4) };
  for (let y = 0; y < result.height; y++) for (let x = 0; x < result.width; x++) {
    const source = ((y / factor | 0) * src.width + (x / factor | 0)) * 4;
    const target = (y * result.width + x) * 4;
    src.data.copy(result.data, target, source, source + 4);
  }
  return result;
}

function stack(layers, gap) {
  const width = Math.max(...layers.map(layer => layer.width));
  const height = layers.reduce((sum, layer) => sum + layer.height, 0) + gap * (layers.length - 1);
  const result = { width, height, data: Buffer.alloc(width * height * 4) };
  for (let y = 0; y < height; y++) for (let x = 0; x < width; x++) {
    result.data[(y * width + x) * 4 + 3] = 255;
  }
  let offset = 0;
  for (const layer of layers) {
    for (let y = 0; y < layer.height; y++) {
      layer.data.copy(result.data, ((offset + y) * width) * 4, y * layer.width * 4, y * layer.width * 4 + layer.width * 4);
    }
    offset += layer.height + gap;
  }
  return result;
}

for (const name of ['titlebar', 'projectbar', 'modebar', 'rail', 'toolbox', 'right', 'dock', 'statusbar']) {
  const a = decode(fs.readFileSync(path.join(dir, `${name}-r2.png`)));
  const b = decode(fs.readFileSync(path.join(dir, `${name}-r3.png`)));
  const width = Math.min(a.width, b.width), height = Math.min(a.height, b.height);
  let minX = width, minY = height, maxX = -1, maxY = -1, count = 0;
  for (let y = 0; y < height; y++) for (let x = 0; x < width; x++) {
    const ai = (y * a.width + x) * 4, bi = (y * b.width + x) * 4;
    const changed = [0, 1, 2, 3].some(c => Math.abs(a.data[ai + c] - b.data[bi + c]) > 16);
    if (changed) {
      count++;
      minX = Math.min(minX, x); maxX = Math.max(maxX, x);
      minY = Math.min(minY, y); maxY = Math.max(maxY, y);
    }
  }
  if (maxX < 0) { console.log(`${name}: no changed pixels`); continue; }
  const pad = 6, factor = 3;
  const x0 = Math.max(0, minX - pad), y0 = Math.max(0, minY - pad);
  const x1 = Math.min(width - 1, maxX + pad), y1 = Math.min(height - 1, maxY + pad);
  const cw = x1 - x0 + 1, ch = y1 - y0 + 1;
  const mask = { width: cw, height: ch, data: Buffer.alloc(cw * ch * 4) };
  for (let y = 0; y < ch; y++) for (let x = 0; x < cw; x++) {
    const ai = ((y + y0) * a.width + x + x0) * 4, bi = ((y + y0) * b.width + x + x0) * 4;
    const changed = [0, 1, 2, 3].some(c => Math.abs(a.data[ai + c] - b.data[bi + c]) > 16);
    const target = (y * cw + x) * 4;
    mask.data[target] = mask.data[target + 1] = mask.data[target + 2] = changed ? 255 : 0;
    mask.data[target + 3] = 255;
  }
  const image = stack([scale(crop(a, x0, y0, cw, ch), factor), scale(crop(b, x0, y0, cw, ch), factor),
    scale(mask, factor)], 2);
  fs.writeFileSync(path.join(out, `${name}.png`), encode(image));
  console.log(`${name}: ${count} changed px (${(count / (width * height) * 100).toFixed(2)}%), bbox (${minX},${minY})-(${maxX},${maxY}), zoom crop ${cw}x${ch}`);
}
