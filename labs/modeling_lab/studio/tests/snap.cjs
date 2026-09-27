// Shared helpers for visual checks. Waits for real frames (headless swiftshader renders only a few fps).
const { chromium } = require('playwright');
exports.open = async (query = '', w = 1600, h = 900) => {
  const browser = await chromium.launch({ args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'] });
  const page = await browser.newPage({ viewport: { width: w, height: h } });
  const errors = [];
  page.on('pageerror', e => errors.push(`${e.message} ${(e.stack || '').split('\n')[1] || ''}`));
  page.on('console', m => { if (m.type() === 'error') errors.push(m.text()); });
  await page.goto(`http://127.0.0.1:4391/${query}`);
  await page.waitForFunction(() => window.__studio);
  const frames = (n = 2) => page.evaluate(n => new Promise(r => { let k = 0; const f = () => (++k >= n ? r() : requestAnimationFrame(f)); requestAnimationFrame(f); }), n);
  const W = (x, y, z) => page.evaluate(([x, y, z]) => { const s = window.__studio.pick.screen([x, y, z]); return { x: s.x, y: s.y }; }, [x, y, z]);
  const cam = (t, dist, yaw, pitch) => page.evaluate(([t, d, y, p]) => { const a = window.__studio; a.rig.target.set(...t); a.rig.dist = d; a.rig.yaw = y; a.rig.pitch = p; a.rig.apply(); a.changed(); }, [t, dist, yaw, pitch]);
  const shot = async (name, clip) => { await frames(3); await page.screenshot({ path: `test-output/${name}.png`, clip }); };
  return { browser, page, errors, frames, W, cam, shot };
};
