const fs = require('node:fs');
const path = require('node:path');
const { decode, encode } = require(path.resolve(__dirname, '../r3/tests/png.cjs'));

function stack(layers, gap) {
  const width = Math.max(...layers.map(layer => layer.width));
  const height = layers.reduce((sum, layer) => sum + layer.height, 0) + gap * (layers.length - 1);
  const result = { width, height, data: Buffer.alloc(width * height * 4) };
  for (let i = 3; i < result.data.length; i += 4) result.data[i] = 255;
  let offset = 0;
  for (const layer of layers) {
    for (let y = 0; y < layer.height; y++) {
      layer.data.copy(result.data, (offset + y) * width * 4, y * layer.width * 4, y * layer.width * 4 + layer.width * 4);
    }
    offset += layer.height + gap;
  }
  return result;
}

function scale(src, factor) {
  const result = { width: src.width * factor, height: src.height * factor, data: Buffer.alloc(src.width * factor * src.height * factor * 4) };
  for (let y = 0; y < result.height; y++) for (let x = 0; x < result.width; x++) {
    const source = ((y / factor | 0) * src.width + (x / factor | 0)) * 4;
    src.data.copy(result.data, (y * result.width + x) * 4, source, source + 4);
  }
  return result;
}

for (const tool of ['hollow', 'clip', 'opening', 'cylinder']) {
  const a = decode(fs.readFileSync(path.join(__dirname, `tool-${tool}-r2.png`)));
  const b = decode(fs.readFileSync(path.join(__dirname, `tool-${tool}-r3.png`)));
  // show only where channels differ, plus overlay alpha for context
  const mask = { width: a.width, height: a.height, data: Buffer.alloc(a.width * a.height * 4) };
  let count = 0;
  for (let i = 0; i < a.width * a.height; i++) {
    const changed = [0, 1, 2, 3].some(c => Math.abs(a.data[i * 4 + c] - b.data[i * 4 + c]) > 16);
    if (changed) count++;
    mask.data[i * 4] = mask.data[i * 4 + 1] = mask.data[i * 4 + 2] = changed ? 255 : 0;
    mask.data[i * 4 + 3] = 255;
  }
  fs.writeFileSync(path.join(__dirname, `tool-${tool}-diff.png`), encode(scale(stack([mask, a, b], 2), 3)));
  console.log(tool, count, 'changed');
}
