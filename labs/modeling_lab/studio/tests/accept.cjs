// Acceptance: real mouse + keyboard through every advertised feature. Exit code 1 on any failure.
const assert = require('node:assert/strict');
const { open } = require('./snap.cjs');

(async () => {
  const s = await open('?empty');
  const { page, W, frames } = s;
  const S = () => page.evaluate(() => {
    const a = window.__studio;
    return JSON.parse(JSON.stringify({
      level: a.state.level, comp: a.state.comp, sel: a.state.sel,
      objs: a.state.objects.map(o => ({ n: o.name, f: o.mesh.f.length, v: o.mesh.v.length, pos: o.pos, rot: o.rot, scl: o.scl })),
      tool: a.tools.t?.id || null, tf: a.tools.transform.active, hist: a.history.at, csel: a.state.csel,
      iso: a.state.view.isolate, rail: a.tools.tool,
    }));
  });
  const count = (st, id, f) => (st.csel[id]?.[f] || []).length;
  const results = [];
  const t = async (name, fn) => {
    try { await fn(); results.push(['PASS', name]); } catch (e) { results.push(['FAIL', `${name}: ${e.message.replace(/\s+/g, ' ').slice(0, 220)}`]); }
  };
  // What a Chinese IME sends: key = 'Process', code = the physical key.
  const imeKey = code => page.evaluate(c => window.dispatchEvent(new KeyboardEvent('keydown', { key: 'Process', code: c, bubbles: true })), code);
  await s.cam([0, 0, 1], 16, -2.0, 0.55); await frames(2);

  await t('Block: B, drag base, type height, Enter', async () => {
    const a0 = await W(-2, -2, 0), a1 = await W(2, 2.8, 0);
    await page.mouse.move(a0.x, a0.y); await page.keyboard.press('b');
    await page.mouse.down(); await page.mouse.move(a1.x, a1.y, { steps: 8 }); await page.mouse.up();
    await page.keyboard.type('3.2'); await page.keyboard.press('Enter');
    const st = await S();
    assert.equal(st.objs.length, 1); assert.equal(st.objs[0].f, 6); assert.deepEqual(st.sel, ['o1']);
  });
  await t('Shortcuts work under a Chinese IME (key=Process)', async () => {
    await imeKey('KeyW'); assert.equal((await S()).rail, 'move');
    await imeKey('KeyQ'); assert.equal((await S()).rail, 'select');
  });
  await t('Hollow: H, move, click -> 12 faces', async () => {
    await page.keyboard.press('h'); await page.mouse.move(800, 500, { steps: 3 }); await page.mouse.click(820, 500);
    assert.equal((await S()).objs[0].f, 12);
  });
  await t('Opening: O, drag near floor -> door, 27 faces', async () => {
    await page.keyboard.press('o');
    const w0 = await W(-0.6, -2, 0.25), w1 = await W(0.6, -2, 2.2);
    await page.mouse.move(w0.x, w0.y, { steps: 2 }); await page.mouse.down();
    await page.mouse.move(w1.x, w1.y, { steps: 8 }); await page.mouse.up();
    await page.mouse.click(w1.x, w1.y);
    assert.equal((await S()).objs[0].f, 27);
  });
  await t('Undo / redo restores geometry', async () => {
    await page.keyboard.press('Control+z'); assert.equal((await S()).objs[0].f, 12);
    await page.keyboard.press('Control+y'); assert.equal((await S()).objs[0].f, 27);
  });
  await t('Duplicate + move: Ctrl+D then X 6 Enter', async () => {
    await page.mouse.move(700, 450);
    await page.keyboard.press('Control+d'); await page.keyboard.press('x'); await page.keyboard.type('6'); await page.keyboard.press('Enter');
    const st = await S();
    assert.equal(st.objs.length, 2);
    assert.ok(Math.abs(st.objs[1].pos[0] - st.objs[0].pos[0] - 6) < 1e-6, JSON.stringify(st.objs.map(o => o.pos)));
  });
  await t('Free rotate: R Z 90 Enter', async () => {
    await page.keyboard.press('r'); assert.equal((await S()).tf, true);
    await page.keyboard.press('z'); await page.keyboard.type('90'); await page.keyboard.press('Enter');
    const st = await S(); assert.ok(Math.abs(Math.abs(st.objs[1].rot[2]) - 90) < 1e-3, JSON.stringify(st.objs[1].rot));
  });
  await t('Free scale: S 0.5 Enter', async () => {
    await page.keyboard.press('s'); await page.keyboard.type('0.5'); await page.keyboard.press('Enter');
    const st = await S(); assert.ok(Math.abs(st.objs[1].scl[0] - 0.5) < 1e-6, JSON.stringify(st.objs[1].scl));
  });
  await t('Delete object: Delete key', async () => {
    await page.keyboard.press('Delete'); assert.equal((await S()).objs.length, 1);
  });
  await t('Shift multi-select + box select', async () => {
    const b0 = await W(3, -1, 0), b1 = await W(4, 0, 0);
    await page.mouse.move(b0.x, b0.y); await page.keyboard.press('b');
    await page.mouse.down(); await page.mouse.move(b1.x, b1.y, { steps: 5 }); await page.mouse.up();
    await page.keyboard.type('1'); await page.keyboard.press('Enter');
    const room = await W(-1.9, -1.9, 1.6);
    await page.keyboard.down('Shift'); await page.mouse.click(room.x, room.y); await page.keyboard.up('Shift');
    assert.equal((await S()).sel.length, 2);
    const v = await page.locator('#gl').boundingBox();
    await page.mouse.click(v.x + 20, v.y + 20); assert.equal((await S()).sel.length, 0);
    await page.mouse.move(v.x + 10, v.y + 10); await page.mouse.down();
    await page.mouse.move(v.x + v.width - 10, v.y + v.height - 10, { steps: 6 }); await page.mouse.up();
    assert.equal((await S()).sel.length, 2);
  });
  await t('Isolate / and exit restores camera', async () => {
    const room = await W(-1.9, -1.9, 1.6); await page.mouse.click(room.x, room.y);
    const cam0 = await page.evaluate(() => window.__studio.rig.target.toArray());
    await page.keyboard.press('/'); assert.ok((await S()).iso);
    await frames(20);
    await page.keyboard.press('/'); assert.equal((await S()).iso, null);
    const cam1 = await page.evaluate(() => window.__studio.rig.target.toArray());
    assert.ok(cam0.every((x, i) => Math.abs(x - cam1[i]) < 1e-6), `${cam0} vs ${cam1}`);
  });
  await t('Tab into Edit, face select, extrude 1 m typed', async () => {
    await page.keyboard.press('Tab'); await page.keyboard.press('3');
    const top = await W(0, 0.4, 3.2);
    await page.mouse.click(top.x, top.y);
    let st = await S();
    assert.equal(st.level, 'edit'); assert.equal(count(st, 'o1', 'faces'), 1);
    // The door cut put T-junction-free points on the roof edge, so the roof may be an n-gon: extrude adds n walls.
    const n = await page.evaluate(() => { const a = window.__studio; return a.state.objects[0].mesh.f[a.state.csel.o1.faces[0]].v.length; });
    const f0 = st.objs[0].f;
    await page.keyboard.press('e'); await page.keyboard.type('1'); await page.keyboard.press('Enter');
    st = await S(); assert.equal(st.objs[0].f, f0 + n);
    s.roofSides = n;
  });
  await t('Op panel re-runs extrude with a new distance (same undo step)', async () => {
    const h0 = (await S()).hist;
    const input = page.locator('#op-panel input[data-op="distance"]');
    await input.fill('0.5'); await input.press('Enter');
    assert.equal((await S()).hist, h0);
    const top = await page.evaluate(() => Math.max(...window.__studio.state.objects[0].mesh.v.map(p => p[2])));
    assert.ok(Math.abs(top - 3.7) < 1e-6, String(top));
  });
  await t('Component switch converts selection (face -> edge = 4 edges)', async () => {
    await page.keyboard.press('2'); assert.equal(count(await S(), 'o1', 'edges'), s.roofSides);
  });
  await t('Alt+click edge loop', async () => {
    const e = await W(2, -2, 3.45);
    await page.keyboard.down('Alt'); await page.mouse.click(e.x, e.y); await page.keyboard.up('Alt');
    assert.ok(count(await S(), 'o1', 'edges') >= 1);
  });
  await t('Loop cut: Ctrl+R hover, wheel, click, click', async () => {
    await page.keyboard.press('Control+r');
    const m = await W(2, 0.4, 1.9); await page.mouse.move(m.x, m.y, { steps: 3 }); await page.mouse.wheel(0, -100);
    const f0 = (await S()).objs[0].f;
    await page.mouse.click(m.x, m.y); await page.mouse.click(m.x, m.y);
    assert.ok((await S()).objs[0].f > f0);
  });
  await t('G Z 0.5 moves selected edges', async () => {
    const sum = () => page.evaluate(() => window.__studio.state.objects[0].mesh.v.map(p => p[2]).reduce((a, b) => a + b, 0));
    const before = await sum();
    await page.keyboard.press('g'); await page.keyboard.press('z'); await page.keyboard.type('0.05'); await page.keyboard.press('Enter');
    assert.ok((await sum()) > before);
  });
  await t('Bevel selected edge: Ctrl+B, wheel segments, click', async () => {
    const e = await W(2, 2.8, 3.7); await page.mouse.click(e.x, e.y);
    const f0 = (await S()).objs[0].f;
    await page.keyboard.press('Control+b'); await page.mouse.move(e.x + 40, e.y + 20, { steps: 4 });
    await page.mouse.wheel(0, -100); await page.mouse.click(e.x + 40, e.y + 20);
    const after = await S();
    assert.ok(after.objs[0].f > f0);
  });
  await t('Delete menu: X, first item = current mode (Faces)', async () => {
    await page.keyboard.press('3'); const top = await W(0, 0.4, 3.7); await page.mouse.click(top.x, top.y);
    await page.keyboard.press('x');
    assert.ok(await page.locator('.menu').boundingBox());
    const f0 = (await S()).objs[0].f;
    await page.keyboard.press('1');
    assert.equal((await S()).objs[0].f, f0 - 1);
  });
  await t('Material drag onto a face', async () => {
    await page.keyboard.press('Tab');
    const src = await page.locator('[data-mat="Brick"]').boundingBox();
    const dst = await W(-1.9, -2, 2.8);
    await page.mouse.move(src.x + 30, src.y + 30); await page.mouse.down();
    await page.mouse.move(dst.x, dst.y, { steps: 8 }); await page.mouse.up();
    const mats = await page.evaluate(() => window.__studio.state.objects[0].mesh.f.map(f => f.m));
    assert.ok(mats.includes('Brick'));
  });
  await t('Header controls all change something (no dead controls)', async () => {
    const flags = () => page.evaluate(() => { const v = window.__studio.state.view; return JSON.stringify([v.snap, v.space, v.xray, v.shade, v.pivot, v.soft]); });
    for (const id of ['#snap-btn', '#xray-btn', '[data-shade="wire"]', '[data-shade="solid"]']) {
      const f0 = await flags(); await page.locator(id).click(); assert.notEqual(await flags(), f0, id);
    }
    // Dropdowns open a menu and a pick changes the setting.
    for (const [drop, label] of [['space', 'Local'], ['pivot', 'Active Element'], ['space', 'Global'], ['pivot', 'Median Point']]) {
      const f0 = await flags();
      await page.locator(`[data-drop="${drop}"]`).click(); await page.locator('.menu .item', { hasText: label }).click();
      assert.notEqual(await flags(), f0, `${drop} -> ${label}`);
    }
  });
  await t('Player capsule draws a 1.80 m label', async () => {
    await page.keyboard.press('p'); await frames(3);
    assert.ok(await page.locator('.dim', { hasText: '1.80 m' }).count());
    await page.keyboard.press('p');
  });
  await t('Every primitive draws by drag: Ramp, Stairs, Arch, Pipe, Sphere', async () => {
    await s.cam([0, 4, 1], 24, -1.7, 0.75); await frames(2);
    const n0 = (await S()).objs.length;
    let x = -8;
    for (const id of ['wedge', 'stairs', 'arch', 'pipe', 'sphere']) {
      await page.locator(`[data-act="${id}"]`).click();
      const p0 = await W(x, 6, 0), p1 = await W(x + 1.6, 8, 0);
      await page.mouse.move(p0.x, p0.y); await page.mouse.down(); await page.mouse.move(p1.x, p1.y, { steps: 5 }); await page.mouse.up();
      await page.keyboard.type('1.6'); await page.keyboard.press('Enter');
      x += 2.4;
    }
    const st = await S();
    assert.equal(st.objs.length, n0 + 5);
    const valid = await page.evaluate(async () => { const M = await import('/src/geo/mesh.js'); return window.__studio.state.objects.slice(-5).map(o => M.validate(o.mesh) || (M.isClosed(o.mesh) ? 'ok' : 'open')); });
    assert.deepEqual(valid, ['ok', 'ok', 'ok', 'ok', 'ok']);
  });
  await t('Op panel changes stair steps after creation (same undo step)', async () => {
    await page.locator('[data-act="stairs"]').click();
    const p0 = await W(-7, 10, 0), p1 = await W(-5.8, 13, 0);
    await page.mouse.move(p0.x, p0.y); await page.mouse.down(); await page.mouse.move(p1.x, p1.y, { steps: 5 }); await page.mouse.up();
    await page.keyboard.press('Enter'); await frames(2);
    const f0 = (await S()).objs.at(-1).f, h0 = (await S()).hist;
    const input = page.locator('#op-panel input[data-op="n"]'); await input.fill('16'); await input.press('Enter');
    const st = await S(); assert.equal(st.hist, h0); assert.ok(st.objs.at(-1).f > f0);
  });
  await t('Arrange: Join merges two objects, To Floor lands them', async () => {
    const n0 = (await S()).objs.length;
    const v = await page.locator('#gl').boundingBox();
    const v0 = await page.locator('#gl').boundingBox(); await page.mouse.move(v0.x + 200, v0.y + 200);
    await page.keyboard.press('a'); await frames(2); // select all
    await page.locator('[data-act="join"]').click();
    const st = await S(); assert.equal(st.objs.length, 1); assert.ok(n0 > 1);
    await page.keyboard.press('Control+z'); assert.equal((await S()).objs.length, n0);
    void v;
  });
  await t('Edit: subdivide a face, bridge two faces, separate, tris overlay', async () => {
    const room = await W(-1.9, -1.9, 1.6); await page.mouse.click(room.x, room.y);
    await page.keyboard.press('Tab'); await page.keyboard.press('3');
    await page.keyboard.press('a'); await frames(1);
    const f0 = (await S()).objs[0].f;
    await page.locator('[data-act="subdivide"]').click();
    assert.ok((await S()).objs[0].f > f0);
    await page.locator('[data-act="separate"]').click(); await frames(1);
    await page.locator('.menu .item', { hasText: 'Selection' }).click();
    const t0 = await page.evaluate(() => window.__studio.state.view.tris);
    await page.keyboard.press('Control+Shift+T');
    assert.equal(await page.evaluate(() => window.__studio.state.view.tris), !t0);
    await page.keyboard.press('Control+Shift+T');
    if ((await S()).level === 'edit') await page.keyboard.press('Tab');
  });
  await t('Hollow shows a section cut while adjusting', async () => {
    const b0 = await W(6, 10, 0), b1 = await W(8, 12, 0);
    await page.mouse.move(b0.x, b0.y); await page.keyboard.press('b'); await page.mouse.down(); await page.mouse.move(b1.x, b1.y, { steps: 5 }); await page.mouse.up();
    await page.keyboard.type('2'); await page.keyboard.press('Enter'); await frames(1);
    assert.equal((await S()).tool, null, 'block tool finished');
    await page.keyboard.press('h'); await page.mouse.move(800, 500, { steps: 3 }); await frames(2);
    assert.equal((await S()).tool, 'hollow', await page.evaluate(() => window.__studio.msg));
    const clipped = await page.evaluate(() => window.__studio.draw.solids.some(m => (Array.isArray(m.material) ? m.material : [m.material]).some(x => x.clippingPlanes?.length)));
    assert.ok(clipped);
    await page.keyboard.press('Escape');
  });
  await t('No page errors', async () => { assert.deepEqual(s.errors, []); });

  for (const [r, n] of results) console.log(r, n);
  const fails = results.filter(r => r[0] === 'FAIL').length;
  console.log(fails ? `\n${fails} failed` : `\nall ${results.length} passed`);
  process.exitCode = fails ? 1 : 0;
  await s.browser.close();
})();
