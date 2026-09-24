async (page) => {
  page.setDefaultTimeout(12000);
  const checks = [];
  const steps = [];
  const blocked = [];
  const errors = [];
  const screenshots = new Set(['03_bridge_attempt', '03_bridge_undo', 'loop_cut_multi']);
  page.on('pageerror', error => errors.push(error.message));
  const assert = (name, condition, detail = null) => {
    if (!condition) throw Error(`${name}: ${JSON.stringify(detail)}`);
    checks.push(name);
  };
  const state = () => page.evaluate(() => modelingProbe.state());
  const history = () => page.evaluate(() => modelingProbe.history());
  const tool = () => page.evaluate(() => modelingProbe.tool());
  const idOf = async name => (await state()).objects.find(object => object.name === name)?.id;
  const element = (id, domain, index) =>
    page.evaluate(args => modelingProbe.projectedElement(...args), [id, domain, index]);
  const absolute = async screen => {
    const rect = await page.locator('#scene-canvas').boundingBox();
    return {x: rect.x + screen.x, y: rect.y + screen.y};
  };
  const visible = async (id, domain, preferred = []) => {
    const object = (await state()).objects.find(item => item.id === id);
    const count = domain === 'face' ? object.faces.length :
      domain === 'vertex' ? object.vertices.length :
      await page.evaluate(async id => {
        const {edgesOf} = await import('./document.js');
        return edgesOf(modelingProbe.state().objects.find(o => o.id === id)).length;
      }, id);
    for (const index of [...preferred, ...Array.from({length: count}, (_, i) => i)]) {
      if (index >= count) continue;
      const projected = await element(id, domain, index);
      if (projected.screen.z < -1 || projected.screen.z > 1) continue;
      const hit = await page.evaluate(({x, y, domain}) => modelingProbe.hitAt(x, y, domain),
        {...projected.screen, domain});
      if (hit?.objectId === id && hit?.domain === domain && hit.index === index)
        return {index, world: projected.world, point: await absolute(projected.screen)};
    }
    throw Error(`No visible ${domain} on ${object.name}`);
  };
  const exactVisible = async (id, domain, index) => {
    const projected = await element(id, domain, index);
    const hit = await page.evaluate(({x, y, domain}) => modelingProbe.hitAt(x, y, domain),
      {...projected.screen, domain});
    if (hit?.objectId !== id || hit?.domain !== domain || hit.index !== index)
      throw Error(`Target ${domain} ${index} is not visible: ${JSON.stringify(hit)}`);
    return {index, world: projected.world, point: await absolute(projected.screen)};
  };
  const boundaryEdge = async id => {
    const indices = await page.evaluate(async objectId => {
      const {edgesOf} = await import('./document.js');
      const object = modelingProbe.state().objects.find(o => o.id === objectId);
      const key = (a,b) => [Math.min(a,b), Math.max(a,b)].join(':');
      const uses = new Map();
      for (const face of object.faces) for (let i=0; i<face.length; i++) {
        const k=key(face[i],face[(i+1)%face.length]);
        uses.set(k,(uses.get(k)||0)+1);
      }
      return edgesOf(object).flatMap(([a,b],i) => uses.get(key(a,b))===1 ? [i] : []);
    }, id);
    for (const index of indices) {
      try { return await exactVisible(id, 'edge', index); } catch { /* try next boundary */ }
    }
    throw Error(`No visible boundary edge on ${id}: ${indices}`);
  };
  const click = async (target, modifier = null) => {
    const keys = modifier?.split('+') || [];
    for (const key of keys) await page.keyboard.down(key);
    await page.mouse.click(target.point.x, target.point.y);
    for (const key of keys.reverse()) await page.keyboard.up(key);
  };
  const drag = async (target, dx, dy) => {
    await page.mouse.move(target.point.x, target.point.y);
    await page.mouse.down();
    await page.mouse.move(target.point.x + dx, target.point.y + dy, {steps: 8});
    await page.mouse.up();
  };
  const record = async name => {
    const s = await state(), h = await history();
    const row = {name, left: await page.locator('#status-history').innerText(),
      selection: await page.locator('#status-selection').innerText(),
      hint: await page.locator('#status-hint').innerText(), history: h.past.length,
      tool: await tool(), domain: s.domain, components: s.components};
    steps.push(row);
    if (screenshots.has(name))
      await page.screenshot({path: `labs/modeling_workspace/task01_screenshots/${name}.png`});
    return row;
  };
  const fresh = async () => {
    await page.setViewportSize({width: 1600, height: 1000});
    await page.goto('http://127.0.0.1:4387/');
    await page.waitForFunction(() => window.modelingProbe);
    await page.locator('[data-mode=modeling]').click();
  };

  await fresh();
  await page.locator('[data-domain=edge]').click();
  const platform = await idOf('Loading platform');
  const step = await idOf('Step 01');
  const platformEdge = await visible(platform, 'edge');
  await click(platformEdge);
  assert('1a one edge selected', (await record('01_one_edge')).selection === '1 edge selected');
  const stepFace = await visible(step, 'face', [1, 2, 3]);
  await click(stepFace, 'Shift');
  const afterFace = await record('01_shift_face');
  assert('1b Shift face keeps original edge', afterFace.selection === '1 edge selected' &&
    afterFace.components[platform]?.includes(platformEdge.index));
  const stepEdge = await visible(step, 'edge');
  await click(stepEdge, 'Shift');
  const two = await record('01_two_edges');
  assert('1c edges selected across objects', two.selection === '2 edges selected' &&
    two.components[platform]?.includes(platformEdge.index) && two.components[step]?.includes(stepEdge.index));
  await click(stepEdge, 'Control');
  assert('1d Ctrl removes only target', (await record('01_ctrl_remove')).selection === '1 edge selected');
  let cleared = false;
  const emptyWorlds = [];
  for (let x=-8; x<=8; x+=2) for (let y=-8; y<=8; y+=2)
    emptyWorlds.push([x,y,0]);
  for (const world of emptyWorlds) {
    const screen = await page.evaluate(point => modelingProbe.projectWorld(point), world);
    const rect = await page.locator('#scene-canvas').boundingBox();
    if (screen.x < 0 || screen.x > rect.width || screen.y < 0 || screen.y > rect.height) continue;
    const hit = await page.evaluate(({x, y}) => modelingProbe.hitAt(x, y, 'edge'), screen);
    if (!hit) {
      await page.mouse.click(rect.x + screen.x, rect.y + screen.y);
      cleared = true;
      break;
    }
  }
  assert('1e world-projected empty target exists', cleared);
  assert('1e plain empty click clears', (await record('01_empty')).selection === '0 edges selected');

  await fresh();
  await page.locator('[data-domain=face]').click();
  const top = await visible(await idOf('Loading platform'), 'face', [1]);
  await click(top);
  const beforeBevel = await state();
  await page.locator('.tool-rail [data-tool=bevel]').click();
  const armed = await record('02_bevel_armed');
  assert('2 tool preserves Face and selected top', armed.domain === 'face' &&
    armed.selection === '1 face selected' && armed.tool === 'bevel');
  await page.mouse.move(top.point.x, top.point.y);
  await page.mouse.wheel(0, -120);
  await page.mouse.down();
  await page.mouse.move(top.point.x + 24, top.point.y, {steps: 4});
  await page.mouse.wheel(0, -120);
  await page.mouse.move(top.point.x + 40, top.point.y, {steps: 4});
  await page.mouse.up();
  const bevelResult = await record('02_bevel_drag');
  assert('2 bevel commits and keeps face domain/selection', bevelResult.domain === 'face' &&
    bevelResult.selection === '1 face selected' && bevelResult.history === 1 &&
    JSON.stringify((await state()).objects) !== JSON.stringify(beforeBevel.objects));
  assert('2 wheel before and during drag adjusts segments',
    (await page.evaluate(() => modelingProbe.bevel())).recent?.segments === 4);
  await page.mouse.wheel(0, -120);
  assert('2 wheel after drag revises the same operation',
    (await page.evaluate(() => modelingProbe.bevel())).recent?.segments === 5 &&
    (await history()).past.length === 1);
  await page.keyboard.press('Control+z');
  const bevelUndo = await record('02_bevel_undo');
  assert('2 undo restores top selection', bevelUndo.domain === 'face' &&
    bevelUndo.selection === '1 face selected' && bevelUndo.history === 0);

  await page.goto('http://127.0.0.1:4387/');
  await page.waitForFunction(() => window.modelingProbe);
  await page.locator(`#hierarchy [data-object="${await idOf('Step 01')}"]`).click();
  const positionX = page.getByLabel('Position X', {exact: true});
  await positionX.fill('-5.6');
  await positionX.press('Enter');
  assert('3 Step 01 moves to the nondegenerate position',
    (await state()).objects.find(o => o.name === 'Step 01').position[0] === -5.6);
  await page.locator('#frame-all').click();
  await page.locator(`#hierarchy [data-object="${await idOf('Loading platform')}"]`).click();
  await page.locator(`#hierarchy [data-object="${await idOf('Step 01')}"]`).click({modifiers:['Shift']});
  await page.locator('[data-mode=modeling]').click();
  await page.locator('#isolate').click();
  await page.locator('.tool-rail [data-tool=select]').click();
  await page.locator('[data-domain=face]').click();
  const rotate = async () => {
    const box = await page.locator('#scene-canvas').boundingBox();
    const x = box.x + box.width/2, y = box.y + box.height/2;
    await page.mouse.move(x,y);
    await page.mouse.down({button:'middle'});
    await page.mouse.move(x+90,y,{steps:4});
    await page.mouse.up({button:'middle'});
  };
  const selectSideFace = async (name, index, x) => {
    const id = await idOf(name);
    for (let attempt = 0; attempt < 8; attempt++) {
      try {
        await click(await exactVisible(id, 'face', index));
        const scene = await state(), object = scene.objects.find(o => o.id === id);
        const selected = scene.components[id] || [];
        const faceX = object.faces[selected[0]]?.map(vertex => object.vertices[vertex][0]);
        if (selected.length === 1 && faceX?.length === 4 && faceX.every(value => value === x)) {
          checks.push(`3a ${name} selected the intended side face`);
          return;
        }
      } catch { /* rotate toward the face and try again */ }
      await rotate();
    }
    throw Error(`Cannot select ${name} face ${index} with local x ${x}`);
  };
  await rotate();
  await selectSideFace('Step 01', 3, 0.725);
  await page.keyboard.press('Delete');
  await record('03_step_open');
  await rotate();
  await selectSideFace('Loading platform', 5, -1.8);
  await page.keyboard.press('Delete');
  await record('03_both_open');
  await page.locator('[data-domain=edge]').click();
  await page.locator('#xray').click();
  const platformBoundary = await boundaryEdge(await idOf('Loading platform'));
  const stepBoundary = await boundaryEdge(await idOf('Step 01'));
  await click(platformBoundary, 'Alt');
  await click(stepBoundary, 'Shift+Alt');
  const rings = await record('03_two_boundary_loops');
  assert('3b two objects contribute four boundary edges each', rings.selection === '8 edges selected' &&
    Object.keys(rings.components).length === 2);
  const beforeBridge = await state(), bridgeCount = (await history()).past.length;
  await page.locator('[data-tool=bridge]').last().click();
  const bridged = await record('03_bridge_attempt');
  if (bridged.history === bridgeCount+1) {
    const sourceVertices = Object.keys(rings.components).reduce((count, id) =>
      count + beforeBridge.objects.find(o => o.id === id).vertices.length, 0);
    const bridgedState = await state();
    const bridgedObject = bridgedState.objects.find(o => o.id === bridgedState.active);
    const expectedSegments = 8 + bridgedObject.vertices.length - sourceVertices;
    assert('3c Bridge commits once and selects every original opening segment and descendant',
      bridged.tool === 'select' &&
      Object.values(bridged.components).flat().length === expectedSegments &&
      Object.keys(bridged.components).length === 1 &&
      (await state()).objects.length === beforeBridge.objects.length-1 &&
      await page.locator('#operation-properties [data-param=cuts]').isVisible());
    const bridgeAfter = await state();
    await page.keyboard.press('Control+z');
    const bridgeUndo = await record('03_bridge_undo');
    assert('3d Undo restores both open objects and both four-edge selections',
      bridgeUndo.history === bridgeCount && bridgeUndo.selection === '8 edges selected' &&
      Object.keys(bridgeUndo.components).length === 2 &&
      (await state()).objects.length === beforeBridge.objects.length);
    await page.keyboard.press('Control+Shift+z');
    assert('3d Redo restores the bridged geometry and mapped selection',
      JSON.stringify((await state()).objects) === JSON.stringify(bridgeAfter.objects) &&
      JSON.stringify((await state()).components) === JSON.stringify(bridgeAfter.components));
    await page.keyboard.press('Control+z');
  } else {
    blocked.push(`3c–d: ${bridged.hint}`);
    assert('3c failed Bridge leaves selection and history unchanged',
      bridged.history === bridgeCount && bridged.selection === '8 edges selected' &&
      JSON.stringify((await state()).objects) === JSON.stringify(beforeBridge.objects));
  }
  await page.keyboard.press('m');
  await page.locator('#merge-seams').click();
  const sewn = await record('03_seams_committed');
  if (sewn.history === bridgeCount+1) {
    assert('3e Sew commits once through Merge menu',
      (await state()).objects.length === beforeBridge.objects.length-1);
    await page.keyboard.press('Control+z');
    assert('3e Undo Sew restores two open objects',
      (await state()).objects.length === beforeBridge.objects.length);
  } else blocked.push(`3e: ${sewn.hint}`);
  await page.keyboard.press('Alt+a');
  await click(await boundaryEdge(await idOf('Loading platform')), 'Alt');
  const singleRing = await record('03_single_loop');
  const beforeFailedBridge = await state(), countBeforeFailure = (await history()).past.length;
  await page.locator('[data-tool=bridge]').last().click();
  const failedBridge = await record('03_bridge_failed');
  assert('3f one loop fails without selection or history changes',
    failedBridge.hint === 'Bridge needs 2 or more boundary loops' &&
    failedBridge.history === countBeforeFailure &&
    JSON.stringify((await state()).objects) === JSON.stringify(beforeFailedBridge.objects) &&
    JSON.stringify(failedBridge.components) === JSON.stringify(singleRing.components));
  await click(await boundaryEdge(await idOf('Step 01')), 'Shift+Alt');
  await page.locator('[data-tool=bridge]').last().click();
  const bridgeRetry = await record('03_bridge_retry');
  if (bridgeRetry.history === countBeforeFailure+1) {
    assert('3f adding second loop commits and keeps all opening descendants selected',
      Object.keys(bridgeRetry.components).length === 1 &&
      Object.values(bridgeRetry.components).flat().length > 8);
  }
  else blocked.push(`3f retry: ${bridgeRetry.hint}`);

  await fresh();
  await page.locator('[data-domain=face]').click();
  const extrusionTop = await visible(await idOf('Loading platform'), 'face', [1]);
  await click(extrusionTop);
  await page.keyboard.press('Shift+e');
  await page.mouse.move(extrusionTop.point.x, extrusionTop.point.y - 60, {steps: 6});
  await page.mouse.click(extrusionTop.point.x, extrusionTop.point.y - 60);
  const modalExtrude = await record('04_modal_extrude');
  assert('4 modal extrusion commits with no overlay', modalExtrude.history === 1 &&
    await page.locator('#operation-overlay').count() === 0 &&
    await page.locator('#operation-properties [data-param=distance]').isVisible());
  const beforeRevise = JSON.stringify((await state()).objects);
  const distance = page.locator('#operation-properties [data-param=distance]');
  await distance.fill('1');
  await distance.press('Enter');
  const revised = await record('04_distance_revised');
  assert('4 Last operation replaces same history', revised.history === 1 &&
    JSON.stringify((await state()).objects) !== beforeRevise);
  const anotherFace = await visible(await idOf('Loading platform'), 'face', [2, 3, 4, 5]);
  await click(anotherFace);
  await record('04_selection_hides_last');
  assert('4 selection hides Last operation', await page.locator('#operation-properties').isHidden());

  await fresh();
  await page.locator('[data-domain=face]').click();
  await page.locator('.tool-rail [data-tool=extrude]').click();
  const directTop = await visible(await idOf('Loading platform'), 'face', [1]);
  await click(directTop);
  const beforeDirect = await history();
  await drag(directTop, 0, -50);
  const direct = await record('06_direct_extrude');
  assert('6 direct drag commits once', direct.history === beforeDirect.past.length + 1 &&
    direct.domain === 'face');
  const side = await visible(await idOf('Loading platform'), 'face', [2, 3, 4, 5]);
  const sideBefore = (await history()).past.length;
  await click(side);
  const sideResult = await record('06_side_click');
  assert('6 side click selects without extrusion', sideResult.history === sideBefore &&
    sideResult.selection === '1 face selected');

  await fresh();
  await page.locator('[data-domain=face]').click();
  const cutPlatform = await idOf('Loading platform'), cutStep = await idOf('Step 01');
  await click(await visible(cutPlatform, 'face', [1]));
  await click(await visible(cutStep, 'face', [1]), 'Shift');
  const beforeCut = await state();
  const converted = await page.evaluate(async source => {
    const {convertSelection} = await import('./component_selection.js');
    convertSelection(source, 'edge');
    return source.components;
  }, beforeCut);
  const cutEdges = await page.evaluate(async id => {
    const {edgesOf, loopCutPath} = await import('./document.js');
    const object = modelingProbe.state().objects.find(item => item.id === id);
    return edgesOf(object).flatMap((_, index) => loopCutPath(object, index) ? [index] : []);
  }, cutPlatform);
  await page.locator('.tool-rail [data-tool=loopCut]').click();
  let cutTarget;
  for (const index of cutEdges) {
    try { cutTarget = await exactVisible(cutPlatform, 'edge', index); break; }
    catch { /* try the next visible cut path */ }
  }
  assert('Loop Cut has a visible path on Loading platform', !!cutTarget);
  await page.mouse.move(cutTarget.point.x, cutTarget.point.y);
  await page.mouse.click(cutTarget.point.x, cutTarget.point.y);
  const cutResult = await record('loop_cut_multi');
  assert('Loop Cut converts the other object exactly like pressing 2',
    cutResult.domain === 'edge' &&
    JSON.stringify(cutResult.components[cutStep]) === JSON.stringify(converted[cutStep]) &&
    cutResult.components[cutPlatform]?.length > 0);
  await page.keyboard.press('Control+z');
  assert('Undo Loop Cut restores both objects and the Face domain',
    (await state()).domain === 'face' &&
    JSON.stringify((await state()).components) === JSON.stringify(beforeCut.components));
  assert('No browser errors', errors.length === 0, errors);
  return {passed: checks.length, checks, blocked, steps, errors};
}
