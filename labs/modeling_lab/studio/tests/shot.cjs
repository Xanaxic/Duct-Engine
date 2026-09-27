// node tests/shot.cjs name "<js to run with a = app>" [w h]  -> full screenshot after running code
const { chromium } = require('playwright');
(async () => {
  const [name, code = '', w = 1600, h = 900] = process.argv.slice(2);
  const b = await chromium.launch({ args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'] });
  const p = await b.newPage({ viewport: { width: +w, height: +h } });
  const errors = [];
  p.on('pageerror', e => errors.push(`pageerror: ${e.message}\n${(e.stack || '').split('\n').slice(0, 5).join('\n')}`));
  p.on('console', m => { if (m.type() === 'error') errors.push(`console: ${m.text()}`); });
  await p.goto('http://127.0.0.1:4391/');
  await p.waitForTimeout(1200);
  if (code) { try { await p.evaluate(c => { const a = window.__studio; return eval(`(async () => { ${c} })()`); }, code); } catch (e) { errors.push('eval: ' + e.message); } }
  await p.waitForTimeout(700);
  await p.screenshot({ path: `test-output/${name}.png` });
  console.log(errors.length ? errors.join('\n') : 'ok');
  await b.close();
})();
