const fs = require('node:fs');
const path = require('node:path');
const { decode } = require(path.resolve(__dirname, '../r3/tests/png.cjs'));

const dir = path.resolve(__dirname, '../r3/test-output/parity');

for (const name of ['titlebar', 'projectbar', 'modebar', 'toolbox', 'right', 'dock', 'statusbar']) {
  const a = decode(fs.readFileSync(path.join(dir, `${name}-r2.png`)));
  const b = decode(fs.readFileSync(path.join(dir, `${name}-r3.png`)));
  let best = { ratio: 1, dx: 0, dy: 0 };
  for (let dy = -2; dy <= 2; dy++) for (let dx = -2; dx <= 2; dx++) {
    let count = 0, total = 0;
    for (let y = Math.max(0, -dy); y < Math.min(a.height, b.height - dy); y++) {
      for (let x = Math.max(0, -dx); x < Math.min(a.width, b.width - dx); x++) {
        const ai = (y * a.width + x) * 4, bi = ((y + dy) * b.width + x + dx) * 4;
        const changed = [0, 1, 2, 3].some(c => Math.abs(a.data[ai + c] - b.data[bi + c]) > 16);
        if (changed) count++;
        total++;
      }
    }
    const ratio = count / total;
    if (ratio < best.ratio) best = { ratio, dx, dy };
  }
  let original = 0, total = 0;
  for (let y = 0; y < Math.min(a.height, b.height); y++) for (let x = 0; x < Math.min(a.width, b.width); x++) {
    const ai = (y * a.width + x) * 4, bi = (y * b.width + x) * 4;
    if ([0, 1, 2, 3].some(c => Math.abs(a.data[ai + c] - b.data[bi + c]) > 16)) original++;
    total++;
  }
  console.log(`${name}: raw=${(original / total * 100).toFixed(2)}% bestShift dx=${best.dx} dy=${best.dy} ratio=${(best.ratio * 100).toFixed(2)}%`);
}
