const fs = require('node:fs');
const path = require('node:path');

const reference = fs.readFileSync(path.resolve(__dirname, '../reference/r2-style.css'), 'utf8');
const splitFiles = ['shell.css', 'toolbox.css', 'panels.css', 'viewport.css']
  .map(name => ({ name, css: fs.readFileSync(path.resolve(__dirname, '../r3/style', name), 'utf8') }));

function parse(css, context = '') {
  const rules = [];
  const source = css.replace(/\/\*[\s\S]*?\*\//g, '');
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
    const body = source.slice(brace + 1, end - 1);
    if (selector.startsWith('@media') || selector.startsWith('@supports')) {
      rules.push(...parse(body, context + selector));
    } else if (selector) {
      const declarations = body.split(';').map(part => part.trim().replace(/\s+/g, ' ')).filter(Boolean).sort().join(';');
      rules.push(`${context}|${selector}{${declarations}}`);
    }
    index = end;
  }
  return rules;
}

const r2 = parse(reference).sort();
const r3 = splitFiles.flatMap(file => parse(file.css)).sort();

const onlyR2 = [], onlyR3 = [];
let i = 0, j = 0;
while (i < r2.length || j < r3.length) {
  if (i >= r2.length) { onlyR3.push(r3[j++]); continue; }
  if (j >= r3.length) { onlyR2.push(r2[i++]); continue; }
  if (r2[i] === r3[j]) { i++; j++; continue; }
  if (r2[i] < r3[j]) onlyR2.push(r2[i++]); else onlyR3.push(r3[j++]);
}
console.log('R2 rules:', r2.length, '| R3 split rules:', r3.length);
console.log('exact multiset match:', onlyR2.length === 0 && onlyR3.length === 0);
console.log('only in R2:', onlyR2.length);
for (const rule of onlyR2.slice(0, 10)) console.log('  ', rule.slice(0, 160));
console.log('only in R3:', onlyR3.length);
for (const rule of onlyR3.slice(0, 10)) console.log('  ', rule.slice(0, 160));
