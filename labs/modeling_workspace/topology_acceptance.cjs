// Browser acceptance: every scene edit and selection uses visible controls or pointer input.
async (page) => {
  page.setDefaultTimeout(10000);
  const errors = [];
  const checks = [];
  page.on("pageerror", (error) => errors.push(error.message));
  const check = (name, passed, actual) => {
    if (!passed) throw new Error(`${name}\nActual: ${JSON.stringify(actual)}`);
    checks.push(name);
    console.log(`PASS: ${name}`);
  };
  const state = () => page.evaluate(() => modelingProbe.state());
  const history = () => page.evaluate(() => modelingProbe.history());
  const topology = () => page.evaluate(() => modelingProbe.topologySelection());
  const projected = () =>
    page.evaluate(() => modelingProbe.projectedVertices());
  const edges = () =>
    page.evaluate(async () => {
      const { edgesOf } = await import("./document.js");
      const state = modelingProbe.state();
      return edgesOf(
        state.objects.find((object) => object.id === state.active),
      );
    });
  const canvas = page.locator("#scene-canvas");
  const screenPoint = async (point) => {
    const rect = await canvas.boundingBox();
    return { x: rect.x + point.x, y: rect.y + point.y };
  };
  const edgePoint = async (edge) => {
    const points = await projected();
    return screenPoint({
      x: (points[edge[0]].x + points[edge[1]].x) / 2,
      y: (points[edge[0]].y + points[edge[1]].y) / 2,
    });
  };
  const findVisibleEdge = async (predicate) => {
    const all = await edges();
    for (let index = 0; index < all.length; index++) {
      if (!predicate(all[index])) continue;
      const point = await edgePoint(all[index]);
      await page.mouse.move(point.x, point.y);
      if ((await topology()).hover?.index === index) return { index, point };
    }
    throw new Error("No visible source edge matched the requested topology");
  };

  await page.setViewportSize({ width: 1600, height: 1000 });
  await page.goto("http://127.0.0.1:4387/");
  await page.waitForFunction(() => window.modelingProbe);
  await page.locator("#selection-menu-toggle").click(); await page.locator("#select-all").click();
  await page.locator("#delete").click();
  await page.locator("#selection-menu-toggle").click();
  check(
    "Object starts without modeling selection controls",
    (await page.locator("#select-loop").isHidden()) &&
      (await page.locator("#select-boundary").isHidden()),
  );
  await page.keyboard.press("Escape");
  check(
    "Normal workspace has no repeated selection guidance",
    (await page
      .locator(".selection-summary, #context-domain, #viewport-hint")
      .count()) === 0,
  );

  await page.locator('[data-tab="create"]').click();
  check(
    "Create offers Box, Plane and Cylinder as direct icon entries",
    (await page.locator("#tab-create [data-primitive]").count()) === 3,
  );
  await page.locator('[data-primitive="cylinder"]').click();
  check(
    "Cylinder exposes its sides without a second placement step",
    (await page.locator("#creation-segments").isVisible()) &&
      (await page.evaluate(() => modelingProbe.tool())) === "create",
  );
  await page.getByLabel("Cylinder sides").fill("8");
  await page.getByLabel("Cylinder sides").press("Enter");
  const rect = await canvas.boundingBox();
  const placement = {
    x: rect.x + rect.width * 0.5,
    y: rect.y + rect.height * 0.58,
  };
  await page.mouse.move(placement.x, placement.y);
  check(
    "Cylinder previews without changing the document",
    (await state()).objects.length === 0 &&
      (await page.evaluate(() => modelingProbe.display())).placementObjects ===
        2,
  );
  await page.screenshot({
    path: "output/playwright/modeling-workspace/cylinder-placement.png",
  });
  await page.mouse.click(placement.x, placement.y);
  await page.keyboard.press("Escape");
  const created = await state();
  check(
    "Eight-sided cylinder creates n-gon caps and eight quad walls",
    created.objects.length === 1 &&
      created.objects[0].vertices.length === 16 &&
      created.objects[0].faces.length === 10 &&
      created.objects[0].faces[0].length === 8 &&
      created.objects[0].faces[1].length === 8 &&
      created.objects[0].faces.slice(2).every((face) => face.length === 4),
    created.objects[0],
  );
  const createdHistory = await history();
  await page.locator("#focus").click();
  await page.locator('[data-mode="modeling"]').click();
  await page.locator('[data-domain="edge"]').click();
  await page.locator("#selection-menu-toggle").click();
  check(
    "Edge mode owns Loop and Ring; face boundary is absent",
    (await page.locator("#select-loop").isVisible()) &&
      (await page.locator("#select-boundary").isHidden()),
  );
  await page.keyboard.press("Escape");

  const n = 8;
  const top = await findVisibleEdge(([a, b]) => a >= n && b >= n);
  await page.mouse.click(top.point.x, top.point.y);
  check(
    "Click picks the same source edge that hover highlighted",
    JSON.stringify((await state()).elements) === JSON.stringify([top.index]),
  );
  await page.locator("#selection-menu-toggle").click(); await page.locator('#select-loop').click();
  const loopSelection = (await state()).elements;
  const sourceEdges = await edges();
  check(
    "Loop follows the top cap's eight source edges",
    loopSelection.length === n &&
      loopSelection.every((index) =>
        sourceEdges[index].every((vertex) => vertex >= n),
      ),
  );
  check(
    "Selection expansion adds no geometry undo step",
    (await history()).past.length === createdHistory.past.length,
  );
  await page.screenshot({
    path: "output/playwright/modeling-workspace/edge-loop.png",
  });

  await page.locator("#selection-menu-toggle").click(); await page.locator("#select-none").click();
  await page.locator("#selection-menu-toggle").click(); await page.locator('#select-loop').click();
  check(
    "Loop arms silently when no edge is selected",
    (await topology()).action === "loop" &&
      (await page.locator("#viewport-menu").isHidden()) &&
      (await page.locator("#toast").isHidden()),
  );
  await page.mouse.move(top.point.x, top.point.y);
  const preview = (await topology()).preview;
  check(
    "Hover previews the complete path before a click",
    preview.length === n && (await state()).elements.length === 0,
    preview,
  );
  await page.screenshot({
    path: "output/playwright/modeling-workspace/edge-loop-preview.png",
  });
  await page.mouse.click(top.point.x, top.point.y);
  check(
    "Click commits exactly the previewed edge set",
    (await topology()).action === null &&
      JSON.stringify([...(await state()).elements].sort((a, b) => a - b)) ===
        JSON.stringify([...preview].sort((a, b) => a - b)),
  );
  await page.locator("#selection-menu-toggle").click(); await page.locator("#select-none").click();
  await page.locator("#selection-menu-toggle").click(); await page.locator('#select-ring').click();
  await page.locator("#viewport").press("Escape");
  check(
    "Escape cancels a pending selection without changing source geometry",
    (await topology()).action === null &&
      (await state()).elements.length === 0 &&
      (await history()).past.length === createdHistory.past.length,
  );

  const upright = await findVisibleEdge(([a, b]) => a < n && b >= n);
  await page.mouse.click(upright.point.x, upright.point.y);
  await page.locator("#selection-menu-toggle").click(); await page.locator('#select-ring').click();
  const ringSelection = (await state()).elements;
  check(
    "Ring crosses quad opposite edges around the cylinder",
    ringSelection.length === n &&
      ringSelection.every(
        (index) => sourceEdges[index][0] < n && sourceEdges[index][1] >= n,
      ),
    ringSelection,
  );
  await page.screenshot({
    path: "output/playwright/modeling-workspace/edge-ring.png",
  });

  await page.locator('[data-domain="vertex"]').click();
  await page.keyboard.down('Alt');
  await page.mouse.move(top.point.x, top.point.y);
  check('Vertex loop previews eight vertices from an edge', (await topology()).preview.length === n);
  await page.mouse.click(top.point.x, top.point.y); await page.keyboard.up('Alt');
  check('Alt click keeps vertex mode and selects top loop', (await state()).domain === 'vertex' && (await state()).elements.length === n && (await state()).elements.every(i => i >= n));
  await page.locator('#selection-menu-toggle').click(); await page.locator('#select-ring').click();
  await page.keyboard.down('Shift');
  await page.mouse.click(upright.point.x, upright.point.y);
  await page.keyboard.up('Shift');
  check('Vertex ring selects both rows of vertices', (await state()).domain === 'vertex' && (await state()).elements.length === 2*n);
  await page.keyboard.down('Control'); await page.keyboard.down('Alt');
  await page.mouse.click(upright.point.x, upright.point.y);
  await page.keyboard.up('Alt'); await page.keyboard.up('Control');
  check('Ctrl Alt ring removes its vertices', (await state()).domain === 'vertex' && (await state()).elements.length === 0);
  await page.locator('[data-domain="face"]').click();
  await page.locator('#selection-menu-toggle').click(); await page.locator('#select-loop').click();
  await page.mouse.move(upright.point.x,upright.point.y);
  check('Face loop previews all walls but not n-gon caps', (await topology()).preview.length === n && (await topology()).preview.every(i=>i>=2));
  await page.screenshot({path:'output/playwright/modeling-workspace/face-loop-preview.png'});
  await page.mouse.click(upright.point.x,upright.point.y);
  check('Face loop commits without changing domain', (await state()).domain === 'face' && (await state()).elements.length === n);
  await page.keyboard.down('Alt'); await page.mouse.click(top.point.x,top.point.y); await page.keyboard.up('Alt');
  check('Other edge direction selects one wall and stops at cap', (await state()).elements.length === 1);
  await page.keyboard.down('Shift'); await page.keyboard.down('Alt'); await page.mouse.click(upright.point.x,upright.point.y); await page.keyboard.up('Alt'); await page.keyboard.up('Shift');
  check('Shift face loop adds to existing selection', (await state()).elements.length === n);
  await page.locator('#selection-menu-toggle').click(); await page.locator('#select-none').click();
  await page.locator('#selection-menu-toggle').click(); await page.locator('#select-loop').click();
  await page.keyboard.press('Escape');
  check('Face preview cancels without a document edit', (await topology()).action === null && !(await state()).elements.length && (await history()).past.length === createdHistory.past.length);
  await page.locator('[data-domain="face"]').click();
  await page.locator("#selection-menu-toggle").click();
  check(
    "Empty face selection offers Face Loop but no boundary command",
    (await page.locator("#select-loop").isVisible()) &&
      (await page.locator("#select-boundary").isHidden()),
  );
  await page.keyboard.press("Escape");
  const positions = await projected();
  const center = await screenPoint({
    x: positions.slice(n).reduce((sum, point) => sum + point.x, 0) / n,
    y: positions.slice(n).reduce((sum, point) => sum + point.y, 0) / n,
  });
  await page.mouse.click(center.x, center.y);
  check(
    "Cap picks as one source face, not display triangles",
    JSON.stringify((await state()).elements) === JSON.stringify([1]),
  );
  await page.locator("#selection-menu-toggle").click(); await page.locator('#select-boundary').click();
  check(
    "Face boundary moves into edge mode with exactly eight edges",
    (await state()).domain === "edge" &&
      (await state()).elements.length === n &&
      (await state()).elements.every((index) =>
        sourceEdges[index].every((vertex) => vertex >= n),
      ),
  );
  await page.screenshot({
    path: "output/playwright/modeling-workspace/face-boundary.png",
  });
  await page.locator('[data-domain="face"]').click();
  check("Boundary never arms a picking mode", (await topology()).action === null &&
    await page.locator("#select-boundary").isHidden());
  check("Complete boundary converts back to its face", (await state()).elements.length === 1);
  await page.keyboard.press('Alt+a');
  await page.mouse.click(center.x, center.y, { button: "right" });
  check("Right-clicking an unselected face does not offer boundary conversion",
    await page.getByRole("menuitem", { name: "Select boundary edges", exact: true }).count() === 0);
  await page.keyboard.press("Escape");
  await page.mouse.click(center.x, center.y);
  await page.locator("#selection-menu-toggle").click();
  check("Boundary is a momentary menu command for the selected region",
    await page.locator("#select-boundary").isVisible() &&
    await page.locator("#select-boundary").getAttribute("aria-pressed") === null);
  await page.screenshot({ path: "output/playwright/modeling-workspace/boundary-command.png" });
  await page.keyboard.press("Escape");
  await page.mouse.click(center.x, center.y, { button: "right" });
  await page.getByRole("menuitem", { name: "Select boundary edges", exact: true }).click();
  check("Context command converts the selected region without an armed tool",
    (await state()).domain === "edge" && (await state()).elements.length === n &&
    (await topology()).action === null);
  await page.keyboard.press("Control+b");
  check("Converted edges can immediately begin bevel",
    (await page.evaluate(() => modelingProbe.tool())) === "bevel");
  await page.keyboard.press("Escape");
  await page.locator('[data-domain="face"]').click();
  await page.locator("#selection-menu-toggle").click(); await page.locator("#select-all").click();
  await page.locator("#selection-menu-toggle").click();
  check("Closed mesh selection has no boundary shortcut",
    await page.locator("#select-boundary").isHidden());
  check(
    "Selection-only operations leave creation as the only undo entry",
    (await history()).past.length === createdHistory.past.length &&
      (await history()).future.length === 0,
  );

  await page.locator('[data-mode="object"]').click();
  await page.locator("#selection-menu-toggle").click();
  check(
    "Object hides all topology actions instead of disabling them",
    (await page.locator("#select-loop").isHidden()) &&
      (await page.locator("#select-boundary").isHidden()),
  );
  await page.keyboard.press("Escape");

  await page.locator("#delete").click();
  await page.locator('[data-tab="create"]').click();
  await page.locator('[data-primitive="cylinder"]').click();
  await page.getByLabel("Cylinder sides").fill("4");
  await page.getByLabel("Cylinder sides").press("Enter");
  await page.mouse.move(placement.x, placement.y);
  await page.mouse.click(placement.x, placement.y);
  await page.keyboard.press("Escape");
  await page.locator("#focus").click();
  await page.locator('[data-mode="modeling"]').click();
  await page.locator('[data-domain="edge"]').click();
  const fourEdges = await edges();
  const fourPoints = await projected();
  const fourCenter = {
    x: fourPoints.slice(4).reduce((sum, point) => sum + point.x, 0) / 4,
    y: fourPoints.slice(4).reduce((sum, point) => sum + point.y, 0) / 4,
  };
  let fourSeed = null;
  for (let index = 0; index < fourEdges.length && !fourSeed; index++) {
    if (!fourEdges[index].every((vertex) => vertex >= 4)) continue;
    const midpoint = await edgePoint(fourEdges[index]);
    const rect = await canvas.boundingBox();
    const inward = {
      x: midpoint.x + (fourCenter.x - (midpoint.x - rect.x)) * 0.035,
      y: midpoint.y + (fourCenter.y - (midpoint.y - rect.y)) * 0.035,
    };
    await page.mouse.move(inward.x, inward.y);
    const hover = (await topology()).hover;
    if (hover?.index === index && hover.faceIndex === 1)
      fourSeed = { index, point: inward };
  }
  check(
    "Four-sided cap edge can be seeded from its visible face",
    !!fourSeed,
    fourSeed,
  );
  await page.mouse.click(fourSeed.point.x, fourSeed.point.y);
  await page.locator("#selection-menu-toggle").click(); await page.locator('#select-loop').click();
  check(
    "Loop follows a four-sided cap without primitive-name rules",
    (await state()).elements.length === 4 &&
      (await state()).elements.every((index) =>
        fourEdges[index].every((vertex) => vertex >= 4),
      ),
  );
  await page.screenshot({
    path: "output/playwright/modeling-workspace/four-sided-loop.png",
  });
  await page.locator("#selection-menu-toggle").click(); await page.locator("#select-none").click();
  await page.keyboard.down("Alt");
  await page.mouse.click(fourSeed.point.x, fourSeed.point.y);
  await page.keyboard.up("Alt");
  check(
    "Alt-click uses the same edge Loop result as the button",
    (await state()).elements.length === 4 &&
      (await state()).elements.every((index) =>
        fourEdges[index].every((vertex) => vertex >= 4),
      ),
  );
  await page.setViewportSize({ width: 1024, height: 768 });
  await page.locator("#selection-menu-toggle").click();
  const narrow = await page.evaluate(() => ({
    width: innerWidth,
    scrollWidth: document.documentElement.scrollWidth,
    ringRight: document
      .querySelector('#select-ring')
      .getBoundingClientRect().right,
  }));
  check(
    "Compact workspace retains both topology actions without overflow",
    narrow.scrollWidth <= narrow.width && narrow.ringRight < narrow.width,
    narrow,
  );
  await page.screenshot({
    path: "output/playwright/modeling-workspace/topology-compact.png",
  });
  await page.keyboard.press("End");
  check("Menu supports End navigation", await page.locator("#select-ring").evaluate(el => el === document.activeElement));
  await page.keyboard.press("Home");
  await page.keyboard.press("ArrowDown");
  await page.keyboard.press("Enter");
  check("Keyboard menu command clears selection and returns focus to viewport",
    (await state()).elements.length === 0 && await page.locator("#viewport").evaluate(el => el === document.activeElement));
  await page.locator("#selection-menu-toggle").click();
  await page.keyboard.press("Escape");
  check("Escape closes menu and returns focus to its trigger",
    await page.locator("#viewport-menu").isHidden() &&
    await page.locator("#selection-menu-toggle").evaluate(el => el === document.activeElement && el.getAttribute('aria-expanded') === 'false'));
  check("No unhandled browser errors", errors.length === 0, errors);
  console.log(JSON.stringify({ passed: checks.length, errors }, null, 2));
  return { passed: checks.length, checks, errors };
}
