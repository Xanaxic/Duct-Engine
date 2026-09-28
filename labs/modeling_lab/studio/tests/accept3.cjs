// v3 acceptance: context menus, header, origin / pivot edit, split, mirror, clip, knife, spin, sew, UV,
// soft selection, sculpt, files. Real mouse + keyboard; state read through window.__studio only.
const assert = require('node:assert/strict');
const { open } = require('./snap.cjs');

(async () => {
  const s = await open('?fresh');
  const { page, W, frames } = s;
  const A = fn => page.evaluate(fn);
  const names = () => A(() => window.__studio.state.objects.map(o => o.name));
  const faceCount = name => page.evaluate(n => window.__studio.state.objects.find(o => o.name.startsWith(n))?.mesh.f.length, name);
  const results = [];
  const t = async (name, fn) => {
    try { await fn(); results.push(['PASS', name]); } catch (e) { results.push(['FAIL', `${name}: ${e.message.replace(/\s+/g, ' ').slice(0, 200)}`]); }
    await page.keyboard.press('Escape'); await frames(1);
  };
  const clickObj = async p => { const q = await W(...p); await page.mouse.click(q.x, q.y); await frames(1); };
  await frames(3);

  await t('Right-click on an object selects it and opens its context menu', async () => {
    await s.cam([0, 0, 1.2], 18, -1.95, 0.42); await frames(2);
    await page.mouse.click(700, 150); // deselect by clicking empty sky
    const room = await W(-1.5, -2.4, 2.6);
    await page.mouse.click(room.x, room.y, { button: 'right' }); await frames(1);
    const items = await A(() => [...document.querySelectorAll('.menu .item')].map(i => i.innerText.split('\n')[0]));
    assert.ok(items.includes('Hollow') && items.includes('Set Origin…') && items.includes('Split'), items.join(','));
    assert.equal((await A(() => window.__studio.state.sel)).length, 1);
  });
  await t('Right-click drag flies instead of opening a menu', async () => {
    const cam0 = await A(() => window.__studio.r.camera.quaternion.toArray());
    await page.mouse.move(800, 400); await page.mouse.down({ button: 'right' }); await page.mouse.move(900, 420, { steps: 5 }); await page.mouse.up({ button: 'right' });
    assert.equal(await A(() => document.querySelectorAll('.menu').length), 0);
    assert.notDeepEqual(await A(() => window.__studio.r.camera.quaternion.toArray()), cam0);
  });
  await t('Edit-mode context menu lists component tools for the mode', async () => {
    await s.cam([0, 0, 1.2], 18, -1.95, 0.42); await frames(2);
    await clickObj([-1.5, -2.4, 2.6]);
    await page.keyboard.press('Tab'); await page.keyboard.press('2');
    await page.mouse.click(800, 400, { button: 'right' }); await frames(1);
    const items = await A(() => [...document.querySelectorAll('.menu .item')].map(i => i.innerText.split('\n')[0]));
    assert.ok(['Bevel', 'Loop Cut', 'Knife', 'Bridge', 'Sew', 'Spin'].every(x => items.includes(x)), items.join(','));
    await page.keyboard.press('Escape'); await page.keyboard.press('Tab');
  });
  await t('Soft selection header toggle and radius slider', async () => {
    await page.keyboard.press('Tab');
    await page.locator('#soft-btn').click();
    assert.equal(await A(() => window.__studio.state.view.soft), true);
    await page.locator('[data-drop="soft"]').click();
    await page.locator('.menu .slider input').fill('3');
    assert.equal(await A(() => window.__studio.state.view.softRadius), 3);
    await page.keyboard.press('Escape'); await page.locator('#soft-btn').click(); await page.keyboard.press('Tab');
  });
  await t('Soft selection drags neighbours on the terrain with falloff', async () => {
    await s.cam([0, 9, 0], 14, -1.6, 0.8); await frames(2);
    await clickObj([0, 9, 0]);
    await page.keyboard.press('Tab'); await page.keyboard.press('1');
    const c = await W(0, 9, 0); await page.mouse.click(c.x, c.y);
    await page.keyboard.press('o');
    await page.keyboard.press('g'); await page.keyboard.press('z'); await page.keyboard.type('1'); await page.keyboard.press('Enter');
    const zs = await A(() => { const o = window.__studio.state.objects.find(x => x.name.startsWith('Terrain')); return o.mesh.v.map(p => p[2]); });
    const moved = zs.filter(z => z > 1e-6).length;
    assert.ok(moved > 5, `${moved} vertices moved`);
    assert.ok(Math.max(...zs) <= 1 + 1e-6);
    await page.keyboard.press('o'); await page.keyboard.press('Tab');
  });
  await t('Sculpt: raise then smooth, one undo step, brush rings drawn', async () => {
    await clickObj([0, 9, 0]);
    const h0 = await A(() => window.__studio.history.at);
    await page.keyboard.press('Shift+s');
    const c = await W(2, 9, 0);
    await page.mouse.move(c.x, c.y); await frames(1);
    assert.ok(await A(() => window.__studio.draw.brushGroup?.children.length > 0), 'brush rings visible');
    await page.mouse.down(); await page.mouse.move(c.x + 80, c.y, { steps: 10 }); await page.mouse.up();
    await page.keyboard.press('3'); await page.mouse.down(); await page.mouse.move(c.x, c.y, { steps: 8 }); await page.mouse.up();
    await page.keyboard.press('Enter');
    assert.equal(await A(() => window.__studio.history.at), h0 + 1);
    assert.equal(await A(() => window.__studio.history.top.name), 'Sculpt');
  });
  await t('Sculpt brush: F sizes radius, Ctrl+F inner, Ctrl+wheel, stroke undo, RMB brush menu', async () => {
    await clickObj([0, 9, 0]);
    await page.keyboard.press('Shift+s');
    const c = await W(0, 9, 0);
    await page.mouse.move(c.x, c.y); await frames(1);
    const P = () => A(() => ({ ...window.__studio.tools.t.p }));
    const p0 = await P();
    // F: the ring edge pins under the cursor; moving outward grows it, a click sets it.
    await page.keyboard.press('f'); await frames(1);
    assert.ok(await A(() => Boolean(window.__studio.tools.t.adjust)), 'adjusting');
    await page.mouse.move(c.x + 90, c.y, { steps: 4 }); await page.mouse.down(); await page.mouse.up(); await frames(1);
    const p1 = await P();
    assert.ok(p1.radius > p0.radius * 1.2, `radius ${p0.radius} -> ${p1.radius}`);
    assert.equal(await A(() => window.__studio.tools.t.strokes), 0, 'setting a size does not paint');
    // Ctrl+F: inner ring; Esc restores it.
    await page.keyboard.press('Control+f'); await page.mouse.move(c.x + 30, c.y, { steps: 3 }); await frames(1);
    assert.notEqual((await P()).hardness, p1.hardness);
    await page.keyboard.press('Escape'); await frames(1);
    assert.equal((await P()).hardness, p1.hardness, 'Esc restores the inner ring');
    assert.ok(await A(() => window.__studio.tools.t?.id === 'sculpt'), 'Esc while sizing keeps sculpting');
    // Ctrl+wheel resizes, plain wheel still zooms.
    await page.keyboard.down('Control'); await page.mouse.wheel(0, -100); await page.keyboard.up('Control'); await frames(1);
    assert.ok((await P()).radius > p1.radius, 'Ctrl+wheel grows the radius');
    // Stroke undo keeps the session.
    const zBefore = await A(() => window.__studio.tools.t.cur.objects.find(o => o.name.startsWith('Terrain')).mesh.v.reduce((a, v) => a + v[2], 0));
    await page.keyboard.press('1'); // brush settings persist: the previous test left Smooth on
    await page.mouse.move(c.x, c.y); await page.mouse.down(); await page.mouse.move(c.x + 60, c.y, { steps: 6 }); await page.mouse.up();
    const z1 = await A(() => window.__studio.tools.t.cur.objects.find(o => o.name.startsWith('Terrain')).mesh.v.reduce((a, v) => a + v[2], 0));
    
    await page.keyboard.press('Control+z'); await frames(1);
    const z0 = await A(() => window.__studio.tools.t.cur.objects.find(o => o.name.startsWith('Terrain')).mesh.v.reduce((a, v) => a + v[2], 0));
    assert.ok(z1 > zBefore + 1e-6, 'stroke raised the terrain'); assert.ok(Math.abs(z0 - zBefore) < 1e-6, `Ctrl+Z undid the stroke ${zBefore} ${z1} ${z0}`);
    // Right-click: brush menu with sliders; the tool keeps running.
    await page.mouse.click(c.x, c.y, { button: 'right' }); await frames(1);
    assert.equal(await A(() => document.querySelectorAll('.menu .slider').length), 3);
    assert.ok(await A(() => window.__studio.tools.t?.id === 'sculpt'));
    await page.keyboard.press('Escape'); await frames(1);
    // Op panel shows range sliders.
    assert.equal(await A(() => document.querySelectorAll('#op-panel input[type=range]').length), 3);
    await page.keyboard.press('Escape'); await frames(1);
  });
  await t('Split breaks a joined object back into its parts', async () => {
    await s.cam([0, 0, 1.2], 18, -1.95, 0.42); await frames(2);
    await clickObj([5.2, 1.6, 1.6]);
    const crate = await W(4.6, -2.2, 0.5); await page.keyboard.down('Shift'); await page.mouse.click(crate.x, crate.y); await page.keyboard.up('Shift');
    await page.keyboard.press('Control+j'); await frames(1);
    const joined = (await names()).length;
    await page.keyboard.press('Control+Shift+j'); await frames(1);
    assert.equal((await names()).length, joined + 1);
  });
  await t('Mirror copy along Y from the op panel', async () => {
    await clickObj([0, -2.4, 2.6]);
    const n0 = (await names()).length;
    await page.keyboard.press('Control+m'); await frames(2);
    await page.locator('#op-panel [data-opt="mode:copy"]').click(); await frames(1);
    await page.locator('#op-panel [data-opt="axis:y"]').click(); await frames(1);
    assert.equal((await names()).length, n0 + 1);
    await page.keyboard.press('Control+z');
  });
  await t('Edit Pivot (D) moves only the origin', async () => {
    await clickObj([0, -2.4, 2.6]);
    const read = () => A(() => { const a = window.__studio, o = a.state.objects.find(x => x.id === a.state.sel.at(-1)); return { pos: o.pos, w: o.mesh.v[0].map((x, k) => +(x * o.scl[k] + o.pos[k]).toFixed(5)) }; });
    const b = await read();
    await page.keyboard.press('d');
    await page.keyboard.press('g'); await page.keyboard.press('x'); await page.keyboard.type('2'); await page.keyboard.press('Enter');
    const a = await read();
    await page.keyboard.press('d');
    assert.ok(Math.abs(a.pos[0] - b.pos[0] - 2) < 1e-6); assert.deepEqual(a.w, b.w);
  });
  await t('Set Origin to Center from the panel', async () => {
    await page.keyboard.press('Control+z');
    await clickObj([0, -2.4, 2.6]);
    await page.locator('[data-act="origin"]').first().click(); await frames(2);
    await page.locator('#op-panel [data-opt="where:center"]').click(); await frames(1);
    const z = await A(() => window.__studio.state.objects.find(o => o.id === window.__studio.state.sel.at(-1)).pos[2]);
    assert.ok(z > 1, `pivot z = ${z}`);
    await page.keyboard.press('Control+z');
  });
  await t('Clip (C): drag a line, keep front removes the back part', async () => {
    await s.cam([5.2, 1.6, 1.4], 7, -1.95, 0.3); await frames(2);
    await clickObj([5.2, 1.6, 1.6]);
    await page.keyboard.press('c');
    const a0 = await W(4.4, 1.6, 2.4), a1 = await W(6.0, 1.6, 1.0);
    await page.mouse.move(a0.x, a0.y); await page.mouse.down(); await page.mouse.move(a1.x, a1.y, { steps: 6 }); await page.mouse.up(); await frames(2);
    await page.locator('#op-panel [data-opt="keep:front"]').click();
    const n0 = (await names()).length;
    await page.keyboard.press('Enter');
    assert.equal((await names()).length, n0);
    const valid = await A(async () => { const M = await import('/src/geo/mesh.js'); const o = window.__studio.state.objects.find(x => x.name.startsWith('Pillar')); return [M.validate(o.mesh), M.isClosed(o.mesh)]; });
    assert.deepEqual(valid, ['', true]);
    await page.keyboard.press('Control+z');
  });
  await t('Knife (K) cuts new edges across the crate', async () => {
    await s.cam([4.6, -2.2, 0.6], 6, -1.95, 0.4); await frames(2);
    await clickObj([4.6, -2.2, 0.5]);
    await page.keyboard.press('Tab');
    const f0 = await faceCount('Crate');
    await page.keyboard.press('k');
    const k0 = await W(3.9, -2.8, 0.7), k1 = await W(5.3, -2.8, 0.3);
    await page.mouse.move(k0.x, k0.y); await page.mouse.down(); await page.mouse.move(k1.x, k1.y, { steps: 5 }); await page.mouse.up(); await page.keyboard.press('Enter');
    assert.ok((await faceCount('Crate')) > f0);
    assert.equal(await A(() => window.__studio.state.comp), 'edge');
  });
  await t('UV: Fit then Transform scale on selected faces', async () => {
    await page.keyboard.press('3'); await page.keyboard.press('a');
    await page.locator('#toolbox [data-act="uvFit"]').click();
    assert.equal(await A(() => window.__studio.state.objects.find(o => o.name.startsWith('Crate')).mesh.f[0].uv?.mode), 'fit');
    await page.keyboard.press('u'); await frames(2);
    await page.locator('#op-panel input[data-op="su"]').fill('0.5'); await page.locator('#op-panel input[data-op="su"]').press('Enter');
    await page.keyboard.press('Enter');
    assert.equal(await A(() => window.__studio.state.objects.find(o => o.name.startsWith('Crate')).mesh.f[0].uv?.scale[0]), 0.5);
    await page.keyboard.press('Tab');
  });
  await t('Spin selected edges around the pivot makes a lathe surface', async () => {
    if (await A(() => window.__studio.state.level) === 'edit') await page.keyboard.press('Tab');
    await s.cam([4.6, -2.2, 0.6], 6, -1.95, 0.4); await frames(2);
    await clickObj([4.6, -2.2, 0.5]);
    const f0 = await A(() => window.__studio.state.objects.find(o => o.id === window.__studio.state.sel.at(-1)).mesh.f.length);
    await page.keyboard.press('Tab'); await page.keyboard.press('2');
    await page.keyboard.press('Alt+a'); await page.keyboard.press('a'); await frames(2); // clear, then select all edges
    const dbg0 = await A(() => { const a = window.__studio; return { level: a.state.level, comp: a.state.comp, sel: a.state.sel, edges: a.state.csel[a.state.sel.at(-1)]?.edges.length, tool: a.tools.t?.id, reason: a.actionReason('spin') }; });
    await page.locator('#toolbox [data-act="spin"]').click(); await frames(1);
    const dbg1 = await A(() => ({ tool: window.__studio.tools.t?.id, msg: window.__studio.msg }));
    await page.keyboard.press('Enter');
    const f1 = await A(() => window.__studio.state.objects.find(o => o.id === window.__studio.state.sel.at(-1)).mesh.f.length);
    assert.ok(f1 > f0, `${f0} -> ${f1} ${JSON.stringify(dbg0)} ${JSON.stringify(dbg1)}`);
    await page.keyboard.press('Control+z'); await page.keyboard.press('Tab');
  });
  await t('Save round trip keeps the scene and clears the unsaved marker', async () => {
    const r = await A(async () => { const io = await import('/src/io.js'); const a = window.__studio; const n = a.state.objects.length; io.applyLoaded(a, io.parse(io.serialize(a)), 'Level'); return [n, a.state.objects.length, a.isDirty()]; });
    assert.equal(r[0], r[1]); assert.equal(r[2], false);
    await frames(2);
    assert.equal(await A(() => document.querySelector('#dirty').classList.contains('hidden')), true);
  });
  await t('Header menus: File has Save / Open / Export', async () => {
    await page.locator('[data-menu="file"]').click(); await frames(1);
    const items = await A(() => [...document.querySelectorAll('.menu .item')].map(i => i.innerText.split('\n')[0]));
    assert.ok(['Save', 'Open…', 'Save As…', 'Export OBJ…'].every(x => items.includes(x)), items.join(','));
  });
  await t('Shading cycles with Z and the header buttons', async () => {
    const shade = () => A(() => window.__studio.state.view.shade);
    const s0 = await shade(); await page.mouse.move(800, 400); await page.keyboard.press('z');
    assert.notEqual(await shade(), s0);
    await page.locator('[data-shade="solid"]').click(); assert.equal(await shade(), 'solid');
  });
  await t('Vertex snap: moving the crate lands its corner exactly on the pillar corner', async () => {
    if (await A(() => window.__studio.state.level) === 'edit') await page.keyboard.press('Tab');
    await s.cam([4.9, -0.3, 0.8], 9, -1.95, 0.45); await frames(2);
    await page.locator('[data-drop="snap"]').click(); await page.locator('.menu .item', { hasText: 'Snap to Vertex' }).click();
    await clickObj([4.6, -2.2, 0.5]);
    const corner = await A(() => { const a = window.__studio, o = a.state.objects.find(x => x.name.startsWith('Pillar')); return o.mesh.v.map(p => p.map((c, k) => c * o.scl[k] + o.pos[k])).find(p => p[2] < 1e-6 && p[1] < 1.4); });
    const target = await W(...corner);
    const start = await A(() => { const a = window.__studio, o = a.state.objects.find(x => x.id === a.state.sel.at(-1)); return o.mesh.v.map(p => p.map((c, k) => c + o.pos[k])).reduce((b, p) => (!b || p[2] + p[1] > b[2] + b[1] ? p : b), null); });
    const from = await W(...start);
    await page.mouse.move(from.x, from.y); await page.keyboard.press('g');
    await page.mouse.move(target.x, target.y, { steps: 8 }); await frames(1);
    assert.ok(await A(() => Boolean(window.__studio.snapTarget)), 'snap marker shown');
    await page.mouse.click(target.x, target.y);
    const hit = await page.evaluate(c => { const a = window.__studio, o = a.state.objects.find(x => x.id === a.state.sel.at(-1)); return o.mesh.v.some(p => p.every((q, k) => Math.abs(q + o.pos[k] - c[k]) < 1e-6)); }, corner);
    assert.ok(hit, 'a crate vertex sits exactly on the pillar corner');
    await page.locator('[data-drop="snap"]').click(); await page.locator('.menu .item', { hasText: 'Snap to Grid' }).click();
  });
  await t('Hotspot (Shift+U): whole object gets the trim sheet, each face a fitting rect', async () => {
    if (await A(() => window.__studio.state.level) === 'edit') await page.keyboard.press('Tab');
    await s.cam([0, 0, 1.2], 18, -1.95, 0.42); await frames(2);
    await clickObj([0, -2.4, 2.6]);
    await page.keyboard.press('Shift+u'); await frames(2);
    const r = await A(async () => {
      const a = window.__studio, H = await import('/src/geo/hotspot.js'), D = await import('/src/doc.js');
      const o = a.state.objects.find(x => x.id === a.state.sel.at(-1)), W = D.worldVerts(o);
      return { mats: [...new Set(o.mesh.f.map(f => f.m))], modes: [...new Set(o.mesh.f.map(f => f.uv?.mode))], rects: [...new Set(o.mesh.f.map(f => H.hotspotUV(W, f).rect.name))], shade: a.state.view.shade };
    });
    assert.deepEqual(r.mats, ['Trim Sheet']); assert.deepEqual(r.modes, ['hotspot']);
    assert.ok(r.rects.length >= 2, `faces use several hotspot rects: ${r.rects}`);
    assert.equal(r.shade, 'material');
    await page.keyboard.press('Control+z'); await page.locator('[data-shade="solid"]').click();
  });
  await t('Toolbox: nothing is highlighted while no tool runs; the running tool is', async () => {
    await page.keyboard.press('Escape'); await frames(1);
    assert.equal(await A(() => document.querySelectorAll('#toolbox .tool.on').length), 0);
    await page.keyboard.press('b'); await frames(1);
    assert.deepEqual(await A(() => [...document.querySelectorAll('#toolbox .tool.on')].map(b => b.dataset.act)), ['block']);
    await page.keyboard.press('Escape'); await frames(1);
  });
  await t('No page errors', async () => { assert.deepEqual(s.errors, []); });

  for (const [r, n] of results) console.log(r, n);
  const fails = results.filter(r => r[0] === 'FAIL').length;
  console.log(fails ? `\n${fails} failed` : `\nall ${results.length} passed`);
  process.exitCode = fails ? 1 : 0;
  await s.browser.close();
})();
