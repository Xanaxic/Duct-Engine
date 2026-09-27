// End-to-end flow with real mouse + keyboard. Screenshots per step into test-output/flow/.
const { chromium } = require('playwright');
const fs = require('node:fs');
(async () => {
  fs.mkdirSync('test-output/flow', { recursive: true });
  const b = await chromium.launch({ args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'] });
  const p = await b.newPage({ viewport: { width: 1600, height: 900 } });
  const errors = [];
  p.on('pageerror', e => errors.push(`pageerror: ${e.message}\n${(e.stack || '').split('\n').slice(1, 4).join('\n')}`));
  p.on('console', m => { if (m.type() === 'error') errors.push(`console: ${m.text()}`); });
  await p.goto('http://127.0.0.1:4391/?empty'); await p.waitForTimeout(1200);
  const S = () => p.evaluate(() => { const a = window.__studio; return { level: a.state.level, comp: a.state.comp, sel: a.state.sel, n: a.state.objects.length,
    faces: a.state.objects.map(o => o.mesh.f.length), tool: a.tools.t?.id || null, tf: a.tools.transform.active, hist: a.history.at, csel: a.state.csel }; });
  const W = (x, y, z = 0) => p.evaluate(([x, y, z]) => { const s = window.__studio.pick.screen([x, y, z]); return { x: s.x, y: s.y }; }, [x, y, z]);
  const shot = n => p.screenshot({ path: `test-output/flow/${n}.png` });
  const step = (n, v) => console.log(n.padEnd(34), JSON.stringify(v));
  await p.evaluate(() => { const a = window.__studio; a.rig.target.set(0, 0, 1); a.rig.dist = 16; a.rig.yaw = -2.0; a.rig.pitch = 0.55; a.rig.apply(); });
  await p.waitForTimeout(200);
  // 1. Block via B + drag + height + typed
  let a0 = await W(-2, -2), a1 = await W(2, 2.8);
  await p.mouse.move(a0.x, a0.y); await p.keyboard.press('b'); await p.waitForTimeout(80);
  await p.mouse.move(a0.x, a0.y); await p.mouse.down(); await p.mouse.move(a1.x, a1.y, { steps: 8 }); await p.mouse.up();
  await p.keyboard.type('3.2'); await shot('01-block-height');
  await p.keyboard.press('Enter'); await p.waitForTimeout(100);
  step('1 block', await S()); await shot('02-block');
  // 2. Hollow with H, move mouse, click
  await p.keyboard.press('h'); await p.mouse.move(800, 500, { steps: 4 }); await p.mouse.move(860, 500, { steps: 4 });
  await shot('03-hollow-live'); await p.mouse.click(860, 500); await p.waitForTimeout(100);
  step('2 hollow', await S());
  // 3. Opening: hover front wall (-y side) and drag near floor
  await p.keyboard.press('o');
  let w0 = await W(-0.6, -2, 0.3), w1 = await W(0.6, -2, 2.2);
  await p.mouse.move(w0.x, w0.y, { steps: 3 }); await shot('04-opening-hover');
  await p.mouse.down(); await p.mouse.move(w1.x, w1.y, { steps: 8 }); await shot('05-opening-drag'); await p.mouse.up();
  await p.mouse.click(w1.x + 5, w1.y + 5); await p.waitForTimeout(100);
  step('3 opening', await S()); await shot('06-opening');
  // 4. Tab to edit, face mode, click top face, extrude
  await p.keyboard.press('Tab'); await p.keyboard.press('3');
  let top = await W(0, 0.4, 3.2);
  await p.mouse.move(top.x, top.y); await p.waitForTimeout(80); await shot('07-edit-hover');
  await p.mouse.click(top.x, top.y); await p.waitForTimeout(80);
  step('4 edit + face', await S());
  await p.keyboard.press('e'); await p.mouse.move(top.x, top.y - 80, { steps: 6 }); await shot('08-extrude-live');
  await p.mouse.click(top.x, top.y - 80); await p.waitForTimeout(100);
  step('5 extrude', await S()); await shot('09-extruded');
  // 5. Edge mode + Alt hover loop preview + ctrl+R loop cut
  await p.keyboard.press('2'); let side = await W(2, -2, 1.5);
  await p.mouse.move(side.x, side.y); await p.keyboard.down('Alt'); await p.mouse.move(side.x + 1, side.y); await p.waitForTimeout(80); await shot('10-alt-loop'); await p.keyboard.up('Alt');
  await p.keyboard.press('Control+r'); let wallMid = await W(2, 0.4, 1.9);
  await p.mouse.move(wallMid.x, wallMid.y, { steps: 3 }); await p.mouse.wheel(0, -100); await p.waitForTimeout(60); await shot('11-loopcut-hover');
  step('6a hover target', await p.evaluate(() => ({ target: window.__studio.tools.t?.p.target, lines: window.__studio.toolPreview?.lines?.length })));
  await p.mouse.click(wallMid.x, wallMid.y);
  step('6b after click1', await p.evaluate(() => ({ locked: Boolean(window.__studio.tools.t?.locked), tool: window.__studio.tools.t?.id })));
  await p.mouse.move(wallMid.x + 40, wallMid.y, { steps: 4 }); await p.mouse.click(wallMid.x + 40, wallMid.y);
  step('6 loopcut', await S()); await shot('12-loopcut');
  // 6. G z 0.5 enter on selection
  await p.keyboard.press('g'); await p.keyboard.press('z'); await p.keyboard.type('0.5'); await shot('13-grab'); await p.keyboard.press('Enter');
  step('7 grab', await S());
  // 7. bevel an edge: select edge, ctrl+b, move, wheel
  let edge = await W(2, 2.8, 3.2);
  await p.mouse.click(edge.x, edge.y); await p.keyboard.press('Control+b'); await p.mouse.move(edge.x + 60, edge.y + 20, { steps: 5 }); await p.mouse.wheel(0, -100); await p.mouse.wheel(0, -100);
  await shot('14-bevel-live'); await p.mouse.click(edge.x + 60, edge.y + 20);
  step('8 bevel', await S()); await shot('15-bevel');
  // 8. X delete menu
  await p.keyboard.press('3'); await p.mouse.click(top.x, top.y - 40); await p.keyboard.press('x'); await p.waitForTimeout(100); await shot('16-delete-menu'); await p.keyboard.press('Escape');
  // 9. Undo x3 back, Tab, object move with W gizmo
  await p.keyboard.press('Tab');
  step('9 object', await S());
  await p.keyboard.press('Control+z'); await p.keyboard.press('Control+y');
  await shot('17-final');
  console.log(errors.length ? '\nERRORS\n' + errors.join('\n') : '\nno errors');
  await b.close();
})();
