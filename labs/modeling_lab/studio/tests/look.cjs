// Dev helper: open the studio, report console errors, save a screenshot. node tests/look.cjs [name] [query]
const { chromium } = require('playwright');
(async () => {
  const name = process.argv[2] || 'look', q = process.argv[3] || '';
  const b = await chromium.launch({ args: ['--use-gl=angle', '--use-angle=swiftshader'] });
  const p = await b.newPage({ viewport: { width: 1600, height: 900 } });
  const errors = [];
  p.on('console', m => { if (m.type() === 'error' || m.type() === 'warning') errors.push(`${m.type()}: ${m.text()}`); });
  p.on('pageerror', e => errors.push(`pageerror: ${e.message}\n${e.stack?.split('\n').slice(0, 4).join('\n')}`));
  await p.goto(`http://127.0.0.1:4391/${q}`);
  await p.waitForTimeout(1500);
  await p.screenshot({ path: `test-output/${name}.png` });
  console.log(errors.length ? errors.join('\n') : 'no errors');
  await b.close();
})();
