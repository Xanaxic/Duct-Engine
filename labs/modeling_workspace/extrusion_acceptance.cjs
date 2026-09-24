// Geometry breadth lives in extrusion_checks.mjs; this suite drives the shared UI.
async (page) => {
  page.setDefaultTimeout(10000);
  const checks = [], errors = [];
  page.on('pageerror', error => errors.push(error.message));
  const check = (name, ok) => { if (!ok) throw new Error(name); checks.push(name); };
  const state = () => page.evaluate(() => modelingProbe.state());
  const history = () => page.evaluate(() => modelingProbe.history());
  const mesh = async () => (await state()).objects[0];
  const field = key => page.locator(`#operation-properties [data-param=${key}]:visible`);
  const tool = name => page.locator(`.tool-rail [data-tool="${name}"]`).click();
  const selectFace = async index => {
    const object = await mesh(), points = await page.evaluate(() => modelingProbe.projectedVertices());
    const face = object.faces[index], r = await page.locator('#scene-canvas').boundingBox();
    await page.mouse.click(r.x+face.reduce((s,i)=>s+points[i].x,0)/face.length,r.y+face.reduce((s,i)=>s+points[i].y,0)/face.length);
  };
  await page.setViewportSize({width:1440,height:960});
  await page.goto('http://127.0.0.1:4387');
  await page.waitForFunction(()=>window.modelingProbe);
  await page.locator("#selection-menu-toggle").click(); await page.locator('#select-all').click(); await page.locator('#delete').click();
  await page.locator('[data-tab=create]').click(); await page.locator('[data-primitive=plane]').click();
  const r = await page.locator('#scene-canvas').boundingBox();
  await page.mouse.click(r.x+r.width*.5,r.y+r.height*.58);
  await page.keyboard.press('Escape');
  const plane = await mesh();
  check('Plane is a real open quad',plane.vertices.length===4 && plane.faces.length===1);
  await page.locator('[data-mode=modeling]').click();
  await tool('extrude');
  check('Empty selection does not display an instructional panel',await page.locator('#operation-overlay').count()===0);
  await selectFace(0);
  check('Face selection exposes no current-operation form',
    await page.locator('#operation-overlay').count()===0 && await page.locator('#operation-properties').isHidden());
  await page.locator('#viewport').focus();await page.keyboard.press('Shift+e');
  await page.keyboard.type('1');
  check('Distance previews actual solid geometry', (await mesh()).vertices.length===8 && (await mesh()).faces.length===6 && (await history()).preview);
  await page.keyboard.press('Enter');
  const committed = JSON.stringify(await state()), n = (await history()).past.length;
  check('Commit exposes only Last operation in the dock',await page.locator('#operation-overlay').count()===0 && await page.locator('#operation-properties .operation-form').isVisible());
  await field('distance').fill('1.5'); await field('distance').press('Escape');
  check('Escape cancels only the revision',JSON.stringify(await state())===committed && (await history()).past.length===n);
  await field('closed').selectOption('false');
  check('Surface output removes just the bottom cap in the same step',(await mesh()).faces.length===5 && (await history()).past.length===n && !(await history()).preview);
  await field('closed').selectOption('true');
  check('Solid output rebuilds from original quad',(await mesh()).faces.length===6 && (await history()).past.length===n);
  await field('distance').fill('1.25'); await field('distance').press('Enter');
  check('One-face extrusion omits irrelevant method choice',await field('style').count()===0);
  await page.locator('#undo').click();
  check('Undo reaches exact source plane',JSON.stringify(await mesh())===JSON.stringify(plane));
  await page.locator('#redo').click();
  await tool('extrude');
  await page.locator('#viewport').focus();await page.keyboard.press('Shift+e');
  await page.keyboard.type('.5');await page.keyboard.press('Enter');
  check('Extruding a solid face has no output cap option',await field('closed').count()===0);
  const second = JSON.stringify(await state()), secondN=(await history()).past.length;
  check('New extrusion appends one ring and one history step',(await mesh()).faces.length===10 && secondN===n+1);
  await field('distance').fill('10001');
  check('Invalid revision exposes local failure without damaged geometry',JSON.stringify((await state()).objects)===JSON.stringify(JSON.parse(second).objects) && await page.locator('#operation-properties .operation-error').isVisible());
  await field('distance').press('Escape');
  check('Invalid revision can be cancelled exactly',JSON.stringify(await state())===second && (await history()).past.length===secondN);
  await tool('extrude'); await page.locator("#selection-menu-toggle").click(); await page.locator('#select-all').click();
  const shell=await mesh(), shellN=(await history()).past.length;
  await page.locator('#viewport').focus();await page.keyboard.press('Shift+e');
  check('Closed-shell extrusion infers Individual and starts without deformation',
    JSON.stringify(await mesh())===JSON.stringify(shell) &&
    (await history()).preview && (await history()).past.length===shellN);
  await page.keyboard.type('.15');
  check('Individual method previews every selected face',(await mesh()).faces.length===shell.faces.length*5);
  await page.keyboard.press('Enter');
  check('Individual method commits through the same owner',
    (await history()).past.length===shellN+1 && !(await history()).preview &&
    await field('style').inputValue()==='individual');
  const individual=JSON.stringify(await state()), individualHistory=await history();
  await field('style').selectOption('region');
  check('Last Region failure leaves Individual result and history intact',
    JSON.stringify(await state())===individual &&
    JSON.stringify((await history()).past)===JSON.stringify(individualHistory.past));
  await field('style').selectOption('individual');
  check('Last Individual remains one undo step',(await history()).past.length===shellN+1);
  await page.locator('#undo').click();
  check('Undo individual extrusion restores original shell',JSON.stringify(await mesh())===JSON.stringify(shell));
  await page.locator('[data-mode=object]').click();
  check('Object hides both operation surfaces',await page.locator('#operation-overlay').isHidden() && await page.locator('#operation-properties').isHidden());
  await page.locator('[data-mode=modeling]').click();
  await tool('extrude'); await page.locator("#selection-menu-toggle").click(); await page.locator('#select-none').click(); await selectFace(0);
  await page.setViewportSize({width:1024,height:768});
  check('Narrow viewport keeps canvas and no current-operation overlay',
    await page.locator('#operation-overlay').count()===0 &&
    await page.locator('#scene-canvas').evaluate(el=>el.getBoundingClientRect().width>400));
  check('No uncaught page errors',errors.length===0);
  return {passed:checks.length,checks,errors};
}
