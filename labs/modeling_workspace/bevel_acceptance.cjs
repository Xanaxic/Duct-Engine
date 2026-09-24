async (page) => {
  page.setDefaultTimeout(10000);
  const checks = [];
  const errors = [];
  page.on("pageerror", (error) => errors.push(error.message));
  const check = (name, condition, detail = null) => {
    if (!condition) throw new Error(`${name}: ${JSON.stringify(detail)}`);
    checks.push(name);
  };
  const state = () => page.evaluate(() => modelingProbe.state());
  const history = () => page.evaluate(() => modelingProbe.history());
  const bevel = () => page.evaluate(() => modelingProbe.bevel());
  const camera = () => page.evaluate(() => modelingProbe.camera());
  const canvas = page.locator("#scene-canvas");
  const chooseVisibleEdge = async () => {
    const edges = await page.evaluate(async () => {
      const { edgesOf } = await import("./document.js");
      const scene = modelingProbe.state();
      return edgesOf(scene.objects.find((item) => item.id === scene.active));
    });
    const points = await page.evaluate(() => modelingProbe.projectedVertices());
    const rect = await canvas.boundingBox();
    for (let index = 0; index < edges.length; index++) {
      const [a, b] = edges[index];
      const target = {
        x: rect.x + (points[a].x + points[b].x) / 2,
        y: rect.y + (points[a].y + points[b].y) / 2,
      };
      await page.mouse.move(target.x, target.y);
      const hit = await page.evaluate(() => modelingProbe.topologySelection().hover);
      if (hit?.index === index) return { index, target };
    }
    throw new Error("No visible edge");
  };

  await page.setViewportSize({ width: 1600, height: 1000 });
  await page.goto("http://127.0.0.1:4387/");
  await page.waitForFunction(() => window.modelingProbe);
  check("Object mode hides mesh operations",
    await page.locator('.tool-rail [data-tool="bevel"]').isHidden());
  await page.locator("#selection-menu-toggle").click(); await page.locator("#select-all").click();
  await page.locator("#delete").click();
  await page.locator('[data-tab="create"]').click();
  await page.locator('[data-primitive="box"]').click();
  let rect = await canvas.boundingBox();
  await page.mouse.click(rect.x + rect.width * 0.5, rect.y + rect.height * 0.58);
  await page.locator('[data-mode="modeling"]').click();
  const toolbox = await page.locator("#left-panel").boundingBox();
  const viewport = await page.locator("#viewport").boundingBox();
  check("Modeling keeps a full-height toolbox beside the viewport",
    !!toolbox && toolbox.x + toolbox.width <= viewport.x + 1 &&
    Math.abs(toolbox.height - viewport.height) < 1, { toolbox, viewport });
  await page.locator('[data-domain="edge"]').click();
  const edge = await chooseVisibleEdge();
  await page.mouse.click(edge.target.x, edge.target.y);
  const source = (await state()).objects[0];
  const edits = (await history()).past.length;

  await page.locator('.tool-rail [data-tool="bevel"]').click();
  check("Bevel tool waits for a gesture without changing geometry",
    !(await bevel()).modal && !(await history()).preview &&
    (await state()).objects[0].faces.length === source.faces.length &&
    await page.locator("#operation-overlay").count() === 0 &&
    await page.locator("#gesture-hud").isHidden());
  await page.locator('#viewport').focus();
  await page.keyboard.press('Control+b');
  check("Bevel shortcut starts a zero-width modal operation",
    !!(await bevel()).modal && (await bevel()).preview?.width === 0);
  await page.keyboard.type("0.2");
  await page.mouse.move(edge.target.x, edge.target.y);
  await page.mouse.wheel(0, -120);
  check("Typing width and rolling the wheel change the same live preview",
    (await bevel()).preview?.width === 0.2 &&
    (await bevel()).preview?.segments === 3 &&
    (await state()).objects[0].faces.length > source.faces.length &&
    (await history()).past.length === edits);
  await page.screenshot({ path: "output/playwright/modeling-workspace/bevel-modal.png" });
  await page.keyboard.press("Enter");
  check("Enter commits one bevel and clears unmapped edge selection",
    (await history()).past.length === edits + 1 && !(await history()).preview &&
    (await state()).domain === "edge" && (await state()).elements.length === 0 &&
    (await bevel()).tool === "bevel");
  check("Last operation uses the dock form after the shared overlay exits",
    await page.locator("#operation-properties").isVisible() &&
    await page.locator("#operation-overlay").isHidden());

  await page.locator("#operation-properties input").first().focus();
  await page.locator('#operation-properties [data-param=width]').fill("0.18");
  await page.locator('#operation-properties [data-param=segments]').fill("2");
  check("Adjust last previews without adding a history entry",
    (await bevel()).preview?.width === 0.18 &&
    (await bevel()).preview?.segments === 2 &&
    (await history()).past.length === edits + 1);
  await page.locator('#operation-properties [data-param=width]').press('Enter');
  const adjusted = await state();
  const direct = await page.evaluate(async ({ source, edge }) => {
    const { bevelMesh } = await import("./bevel.js");
    return bevelMesh(source, [edge], 0.18, 2);
  }, { source, edge: edge.index });
  check("Adjust last recomputes from the original mesh",
    JSON.stringify(adjusted.objects[0].vertices) ===
      JSON.stringify(direct.object.vertices) &&
    (await history()).past.length === edits + 1);
  await page.locator("#undo").click();
  check("Undo restores source geometry", JSON.stringify((await state()).objects[0]) ===
    JSON.stringify(source));
  await page.locator("#redo").click();
  check("Redo restores adjusted geometry",
    JSON.stringify((await state()).objects[0].vertices) ===
      JSON.stringify(adjusted.objects[0].vertices));
  await page.locator('#undo').click();
  await page.locator('#viewport').focus();
  await page.keyboard.press('Control+b');
  await page.keyboard.type('0.18');
  await page.keyboard.press('Enter');
  check('A fresh bevel can be adjusted after the undo/redo cycle',
    (await history()).past.length === edits + 1 &&
    await page.locator('#operation-properties [data-param=width]').isVisible());
  await page.locator("#operation-properties input").first().focus();
  await page.locator('#operation-properties [data-param=width]').fill("0");
  await page.locator('#operation-properties [data-param=width]').press('Enter');
  check("Zero-width adjustment removes the bevel history entry",
    JSON.stringify((await state()).objects[0]) === JSON.stringify(source) &&
    (await history()).past.length === edits);

  await page.locator('[data-domain="edge"]').click();
  await page.locator("#viewport").focus();
  await page.keyboard.press("Alt+a");
  await page.locator('.tool-rail [data-tool="bevel"]').click();
  check("Tool-first bevel arms silently on an empty edge selection",
    !(await history()).preview && !(await bevel()).modal &&
    await page.locator("#toast").isHidden());
  const target = await chooseVisibleEdge();
  await page.mouse.click(target.target.x, target.target.y);
  check("Choosing an edge selects it without applying bevel",
    !(await bevel()).modal && (await state()).elements.length === 1);
  await page.keyboard.press('Control+b');
  check("Bevel shortcut enters the same zero-width modal operation",
    !!(await bevel()).modal && (await bevel()).preview?.width === 0);
  await page.keyboard.type("0.12");
  await page.keyboard.press("Escape");
  check("Esc restores the source and leaves selection usable",
    !(await history()).preview && (await bevel()).tool === "bevel" &&
    (await state()).elements.length === 1 &&
    JSON.stringify((await state()).objects[0]) === JSON.stringify(source));

  await page.mouse.click(target.target.x, target.target.y, { button: "right" });
  check("A right click opens domain-specific commands",
    await page.locator("#viewport-menu").isVisible() &&
    await page.getByRole("menuitem", { name: /Bevel whole mesh/ }).isVisible());
  await page.getByRole("menuitem", { name: /Bevel whole mesh/ }).click();
  check("Whole-mesh bevel uses the same modal gesture",
    (await bevel()).preview?.whole === true &&
    (await bevel()).preview?.width === 0 && !!(await bevel()).modal);
  rect = await canvas.boundingBox();
  await page.mouse.click(rect.x + rect.width * 0.65,
    rect.y + rect.height * 0.65, { button: "right" });
  check("RMB during bevel cancels instead of flying or opening a menu",
    !(await history()).preview && !(await camera()).flying &&
    await page.locator("#viewport-menu").isHidden());
  await page.mouse.click(target.target.x, target.target.y, { button: "right" });
  await page.getByRole("menuitem", { name: /Bevel whole mesh/ }).click();
  await page.keyboard.type("0.1");
  await page.mouse.click(rect.x + rect.width * 0.6,
    rect.y + rect.height * 0.58);
  check("LMB commits whole-mesh bevel without a top-bar form",
    (await bevel()).recent?.whole === true &&
    (await history()).past.length === edits + 1 &&
    (await bevel()).tool === "bevel" &&
    await page.locator('#operation-overlay').count() === 0);
  await page.screenshot({ path: "output/playwright/modeling-workspace/bevel-whole.png" });

  await page.mouse.move(rect.x + rect.width * 0.75,
    rect.y + rect.height * 0.7);
  await page.mouse.down({ button: "right" });
  await page.mouse.move(rect.x + rect.width * 0.75 + 35,
    rect.y + rect.height * 0.7 - 15, { steps: 4 });
  check("RMB drag navigates without opening the context menu",
    (await camera()).flying && await page.locator("#viewport-menu").isHidden());
  await page.mouse.up({ button: "right" });
  check("RMB release ends flight", !(await camera()).flying);

  await page.setViewportSize({ width: 1024, height: 768 });
  const compact = await page.evaluate(() => ({
    documentWidth: document.documentElement.scrollWidth,
    viewportWidth: innerWidth,
    panelLeft: document.querySelector("#operation-properties").getBoundingClientRect().left,
    canvasLeft: document.querySelector("#viewport").getBoundingClientRect().left,
  }));
  check("Compact layout keeps result parameters in the dock",
    compact.documentWidth <= compact.viewportWidth &&
    compact.panelLeft < compact.canvasLeft, compact);
  await page.screenshot({ path: "output/playwright/modeling-workspace/bevel-compact.png" });
  check("No page errors", errors.length === 0, errors);
  return `${checks.length} bevel interaction checks passed`;
}
