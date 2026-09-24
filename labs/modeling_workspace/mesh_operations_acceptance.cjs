async (page) => {
  const checks = [],
    errors = [];
  page.on("pageerror", (e) => errors.push(e.message));
  const check = (n, v) => {
    if (!v) throw Error(n);
    checks.push(n);
  };
  const state = () => page.evaluate(() => modelingProbe.state());
  const history = () => page.evaluate(() => modelingProbe.history());
  const active = async () => {
    const s = await state();
    return s.objects.find((o) => o.id === s.active);
  };
  await page.goto("http://127.0.0.1:4387");
  await page.waitForFunction(() => window.modelingProbe);
  await page.setViewportSize({ width: 1440, height: 1000 });
  await page.locator("#selection-menu-toggle").click();
  await page.locator("#select-all").click();
  await page.locator("#delete").click();
  await page.locator("[data-tab=create]").click();
  await page.locator("[data-primitive=box]").click();
  const canvas = page.locator("#scene-canvas"),
    r = await canvas.boundingBox();
  await page.mouse.click(r.x + r.width * 0.5, r.y + r.height * 0.55);
  await page.keyboard.press("Escape");
  await page.locator("#focus").click();
  await page.locator("[data-mode=modeling]").click();
  await page.locator("[data-domain=face]").click();
  const vertex = () => page.evaluate(() => modelingProbe.projectedVertices());
  const faceClick = async (indices) => {
    const p = await vertex();
    const center = indices.reduce(
      (s, i) => ({
        x: s.x + p[i].x / indices.length,
        y: s.y + p[i].y / indices.length,
      }),
      { x: 0, y: 0 },
    );
    await page.mouse.click(r.x + center.x, r.y + center.y);
  };
  await faceClick([4, 5, 6, 7]);
  check("Select real top face", (await state()).elements.length === 1);
  await page.keyboard.press("Delete");
  check("Delete opens box", (await active()).faces.length === 5);
  await page.locator("[data-domain=edge]").click();
  await page.locator("#selection-menu-toggle").click();
  await page.locator("#select-loop").click();
  const ps = await vertex();
  await page.mouse.click(
    r.x + (ps[4].x + ps[5].x) / 2,
    r.y + (ps[4].y + ps[5].y) / 2,
  );
  check("Select open boundary", (await state()).elements.length === 4);
  await page.locator("[data-tool=fill]").click();
  check(
    "Fill commits a cap on click",
    (await active()).faces.length === 6 && !(await history()).preview &&
      (await history()).past.at(-1) === "Fill",
  );
  await page.keyboard.press("Control+z");
  check(
    "Undo fill restores open boundary",
    (await active()).faces.length === 5 &&
      (await state()).domain === "edge" &&
      (await state()).elements.length === 4,
  );
  await page.locator("[data-tool=gridFill]").click();
  check(
    "Grid fill commits quads on click",
    !(await history()).preview && (await active()).faces.length === 6,
  );
  check(
    "Grid fill commits one operation",
    (await history()).past.at(-1) === "Grid fill",
  );
  await page.keyboard.press("Control+z");
  check("Undo restores the original boundary selection", (await state()).domain === 'edge' && (await state()).elements.length === 4);
  await page.locator("[data-tool=fill]").click();
  check("Click commits fill", (await history()).past.at(-1) === "Fill");
  check(
    "Confirmed fill remains editable in dock",
    await page.locator("#operation-properties [data-param=output]").isVisible(),
  );
  await page
    .locator("#operation-properties [data-param=output]")
    .selectOption("triangles");
  check(
    "Fill revision triangulates without extra history",
    (await active()).faces.length === 7 &&
      (await history()).past.at(-1) === "Fill",
  );
  await page.locator("#viewport").focus();
  await page.keyboard.press("Control+z");
  await page.keyboard.press("Control+Shift+z");
  check("Redo restores revised cap", (await active()).faces.length === 7);
  await page.locator("[data-domain=face]").click();
  await page.keyboard.press("a");
  const beforeDissolve = await active(), historyBeforeDissolve = await history();
  await page.locator("[data-tool=dissolve]").click();
  check(
    "Dissolve infers planar and commits the valid geometry once",
    !(await history()).preview && (await active()).faces.length === 6 &&
      (await history()).past.length === historyBeforeDissolve.past.length + 1 &&
      await page.locator("#operation-properties [data-param=planar]").inputValue() === "true",
  );
  const dissolved = await state(), dissolvedHistory = await history();
  await page.locator("#operation-properties [data-param=planar]").selectOption("false");
  check("Invalid Last nonplanar revision keeps geometry, selection and history",
    JSON.stringify(await state()) === JSON.stringify(dissolved) &&
    JSON.stringify((await history()).past) === JSON.stringify(dissolvedHistory.past));
  await page.locator("#operation-properties [data-param=planar]").selectOption("true");
  check("Last planar revision retains one undo step", (await history()).past.length === historyBeforeDissolve.past.length + 1);
  await page.locator("#viewport").focus();
  await page.keyboard.press("Control+z");
  check("Dissolve undo restores prior subdivisions", JSON.stringify(await active()) === JSON.stringify(beforeDissolve));
  await page.keyboard.press("Escape");
  // A second clean box verifies that the removed Target Weld entry stays absent
  // and that ordered point merge remains available.
  await page.goto("http://127.0.0.1:4387");
  await page.waitForFunction(() => window.modelingProbe);
  await page.locator("[data-mode=modeling]").click();
  await page.locator("[data-domain=vertex]").click();
  await page.locator("#focus").click();
  check("Removed Target Weld has no tool entry",
    await page.locator('[data-tool=targetWeld]').count() === 0);
  const p = await vertex(),
    rect = await canvas.boundingBox();
  const before = await active();
  await page.keyboard.press("q");
  await page.mouse.click(rect.x + p[4].x, rect.y + p[4].y);
  await page.keyboard.down("Shift");
  await page.mouse.click(rect.x + p[5].x, rect.y + p[5].y);
  await page.keyboard.up("Shift");
  await page.keyboard.press("m");
  check("Ordered vertex selection exposes active destination", await page.getByRole("menuitem", {name:"At active",exact:true}).isVisible());
  await page.getByRole("menuitem", {name:"At active",exact:true}).click();
  const merged = await active(), mergedState = await state();
  check("Merge preserves last clicked destination", merged.vertices.length === before.vertices.length - 1 &&
    JSON.stringify(merged.vertices[mergedState.elements[0]]) === JSON.stringify(before.vertices[5]));
  await page.keyboard.press("Control+z");
  check("Ordered merge undo restores source", JSON.stringify(await active()) === JSON.stringify(before));
  await page.keyboard.press("a");
  await page.keyboard.press("m");
  check("Select all does not invent first or active ordering", await page.getByRole("menuitem", {name:"At active",exact:true}).count() === 0);
  const beforeDistance = await active(), historyBeforeDistance = await history();
  await page.getByRole("menuitem", {name:"By distance",exact:true}).click();
  check("Zero-distance weld commits one editable history entry without moving vertices",
    JSON.stringify(await active()) === JSON.stringify(beforeDistance) &&
    (await history()).past.length === historyBeforeDistance.past.length + 1 &&
    !(await history()).preview &&
    await page.locator("#operation-properties [data-param=threshold]").isVisible());
  check("Zero weld points to Last Distance",
    (await page.locator("#status-hint").textContent()).trim() ===
      "Merged 0 vertices · raise Distance in Last operation");
  await page.locator("#operation-properties [data-param=threshold]").fill("100");
  await page.locator("#operation-properties [data-param=threshold]").press("Enter");
  check("Raising Last Distance welds vertices without appending history",
    (await active()).vertices.length < beforeDistance.vertices.length &&
    (await history()).past.length === historyBeforeDistance.past.length + 1 &&
    !(await history()).preview);
  await page.locator("#viewport").focus();
  await page.keyboard.press("Control+z");
  check("Distance weld undo restores original geometry", JSON.stringify(await active()) === JSON.stringify(beforeDistance));
  await page.screenshot({
    path: "output/playwright/modeling-workspace/mesh-tools.png",
  });
  check("No runtime errors", !errors.length);
  return { passed: checks.length, checks, errors };
}
