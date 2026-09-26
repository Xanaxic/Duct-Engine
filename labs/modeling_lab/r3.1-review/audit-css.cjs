const fs = require('node:fs');
const path = require('node:path');

const reference = fs.readFileSync(path.resolve(__dirname, '../reference/r2-style.css'), 'utf8');
const splitFiles = ['shell.css', 'toolbox.css', 'panels.css', 'viewport.css']
  .map(name => ({ name, css: fs.readFileSync(path.resolve(__dirname, '../r3/style', name), 'utf8') }));
const additions = fs.readFileSync(path.resolve(__dirname, '../r3/style/r3-additions.css'), 'utf8');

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
      const declarations = body.split(';').map(part => part.trim().replace(/\s+/g, ' ')).filter(Boolean).sort();
      rules.push({ key: context + '|' + selector, selector: context ? `${context} ${selector}` : selector, declarations });
    }
    index = end;
  }
  return rules;
}

const r2 = parse(reference);
const r3 = splitFiles.flatMap(file => parse(file.css).map(rule => ({ ...rule, file: file.name })));
const r3Add = parse(additions);

const r2Map = new Map(r2.map(rule => [rule.key, rule]));
const r3Map = new Map();
for (const rule of r3) {
  if (!r3Map.has(rule.key)) r3Map.set(rule.key, []);
  r3Map.get(rule.key).push(rule);
}

const missing = [], modified = [];
let mismatchedCandidates = 0;
for (const rule of r2) {
  const candidates = r3Map.get(rule.key);
  if (!candidates) { missing.push(rule); continue; }
  if (!candidates.some(candidate => JSON.stringify(candidate.declarations) === JSON.stringify(rule.declarations))) {
    modified.push({ rule, candidates });
  }
  for (const candidate of candidates) {
    if (JSON.stringify(candidate.declarations) !== JSON.stringify(rule.declarations)) {
      mismatchedCandidates++;
      console.log('  CANDIDATE MISMATCH', candidate.file, rule.selector);
      console.log('     R3 has:', candidate.declarations.join('; '));
      console.log('     R2 had:', rule.declarations.join('; '));
    }
  }
}
console.log('duplicate split rules whose declarations differ from R2:', mismatchedCandidates);
console.log('R2 rules:', r2.length, '| R3 split rules:', r3.length, '| R3 additions rules:', r3Add.length);
console.log('R2 rules missing from R3 split:', missing.length);
for (const rule of missing) console.log('  MISSING', rule.selector);
console.log('R2 rules with changed declarations:', modified.length);
for (const item of modified) {
  console.log('  CHANGED', item.rule.selector);
  for (const candidate of item.candidates) console.log('     R3 has:', candidate.declarations.join('; '));
  console.log('     R2 had:', item.rule.declarations.join('; '));
}

const r2Selectors = new Set(r2.map(rule => rule.key));
const additionsOverriding = r3Add.filter(rule => r2Selectors.has(rule.key));
console.log('additions.css rules:', r3Add.length, '| that collide with an R2 selector:', additionsOverriding.length);
for (const rule of additionsOverriding) console.log('  COLLIDES', rule.selector);

// Also check every R3 split rule exists in R2 (i.e., no brand-new values in split files)
const r2Keys = r2Selectors;
const extraInSplit = r3.filter(rule => !r2Keys.has(rule.key));
console.log('rules in split files not present in R2:', extraInSplit.length);
for (const rule of extraInSplit) console.log('  EXTRA', rule.file, rule.selector);

// Sample 20 selectors with numeric values
const interesting = ['.titlebar', '.projectbar', '.modebar', '.rail', '.toolbox', '.center', '.inspector', '.worktray',
  '.statusbar', '.tool', '.tool .icon', '.tool-name', '.tool-group', '.group-label', '.palette-scroll',
  '.operation', '.params-grid', '.snap-control', '.context-btn', '.pane-head'];
console.log('\nSample selector comparison (R2 vs R3 declarations):');
let shown = 0;
for (const selector of interesting) {
  const rule = r2.find(item => item.selector === selector);
  if (!rule) continue;
  const same = r3Map.get(rule.key);
  const match = same && same.some(candidate => JSON.stringify(candidate.declarations) === JSON.stringify(rule.declarations));
  console.log(`${match ? 'SAME' : 'DIFF'} ${selector} -> ${rule.declarations.join('; ').slice(0, 110)}`);
  shown++;
}
console.log('compared selectors:', shown);
