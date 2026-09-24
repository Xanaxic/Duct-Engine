async (page) => {
  page.setDefaultTimeout(10000);
  const errors = [], checks = [];
  page.on('pageerror', error => errors.push(error.stack));
  const check = (name, ok) => { if (!ok) throw new Error(name + ': ' + JSON.stringify(errors)); checks.push(name); };
  const state = () => page.evaluate(() => modelingProbe.state());
  const history = () => page.evaluate(() => modelingProbe.history());
  const mesh = async () => { const s = await state(); return JSON.stringify(s.objects); };
  await page.setViewportSize({width: 1440, height: 960});
  await page.goto('http://127.0.0.1:4387');
  await page.waitForFunction(() => window.modelingProbe);
  check('Object excludes geometry tools and last modeling operation', await page.locator('#modeling-tools').isHidden() && await page.locator('#operation-properties').isHidden());
  await page.locator('[data-mode="modeling"]').click();
  await page.locator('#modeling-tools [data-tool="extrude"]').click();
  const points = await page.evaluate(() => modelingProbe.projectedVertices());
  const box = await page.locator('#scene-canvas').boundingBox();
  await page.mouse.click(box.x + points.slice(4).reduce((s,p) => s+p.x,0)/4, box.y + points.slice(4).reduce((s,p) => s+p.y,0)/4);
  const before = await mesh();
  check('Edit no longer duplicates selection commands', await page.locator('#tab-edit #select-all, #tab-edit #select-loop').count() === 0);
  check('Selecting a face exposes no current operation form',
    await page.locator('#operation-properties').isHidden() && await page.locator('#operation-overlay').count() === 0);
  await page.locator('#viewport').focus(); await page.keyboard.press('Shift+e');
  check('Extrusion modal previews from the selected face without history',
    (await history()).preview && (await history()).past.length === 0 &&
    await page.locator('#operation-properties').isHidden());
  await page.keyboard.type('0.6');
  check('Typed modal distance previews geometry without history',
    await mesh() !== before && (await history()).past.length === 0);
  await page.keyboard.press('Enter');
  check('Extrusion commits one step and exposes parameters in dock', (await history()).past.length === 1 && await page.locator('#operation-properties').isVisible());
  check('Completed extrusion has only Last operation',
    await page.locator('#operation-properties h3').textContent() === 'LAST OPERATION' &&
    await page.locator('#operation-overlay').count() === 0);
  const first = await mesh();
  const distance = page.locator('#operation-properties [data-param="distance"]');
  await distance.fill('0.9');
  check('Dock input previews change without another operation', (await history()).preview && (await history()).past.length === 1 && await mesh() !== first);
  await distance.press('Escape');
  check('Escape restores committed result exactly', await mesh() === first && !(await history()).preview);
  await distance.fill('0.8'); await distance.press('Enter');
  check('Editing result replaces same history step', (await history()).past.length === 1 && !(await history()).preview && await mesh() !== first);
  const revised = await mesh();
  await page.locator('#viewport').focus(); await page.keyboard.press('Control+z');
  check('Undo returns to source before extrusion', await mesh() === before);
  await page.keyboard.press('Control+Shift+z');
  check('Redo restores revised extrusion', await mesh() === revised);
  await page.locator('.tool-rail [data-tool="select"]').click();
  check('Switching tool retires Last operation', await page.locator('#operation-properties').isHidden());
  await page.locator('[data-domain="vertex"]').click();
  check('Changing domain leaves the committed extrusion intact',
    (await state()).domain === 'vertex' && await mesh() === revised &&
    await page.locator('#operation-properties').isHidden());
  await page.locator('[data-domain="face"]').click();
  await page.locator('#modeling-tools [data-tool="extrude"]').click();
  check('Starting next extrusion keeps the committed history', (await history()).past.length === 1 && !(await history()).preview);
  await page.locator('#viewport').focus(); await page.keyboard.press('Shift+e');
  await page.keyboard.type('0.25'); await page.keyboard.press('Enter');
  check('Calling tool again produces a separate operation', (await history()).past.length === 2);
  await page.screenshot({path:'output/playwright/modeling-workspace/rebuilt-workspace.png'});
  await page.locator('[data-mode="object"]').click();
  check('Returning to Object removes modeling controls', await page.locator('#operation-properties').isHidden() && await page.locator('#modeling-tools').isHidden());
  await page.locator('[data-mode="modeling"]').click();
  await page.setViewportSize({width:1100,height:760});
  check('Dock fields fit narrow workspace', await page.locator('#operation-properties').evaluate(el => el.scrollWidth <= el.clientWidth));
  await page.screenshot({path:'output/playwright/modeling-workspace/rebuilt-compact.png'});
  await page.setViewportSize({width:1440,height:960});
  await page.goto('http://127.0.0.1:4387');
  await page.waitForFunction(() => window.modelingProbe);
  await page.locator("#selection-menu-toggle").click(); await page.locator('#select-all').click(); await page.locator('#delete').click();
  await page.locator('[data-tab="create"]').click();
  await page.locator('[data-primitive="box"]').click();
  let rect = await page.locator('#scene-canvas').boundingBox();
  await page.mouse.click(rect.x+rect.width*.5, rect.y+rect.height*.58);
  await page.keyboard.press('Escape');
  check('Create places one real box', (await state()).objects.length === 1);
  await page.locator('[data-mode="modeling"]').click();
  await page.locator('[data-domain="edge"]').click();
  await page.locator("#selection-menu-toggle").click(); await page.locator('#select-all').click();
  const startCount = (await history()).past.length;
  await page.locator('#modeling-tools [data-tool="bevel"]').click();
  check('Bevel tool awaits a gesture without a current-operation form',
    await page.locator('#operation-overlay').count() === 0 && !(await history()).preview);
  await page.locator('#viewport').focus(); await page.keyboard.press('Control+b');
  check('Bevel begins as a zero-width live operation', await page.evaluate(() => modelingProbe.bevel().modal !== null && modelingProbe.bevel().preview.width === 0));
  await page.keyboard.type('0.15');
  await page.mouse.move(rect.x+rect.width*.5,rect.y+rect.height*.5);
  await page.mouse.wheel(0,-120);
  check('Bevel wheel changes segments during gesture', await page.evaluate(() => modelingProbe.bevel().preview.segments === 3));
  await page.keyboard.press('Enter');
  const width = page.locator('#operation-properties [data-param="width"]');
  check('Bevel commits with editable width in dock', await width.isVisible());
  await width.fill('0.2'); await width.press('Enter');
  check('Bevel dock adjustment replaces one step', (await history()).past.length === startCount+1 && await page.evaluate(() => modelingProbe.bevel().recent.width === .2));
  await page.screenshot({path:'output/playwright/modeling-workspace/rebuilt-bevel.png'});
  await page.locator('#viewport').focus(); await page.keyboard.press('Control+z');
  await page.locator('#modeling-tools [data-tool="loopCut"]').click();
  const vertices = await page.evaluate(() => modelingProbe.projectedVertices());
  const edges = await page.evaluate(async () => {
    const {edgesOf} = await import('./document.js'); const s=modelingProbe.state();
    return edgesOf(s.objects.find(o => o.id===s.active));
  });
  let found = false;
  for (const [a,b] of edges) {
    await page.mouse.move(rect.x+(vertices[a].x+vertices[b].x)/2,rect.y+(vertices[a].y+vertices[b].y)/2);
    if (await page.evaluate(() => !!modelingProbe.loopCut().hover)) { found=true; break; }
  }
  check('Loop cut previews a valid ring under pointer', found);
  await page.mouse.wheel(0,-120);
  await page.mouse.down(); await page.mouse.up();
  const cuts = page.locator('#operation-properties [data-param="count"]');
  check('Loop cut click commits and exposes result parameters', await cuts.isVisible());
  await cuts.fill('3'); await cuts.press('Enter');
  check('Cut count can be revised without another history step', (await history()).past.length === startCount+1 && await page.evaluate(() => modelingProbe.loopCut().recent.count === 3));
  await page.screenshot({path:'output/playwright/modeling-workspace/rebuilt-loop-cut.png'});
  check('No page exceptions', errors.length === 0);
  return {passed:checks.length,checks,errors};
}
