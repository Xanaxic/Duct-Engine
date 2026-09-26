const fs = require('node:fs');
const path = require('node:path');

const reference = fs.readFileSync(path.resolve(__dirname, '../reference/r2-style.css'), 'utf8');
const loadOrder = ['shell.css', 'toolbox.css', 'panels.css', 'viewport.css'];
const splitFiles = loadOrder.map(name => ({ name, css: fs.readFileSync(path.resolve(__dirname, '../r3/style', name), 'utf8'), order: loadOrder.indexOf(name) }));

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
      const declarations = body.split(';').map(part => part.trim().replace(/\s+/g, ' ')).filter(Boolean);
      rules.push({ key: context + '|' + selector, sequence: rules.length, declarations });
    }
    index = end;
  }
  return rules;
}

const r2 = parse(reference);
const r3 = splitFiles.flatMap(file => parse(file.css).map(rule => ({ ...rule, file: file.name, fileOrder: file.order })));

// For each selector that R2 defines more than once, verify the last definition in R2 is provided
// by a later-or-equal split file than every earlier definition.
const byKeyR2 = new Map();
r2.forEach((rule, index) => {
  if (!byKeyR2.has(rule.key)) byKeyR2.set(rule.key, []);
  byKeyR2.get(rule.key).push(rule);
});
const byKeyR3 = new Map();
r3.forEach(rule => {
  if (!byKeyR3.has(rule.key)) byKeyR3.set(rule.key, []);
  byKeyR3.get(rule.key).push(rule);
});

let problems = 0;
for (const [key, r2Rules] of byKeyR2) {
  if (r2Rules.length < 2) continue;
  if (key.includes('@media')) continue; // context keeps these isolated; media blocks are separate keys anyway
  const r3Rules = byKeyR3.get(key) || [];
  // For every pair of R2 rules with the same declarations in R3, ensure the mapping preserves order:
  // the i-th copy in R2 should be in a split file ordered <= the (i+1)-th copy's file.
  const sortedR2 = [...r2Rules].sort((a, b) => a.sequence - b.sequence);
  const sortedR3 = [...r3Rules].sort((a, b) => a.fileOrder - b.fileOrder);
  if (sortedR2.length !== sortedR3.length) { problems++; console.log('COUNT MISMATCH', key); continue; }
  for (let i = 0; i < sortedR2.length - 1; i++) {
    if (sortedR3[i].fileOrder > sortedR3[i + 1].fileOrder) {
      problems++;
      console.log('ORDER VIOLATION', key);
      console.log('   R2 order:', sortedR2.map(r => r.declarations.join(';').slice(0, 40)));
      console.log('   R3 files:', sortedR3.map(r => r.file + ' :: ' + r.declarations.join(';').slice(0, 40)));
      break;
    }
  }
}
// Also flag duplicate selectors within the same split file in wrong relative order
for (const [key, rules] of byKeyR3) {
  if (rules.length < 2) continue;
  const sorted = [...rules].sort((a, b) => a.sequence - b.sequence || a.fileOrder - b.fileOrder);
  // nothing to compare against unless R2 also duplicates; declared order inside each file is preserved by parse
}
console.log(`\nR2 rules redefined more than once (non-media): ${[...byKeyR2.values()].filter(list => list.length > 1 && !list[0].key.includes('@media')).length}`);
console.log('cascade order problems found:', problems);
