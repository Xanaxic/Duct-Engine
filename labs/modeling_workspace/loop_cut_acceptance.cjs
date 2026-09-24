async (page) => {
  page.setDefaultTimeout(10000);
  const checks = [];
  const errors = [];
  page.on("pageerror", (error) => errors.push(error.stack));
  const check = (name, condition, detail = null) => {
    if (!condition) throw new Error(`${name}: ${JSON.stringify(detail)}`);
    checks.push(name);
  };
  const state = () => page.evaluate(() => modelingProbe.state());
  const history = () => page.evaluate(() => modelingProbe.history());
  const cut = () => page.evaluate(() => modelingProbe.loopCut());
  const canvas = page.locator("#scene-canvas");
  const verticalEdge = async () => {
    const edges = await page.evaluate(async () => {
      const { edgesOf } = await import("./document.js");
      return edgesOf(modelingProbe.state().objects.find(
        (object) => object.id === modelingProbe.state().active,
      ));
    });
    const snapshot = await state();
    const mesh = snapshot.objects.find((object) => object.id === snapshot.active);
    const points = await page.evaluate(() => modelingProbe.projectedVertices());
    const rect = await canvas.boundingBox();
    for (let i = 0; i < edges.length; i++) {
      const [a, b] = edges[i];
      if (Math.abs(mesh.vertices[a][2] - mesh.vertices[b][2]) < 0.5) continue;
      const target = {
        x: rect.x + points[a].x * 0.6 + points[b].x * 0.4,
        y: rect.y + points[a].y * 0.6 + points[b].y * 0.4,
      };
      await page.mouse.move(target.x, target.y);
      if ((await cut()).hover?.seed === i) return { seed: i, target, points: [points[a], points[b]], rect };
    }
    throw new Error("No visible vertical edge");
  };

  await page.setViewportSize({ width: 1600, height: 1000 });
  await page.goto("http://127.0.0.1:4387/");
  await page.waitForFunction(() => window.modelingProbe);
  check("Object hides Loop Cut", await page.locator('.tool-rail [data-tool="loopCut"]').isHidden());
  await page.locator("#selection-menu-toggle").click(); await page.locator("#select-all").click();
  await page.locator("#delete").click();
  await page.locator('[data-tab="create"]').click();
  await page.locator('[data-primitive="cylinder"]').click();
  await page.getByLabel("Cylinder sides").fill("8");
  await page.getByLabel("Cylinder sides").press("Enter");
  const rect = await canvas.boundingBox();
  await page.mouse.click(rect.x + rect.width * 0.5, rect.y + rect.height * 0.58);
  await page.locator('[data-mode="modeling"]').click();
  await page.locator('.tool-rail [data-tool="loopCut"]').click();
  check("Loop Cut activates in Modeling without a bottom form",
    (await cut()).tool === "loopCut" && await page.locator("#operation-overlay").count() === 0);
  const edge = await verticalEdge();
  check("Hover previews all eight side quads", (await cut()).hover.faces.length === 8);
  check("Hover leaves source geometry unchanged", (await state()).objects[0].vertices.length === 16);
  const cameraBeforeWheel = await page.evaluate(() => modelingProbe.camera().position);
  await page.mouse.wheel(0, -120);
  await page.mouse.wheel(0, -120);
  check("Wheel chooses three cuts without zooming the camera",
    (await cut()).count === 3 &&
    await page.locator('#operation-overlay').count() === 0 &&
    JSON.stringify(await page.evaluate(() => modelingProbe.camera().position)) === JSON.stringify(cameraBeforeWheel));
  await page.screenshot({ path: "output/playwright/modeling-workspace/loop-cut-preview.png" });
  const priorEdits = (await history()).past.length;
  await page.mouse.move(edge.target.x, edge.target.y);
  check("The cut target remains pickable after changing count", !!(await cut()).hover, await cut());
  await page.mouse.down();
  const pressing = {
    history: await history(), cut: await cut(), vertices: (await state()).objects[0].vertices.length,
  };
  check("Press previews without committing",
    pressing.history.preview && pressing.cut.phase === "press" &&
    pressing.history.past.length === priorEdits && pressing.vertices === 40 &&
    (await state()).domain === "edge" && (await state()).elements.length === 24, pressing);
  const cameraWhilePressing = await page.evaluate(() => modelingProbe.camera().position);
  await page.mouse.wheel(0, -120);
  check("Wheel during drag leaves the cut and camera unchanged",
    (await cut()).preview.count === 3 &&
    JSON.stringify(await page.evaluate(() => modelingProbe.camera().position)) ===
      JSON.stringify(cameraWhilePressing));
  const position = { x: edge.rect.x + edge.points[0].x * 0.3 + edge.points[1].x * 0.7,
    y: edge.rect.y + edge.points[0].y * 0.3 + edge.points[1].y * 0.7 };
  await page.mouse.move(position.x, position.y);
  check("Dragging with the button held slides the live cuts",
    (await state()).objects[0].vertices.length === 40 &&
    (await cut()).phase === "drag" && (await cut()).preview.count === 3 &&
    (await history()).past.length === priorEdits);
  await page.screenshot({ path: "output/playwright/modeling-workspace/loop-cut-drag.png" });
  await page.mouse.up();
  const committed = await state();
  check("Release cuts eight quads three times and selects the new loops",
    committed.objects[0].vertices.length === 40 && committed.objects[0].faces.length === 34 &&
    committed.domain === "edge" && committed.elements.length === 24);
  const afterGesture = { history: await history(), tool: await page.evaluate(() => modelingProbe.tool()) };
  check("The gesture adds exactly one history entry", afterGesture.history.past.length === priorEdits + 1 &&
    afterGesture.tool === "loopCut");
  check("Committed Loop Cut exposes only Last operation",
    await page.locator('#operation-properties [data-param=count]').isVisible() &&
    await page.locator('#operation-overlay').count() === 0);
  await page.screenshot({ path: "output/playwright/modeling-workspace/loop-cut-result.png" });
  await page.locator("#operation-properties input").first().focus();
  check("Recent cut opens count and center adjustment", await page.locator("#operation-properties").isVisible() &&
    await page.locator('#operation-properties [data-param=factor]:visible').isVisible() &&
    await page.locator('#operation-properties [data-param=count]:visible').inputValue() === "3");
  await page.locator('#operation-properties [data-param=count]:visible').fill("2");
  await page.locator('#operation-properties [data-param=factor]:visible').fill("25");
  check("Recent input previews without adding an edit", (await history()).past.length === priorEdits + 1 &&
    (await state()).objects[0].faces.length === 26);
  await page.locator('#operation-properties [data-param=factor]:visible').press('Enter');
  const adjusted = await state();
  check("Adjust replaces the cut instead of stacking topology", adjusted.objects[0].vertices.length === 32 &&
    adjusted.objects[0].faces.length === 26 && (await history()).past.length === priorEdits + 1 &&
    (await cut()).recent.count === 2);
  check("Adjusted geometry differs from the first placement",
    JSON.stringify(adjusted.objects[0].vertices) !== JSON.stringify(committed.objects[0].vertices));
  await page.locator("#undo").click();
  check("Undo restores the complete source mesh", (await state()).objects[0].vertices.length === 16 &&
    (await state()).objects[0].faces.length === 10);
  await page.locator("#redo").click();
  check("Redo restores the adjusted loops", (await state()).objects[0].vertices.length === 32 &&
    (await state()).elements.length === 16);

  await page.locator('.tool-rail [data-tool="loopCut"]').click();
  const cancelEdge = await verticalEdge();
  await page.mouse.move(cancelEdge.target.x, cancelEdge.target.y);
  await page.mouse.down();
  await page.keyboard.press("Escape");
  await page.mouse.up();
  check("Esc restores geometry and does not add history",
    (await state()).objects[0].vertices.length === 32 && (await history()).past.length === priorEdits + 1 &&
    !(await history()).preview);
  await page.locator('.tool-rail [data-tool="loopCut"]').click();
  const rightCancelEdge = await verticalEdge();
  await page.mouse.move(rightCancelEdge.target.x, rightCancelEdge.target.y);
  await page.mouse.down();
  await page.mouse.down({ button: "right" });
  await page.mouse.up({ button: "right" });
  await page.mouse.up();
  check("Right click during placement cancels without entering camera flight",
    (await state()).objects[0].vertices.length === 32 &&
    !(await history()).preview && (await cut()).tool === "select" &&
    !(await page.evaluate(() => modelingProbe.camera().flying)));
  await page.locator('.tool-rail [data-tool="loopCut"]').click();
  const secondEdge = await verticalEdge();
  await page.mouse.click(secondEdge.target.x, secondEdge.target.y);
  await page.locator('#operation-properties [data-param=count]:visible').fill("2");
  await page.locator('#operation-properties [data-param=factor]:visible').fill("33");
  await page.locator('#operation-properties [data-param=factor]:visible').press("Enter");
  check("Exact position commits a second cut from the same tool",
    (await state()).objects[0].vertices.length > 32 &&
    (await cut()).recent?.factor === 0.33 &&
    (await cut()).recent?.count === 2 &&
    (await history()).past.length === priorEdits + 2);
  await page.locator('.tool-rail [data-tool="loopCut"]').click();
  const clickEdge = await verticalEdge();
  const previewFactor = (await cut()).hover.factor;
  const beforeClick = { state: await state(), history: await history() };
  await page.mouse.click(clickEdge.target.x, clickEdge.target.y);
  check("A single click commits at the previewed location",
    (await state()).objects[0].vertices.length > beforeClick.state.objects[0].vertices.length &&
    (await state()).elements.length > 0 &&
    (await history()).past.length === beforeClick.history.past.length + 1 &&
    Math.abs((await cut()).recent.factor - previewFactor) < 1e-6 &&
    (await cut()).tool === "loopCut" && !(await history()).preview);
  await page.setViewportSize({ width: 1024, height: 768 });
  await page.locator('.tool-rail [data-tool="loopCut"]').click();
  check("Compact Modeling viewport fits without a bottom form",
    await page.locator("#operation-overlay").count() === 0 &&
    await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth));
  await page.screenshot({ path: "output/playwright/modeling-workspace/loop-cut-compact.png" });
  check("No browser exceptions", errors.length === 0, errors);
  return { passed: checks.length, checks, errors };
}
