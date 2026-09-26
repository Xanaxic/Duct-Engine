const fs = require('node:fs');
const path = require('node:path');

const reference = fs.readFileSync(path.resolve(__dirname, '../reference/r2-style.css'), 'utf8');
const loadOrder = ['shell.css', 'toolbox.css', 'panels.css', 'viewport.css'];
const splitFiles = loadOrder.map(name => ({ name, order: loadOrder.indexOf(name),
  css: fs.readFileSync(path.resolve(__dirname, '../r3/style', name), 'utf8') }));

function parse(css, context = '') {
  const rules = [];
  const source = css.replace(/\/\*[\s\S]*?\*\//g, '');
  let index = 0;
  while (index < source.length) {
    const brace = source.indexOf('{', index);
    if (brace === -1) break;
    const selector = source.slice(index, brace).trim().replace(/\s+/g, ' ');
    let depth = 1, end = brace + 1;
    for (; end < source.length && depth > 0; end++) {
      if (source[end] === '{') depth++;
      else if (source[end] === '}') depth--;
    }
    const body = source.slice(brace + 1, end - 1);
    if (selector.startsWith('@media') || selector.startsWith('@supports')) {
      rules.push(...parse(body, context + selector + ' '));
    } else if (selector) {
      const declarations = body.split(';').map(part => part.trim().replace(/\s+/g, ' ')).filter(Boolean).sort().join(';');
      rules.push({ key: context + '|' + selector, declarations, sequence: rules.length });
    }
    index = end;
  }
  return rules;
}

const r2 = parse(reference);
const r3 = splitFiles.flatMap(file => parse(file.css).map(rule => ({ ...rule, file: file.name, fileOrder: file.order })));

const byKeyR2 = new Map(), byKeyR3 = new Map();
for (const rule of r2) { if (!byKeyR2.has(rule.key)) byKeyR2.set(rule.key, []); byKeyR2.get(rule.key).push(rule); }
for (const rule of r3) { if (!byKeyR3.has(rule.key)) byKeyR3.set(rule.key, []); byKeyR3.get(rule.key).push(rule); }

let problems = 0, checked = 0;
for (const [key, r2Rules] of byKeyR2) {
  if (r2Rules.length < 2) continue;
  if (key.includes('@media')) continue;
  checked++;
  const r3Rules = byKeyR3.get(key) || [];
  // Greedy match: for each R2 rule in source order, find an unmatched R3 rule with same declarations.
  const used = new Array(r3Rules.length).fill(false);
  const chosen = [];
  for (const rule of r2Rules) {
    const index = r3Rules.findIndex((candidate, i) => !used[i] && candidate.declarations === rule.declarations);
    if (index === -1) { chosen.push(null); continue; }
    used[index] = true;
    chosen.push(r3Rules[index]);
  }
  if (chosen.some(item => item === null)) { problems++; console.log('UNMATCHED', key); continue; }
  const inCascadeOrder = [...chosen].sort((a, b) => a.fileOrder - b.fileOrder || a.sequence - b.sequence);
  const sameOrder = inCascadeOrder.every((rule, index) => rule === chosen[index]);
  if (!sameOrder) {
    problems++;
    console.log('ORDER PROBLEM', key);
    console.log('   R2 order   :', chosen.map(r => `${r.declarations.slice(0, 34)}`).join(' | '));
    console.log('   R3 cascade :', inCascadeOrder.map((r, i) => `${r.file}[${i}] ${r.declarations.slice(0, 34)}`).join(' | '));
  }
}
console.log(`\nduplicate selectors checked: ${checked}, cascade problems: ${problems}`);
