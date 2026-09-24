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
  await page.locator("[data-primitive=plane]").click();
  const canvas = page.locator("#scene-canvas"),
    r = await canvas.boundingBox();
  await page.mouse.click(r.x + r.width / 2, r.y + r.height * 0.55);
  await page.keyboard.press("Escape");
  await page.locator("#duplicate").click();
  await page.getByLabel("Position Z", { exact: true }).fill("2");
  await page.getByLabel("Position Z", { exact: true }).press("Enter");
  await page.locator("#viewport").focus();
  await page.keyboard.press("a");
  await page.keyboard.press("Control+j");
  check("Two planes join without welding", (await active()).faces.length === 2);
  await page.locator("#focus").click();
  await page.locator("[data-mode=modeling]").click();
  await page.locator("[data-domain=face]").click();
  await page.keyboard.press("a");
  const before = await state(),
    count = (await history()).past.length;
  await page.locator("[data-tool=bridge]").click();
  check(
    "Bridge faces removes input caps and commits the connection once",
    !(await history()).preview && (await active()).faces.length === 4 &&
      (await history()).past.length === count + 1,
  );
  await page.locator("#operation-properties [data-param=cuts]").fill("1");
  check(
    "Last operation adds an intermediate bridge ring without another edit",
    (await active()).faces.length === 8 &&
      (await page
        .locator("#operation-properties [data-param=cuts]")
        .inputValue()) === "1" && (await history()).past.length === count + 1,
  );
  await page.locator("#operation-properties [data-param=cuts]").fill("2");
  check(
    "Last operation owns cuts without a bottom form",
    (await page
      .locator("#operation-properties [data-param=cuts]")
      .inputValue()) === "2" && (await active()).faces.length === 12 &&
      await page.locator("#operation-overlay").count() === 0,
  );
  await page.locator("#operation-properties [data-param=cuts]").press("Enter");
  check(
    "Bridge is one undo step",
    (await history()).past.length === count + 1 &&
      (await history()).past.at(-1) === "Bridge",
  );
  await page.locator("#operation-properties [data-param=cuts]").fill("3");
  await page.locator("#operation-properties [data-param=cuts]").press("Enter");
  check(
    "Confirmed bridge can be revised without another history step",
    (await active()).faces.length === 16 &&
      (await history()).past.length === count + 1,
  );
  await page.locator("#viewport").focus();
  await page.keyboard.press("Control+z");
  check(
    "Undo restores both original planes",
    JSON.stringify((await state()).objects) === JSON.stringify(before.objects),
  );
  await page.keyboard.press("Control+Shift+z");
  check("Redo restores revised bridge", (await active()).faces.length === 16);
  // Dissolve only coplanar subdivisions while retaining the four sides.
  await page.keyboard.press("a");
  const beforeDissolve = await state(), beforeDissolveHistory = await history();
  await page.locator("[data-tool=dissolve]").click();
  check("Dissolve infers planar and commits once",
    (await active()).faces.length === 4 &&
    (await history()).past.length === beforeDissolveHistory.past.length + 1 &&
    await page.locator("#operation-properties [data-param=planar]").inputValue() === "true");
  const dissolved = await state(), dissolvedHistory = await history();
  await page.locator("#operation-properties [data-param=planar]").selectOption("false");
  check("Last nonplanar failure preserves geometry, selection and history",
    JSON.stringify(await state()) === JSON.stringify(dissolved) &&
    JSON.stringify((await history()).past) === JSON.stringify(dissolvedHistory.past) &&
    (await page.locator("#status-hint").textContent()).includes("crosses itself"));
  await page.locator("#operation-properties [data-param=planar]").selectOption("true");
  check(
    "Last planar setting retains side corners without a second history entry",
    (await active()).faces.length === 4 &&
    (await history()).past.length === beforeDissolveHistory.past.length + 1,
  );
  check("Dissolve commits once", (await history()).past.at(-1) === "Dissolve");
  await page.locator("#viewport").focus();
  await page.keyboard.press("Control+z");
  check(
    "Dissolve undo restores subdivisions",
    (await active()).faces.length === 16,
  );
  await page.locator("[data-mode=object]").click();
  check(
    "Object hides connection tools",
    await page.locator("[data-tool=bridge]").isHidden(),
  );
  check("No runtime errors", !errors.length);
  return { passed: checks.length, checks, errors };
}
