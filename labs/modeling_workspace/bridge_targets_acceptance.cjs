async (page) => {
  const checks = [], errors = [];
  page.on('pageerror', e => errors.push(e.stack));
  const check = (name, ok) => { if (!ok) throw Error(name); checks.push(name); };
  const state = () => page.evaluate(() => modelingProbe.state());
  const history = () => page.evaluate(() => modelingProbe.history());
  await page.goto('http://127.0.0.1:4387');
  await page.waitForFunction(() => window.modelingProbe);
  await page.setViewportSize({ width: 1440, height: 1000 });
  await page.locator('#selection-menu-toggle').click();
  await page.locator('#select-all').click();
  await page.locator('#delete').click();
  await page.locator('[data-tab=create]').click();
  await page.locator('[data-primitive=plane]').click();
  const rect = await page.locator('#scene-canvas').boundingBox();
  await page.mouse.click(rect.x + rect.width * .5, rect.y + rect.height * .55);
  await page.keyboard.press('Escape');
  const ids = [];
  for (let i = 0; i < 3; i++) {
    if (i) {
      const prior = new Set((await state()).objects.map(o => o.id));
      await page.locator('#duplicate').click();
      const copy = (await state()).objects.find(o => !prior.has(o.id));
      check(`Duplicate ${i} keeps original selected`, !!copy && (await state()).active === ids[i - 1]);
      await page.locator(`[data-object="${copy.id}"]`).click();
    }
    for (const [axis, value] of [['X', (i - 1) * 3], ['Y', 0], ['Z', i * 2]]) {
      const field = page.getByLabel('Position ' + axis, { exact: true });
      await field.fill(String(value));
      await field.press('Enter');
    }
    ids.push((await state()).active);
  }
  await page.locator('#frame-all').click();
  await page.locator('#viewport').focus();
  await page.keyboard.press('a');
  await page.locator('[data-mode=modeling]').click();
  await page.locator('[data-domain=face]').click();
  const pick = async id => {
    const points = await page.evaluate(id => modelingProbe.projectedVertices(id), id);
    const p = points.reduce((a, b) => ({ x: a.x + b.x / points.length, y: a.y + b.y / points.length }), { x: 0, y: 0 });
    await page.keyboard.down('Shift');
    await page.mouse.click(rect.x + p.x, rect.y + p.y);
    await page.keyboard.up('Shift');
  };
  for (const id of ids) await pick(id);
  check('Three objects are selected before Bridge', (await state()).objects.length === 3 && Object.keys((await state()).components).length === 3);
  const count = (await history()).past.length;
  await page.locator('[data-tool=bridge]').click();
  check('Three-object Bridge commits once using Sequence',
    (await state()).objects.length === 1 && !(await history()).preview &&
    (await history()).past.length === count + 1 &&
    await page.locator('#operation-properties [data-param=connect]').inputValue() === 'sequence');
  check('Zero cuts hides dependent curve fields',
    await page.locator('#operation-properties [data-param=curve]').count() === 0 &&
    await page.locator('#operation-properties [data-param=profile]').count() === 0);
  await page.locator('#operation-properties [data-param=cuts]').fill('1');
  await page.locator('#operation-properties [data-param=cuts]').press('Enter');
  check('Adding cuts exposes curve controls without another history step',
    await page.locator('#operation-properties [data-param=curve]').isVisible() &&
    (await history()).past.length === count + 1);
  const beforeFailure = await state(), beforeHistory = await history();
  await page.locator('#operation-properties [data-param=connect]').selectOption('pairs');
  check('Odd Pairwise revision fails without changing selection or history',
    JSON.stringify((await state()).objects) === JSON.stringify(beforeFailure.objects) &&
    JSON.stringify((await state()).components) === JSON.stringify(beforeFailure.components) &&
    JSON.stringify((await history()).past) === JSON.stringify(beforeHistory.past));
  check('Odd Pairwise reports the original failure',
    (await page.locator('#status-hint').textContent()).includes('Pairwise connection needs an even number of boundaries.'));
  await page.locator('#viewport').focus();
  await page.keyboard.press('Control+z');
  check('Undo restores all three independent objects', (await state()).objects.length === 3);
  check('No browser errors', !errors.length);
  return { passed: checks.length, checks, errors };
}
