const fs = require('node:fs');
const path = require('node:path');

const reference = fs.readFileSync(path.resolve(__dirname, '../reference/r2-icons.js'), 'utf8');
const copy = fs.readFileSync(path.resolve(__dirname, '../r3/src/icons.js'), 'utf8');

console.log('byte identical:', reference === copy);
console.log('reference bytes:', Buffer.byteLength(reference), 'r3 bytes:', Buffer.byteLength(copy));

function extract(source) {
  const start = source.indexOf('ICONS');
  const brace = source.indexOf('{', start);
  let depth = 0, index = brace;
  for (; index < source.length; index++) {
    if (source[index] === '{') depth++;
    else if (source[index] === '}') { depth--; if (depth === 0) break; }
    else if (source[index] === "'" || source[index] === '"' || source[index] === '`') {
      const quote = source[index];
      index++;
      while (index < source.length && source[index] !== quote) index += source[index] === '\\' ? 2 : 1;
    }
  }
  return source.slice(brace, index + 1);
}

let ref = extract(reference), cur = extract(copy);
console.log('ICONS object identical:', ref === cur);

const refKeys = [...ref.matchAll(/(['"`])([a-z0-9-]+)\1\s*:/g)].map(match => match[2]);
const curKeys = [...cur.matchAll(/(['"`])([a-z0-9-]+)\1\s*:/g)].map(match => match[2]);
console.log('reference icon count:', new Set(refKeys).size, 'r3 icon count:', new Set(curKeys).size);
console.log('keys equal:', JSON.stringify([...new Set(refKeys)].sort()) === JSON.stringify([...new Set(curKeys)].sort()));
const missing = refKeys.filter(key => !curKeys.includes(key));
const extra = curKeys.filter(key => !refKeys.includes(key));
console.log('missing keys:', missing, 'extra keys:', extra);

if (ref !== cur) {
  let first = 0;
  while (first < ref.length && ref[first] === cur[first]) first++;
  console.log('first difference at', first);
  console.log('reference:', ref.slice(Math.max(0, first - 60), first + 60));
  console.log('r3       :', cur.slice(Math.max(0, first - 60), first + 60));
}
