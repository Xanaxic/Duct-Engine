const fs = require('node:fs');
const path = require('node:path');

const r3 = fs.readFileSync(path.resolve(__dirname, '../r3/index.html'), 'utf8');
const r2 = fs.readFileSync(path.resolve(__dirname, '../prototype/duct_modeling_r2.html'), 'utf8');

const pattern = /<span([^>]*data-icon="([a-z0-9-]+)"[^>]*)>/g;
for (const [name, source] of [['R2', r2], ['R3', r3]]) {
  console.log(`== ${name} static [data-icon] placeholders with classes`);
  for (const match of source.matchAll(pattern)) {
    const attrs = match[1];
    const cls = /class="([^"]*)"/.exec(attrs);
    if (cls && cls[1].trim()) console.log(`  ${match[2]} -> class="${cls[1]}"`);
  }
}
