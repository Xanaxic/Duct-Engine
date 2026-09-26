const fs = require('node:fs');
const path = require('node:path');

const root = path.resolve(__dirname, '../r3');
const files = ['shell.css', 'toolbox.css', 'panels.css', 'viewport.css', 'r3-additions.css'];
const selectorOwners = new Map();
function parse(css) {
  const source = css.replace(/\/\*[\s\S]*?\*\//g, '');
  const selectors = [];
  let index = 0;
  while (index < source.length) {
    let brace = source.indexOf('{', index);
    if (brace === -1) break;
    const selector = source.slice(index, brace).trim().replace(/\s+/g, ' ');
    let depth = 1, end = brace + 1;
    for (; end < source.length && depth > 0; end++) {
      if (source[end] === '{') depth++;
      else if (source[end] === '}') depth--;
    }
    if (!selector.startsWith('@media')) selectors.push(selector);
    index = end;
  }
  return selectors;
}
for (const file of files) {
  const selectors = parse(fs.readFileSync(path.join(root, 'style', file), 'utf8'));
  for (const selector of selectors) {
    if (!selectorOwners.has(selector)) selectorOwners.set(selector, []);
    selectorOwners.get(selector).push(file);
  }
}
const duplicated = [...selectorOwners.entries()].filter(([, owners]) => owners.length > 1);
console.log('selectors appearing in more than one split file:', duplicated.length);
for (const [selector, owners] of duplicated) console.log('  ', selector, '->', owners.join(', '));

const index = fs.readFileSync(path.join(root, 'index.html'), 'utf8');
console.log('\nCSS links in index.html:');
for (const match of index.matchAll(/<link[^>]*href="([^"]+)"/g)) console.log('  ', match[1]);
