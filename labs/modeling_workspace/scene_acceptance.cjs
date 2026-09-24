// Scene interactions use real browser input; probes are read-only observations.
async (page) => {
  page.setDefaultTimeout(10000);
  const checks = [],
    errors = [];
  page.on("pageerror", (error) => errors.push(error.message));
  const state = () => page.evaluate(() => modelingProbe.state());
  const history = () => page.evaluate(() => modelingProbe.history());
  const camera = () => page.evaluate(() => modelingProbe.camera());
  const display = () => page.evaluate(() => modelingProbe.display());
  const gizmo = () => page.evaluate(() => modelingProbe.gizmo());
  const active = (s) => s.objects.find((o) => o.id === s.active);
  const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
  const check = (name, passed, actual) => {
    checks.push({ name, passed });
    if (!passed) throw new Error(name + "\nActual: " + JSON.stringify(actual));
  };
  const fresh = async () => {
    for (const button of ["left", "middle", "right"])
      await page.mouse.up({ button });
    for (const key of ["w", "a", "s", "d", "q", "e", "Shift"])
      await page.keyboard.up(key);
    await page.goto("http://127.0.0.1:4387/");
    await page.waitForFunction(() => window.modelingProbe?.gizmo());
  };
  const field = (name) => page.getByLabel(name, { exact: true });
  const input = async (name, value) => {
    await field(name).fill(String(value));
    await field(name).press("Enter");
  };
  const tool = (name) =>
    page.locator('.tool-rail [data-tool="' + name + '"]').click();
  const point = async (p) => {
    const rect = await page.locator("#scene-canvas").boundingBox();
    return { x: rect.x + p.x, y: rect.y + p.y };
  };
  const click = async (p) => {
    const v = await point(p);
    await page.mouse.click(v.x, v.y);
  };
  const dragAxis = async (axis, pixels, finish = true) => {
    const g = await gizmo(),
      end = g.axes[axis].end;
    const p = await point({
      x: g.origin.x + (end.x - g.origin.x) * 0.8,
      y: g.origin.y + (end.y - g.origin.y) * 0.8,
    });
    const direction = g.axes[axis].screen,
      length = Math.hypot(direction.x, direction.y);
    await page.mouse.move(p.x, p.y);
    await page.mouse.down();
    await page.mouse.move(
      p.x + (direction.x / length) * pixels,
      p.y + (direction.y / length) * pixels,
      { steps: 10 },
    );
    if (finish) await page.mouse.up();
  };
  const beginRing = async (axis = 2) => {
    const g = await gizmo();
    // Use a ring segment away from the intersections, like a human would.
    let sample = 8,
      best = -1;
    for (let i = 1; i < 64; i++) {
      const p = g.rings[axis][i];
      const clearance = Math.min(
        ...g.rings
          .filter((_, a) => a !== axis)
          .flat()
          .map((q) => Math.hypot(q.x - p.x, q.y - p.y)),
      );
      if (clearance > best) {
        best = clearance;
        sample = i;
      }
    }
    const start = await point(g.rings[axis][sample]);
    const end = await point(g.rings[axis][(sample + 8) % 64]);
    await page.mouse.move(start.x, start.y);
    await page.mouse.down();
    return { start, end };
  };
  await page.setViewportSize({ width: 1600, height: 1000 });
  await fresh();
  let original = await state();
  await input("Rotation Z", 90);
  let s = await state();
  check(
    "Inspector rotation changes object TRS without rewriting source vertices",
    active(s).rotation[2] === 90 &&
      same(active(s).vertices, active(original).vertices),
    active(s),
  );
  let projected = await page.evaluate(() => modelingProbe.projectedVertices());
  await input("Scale X", 2);
  check(
    "Local scale retains rotation and source geometry",
    active(await state()).scale[0] === 2 &&
      same(active(await state()).rotation, [0, 0, 90]) &&
      same(active(await state()).vertices, active(original).vertices),
    active(await state()),
  );
  check(
    "Rendered vertices move after object scaling",
    !same(
      projected,
      await page.evaluate(() => modelingProbe.projectedVertices()),
    ),
    await page.evaluate(() => modelingProbe.projectedVertices()),
  );
  const transformed = await state(),
    inputHistory = await history();
  await field("Rotation Z").fill("35");
  await field("Rotation Z").press("Escape");
  check(
    "Esc restores rotation without a history entry",
    same(await state(), transformed) && same(await history(), inputHistory),
    await state(),
  );
  await input("Scale X", 0);
  check(
    "Zero scale is rejected without a singular object transform",
    same((await state()).objects, transformed.objects) &&
      same(await history(), inputHistory),
    active(await state()),
  );
  await page.locator("#undo").click();
  check(
    "Undo scale preserves the preceding rotation",
    active(await state()).scale[0] === 1 &&
      active(await state()).rotation[2] === 90,
    active(await state()),
  );
  await page.locator("#redo").click();
  check(
    "Redo restores object TRS exactly",
    same((await state()).objects, transformed.objects),
    active(await state()),
  );
  const downloadPromise = page.waitForEvent("download");
  await page.locator("#export").click();
  const download = await downloadPromise;
  let exported = "";
  for await (const chunk of await download.createReadStream())
    exported += chunk.toString();
  const vertex = exported
    .split("\n")
    .find((line) => line.startsWith("v "))
    .split(" ")
    .slice(1)
    .map(Number);
  check(
    "OBJ export includes rotation and scale in world positions",
    Math.abs(vertex[0] - 1.5) < 1e-6 &&
      Math.abs(vertex[1] + 3.6) < 1e-6 &&
      Math.abs(vertex[2]) < 1e-6,
    vertex,
  );

  await fresh();
  original = await state();
  await tool("rotate");
  const ring = await beginRing();
  await page.mouse.move(ring.end.x, ring.end.y, { steps: 12 });
  await page.mouse.up();
  s = await state();
  check(
    "Rotation ring drags a genuine 45 degree object rotation",
    Math.abs(active(s).rotation[2] - 45) < 1 &&
      same(active(s).vertices, active(original).vertices),
    active(s).rotation,
  );
  check(
    "Rotation drag creates one history entry",
    (await history()).past.length === 1 && !(await history()).preview,
    await history(),
  );
  const rotateBefore = await state();
  const cancelledRing = await beginRing();
  await page.mouse.move(cancelledRing.end.x, cancelledRing.end.y, { steps: 6 });
  await page.keyboard.press("Escape");
  await page.mouse.up();
  check(
    "Cancelling a rotation restores selection and transform",
    same(await state(), rotateBefore) && (await history()).past.length === 1,
    await state(),
  );
  await beginRing();
  await page.keyboard.press("z");
  await page.keyboard.type("30");
  await page.keyboard.press("Enter");
  await page.mouse.up();
  check(
    "Typing an angle during a constrained gesture applies an exact delta",
    Math.abs(active(await state()).rotation[2] - 75) < 1 &&
      (await history()).past.length === 2,
    active(await state()).rotation,
  );
  const noOp = await state(),
    noOpHistory = await history();
  await beginRing();
  await page.mouse.up();
  check(
    "Clicking a rotation ring without moving adds no history",
    same(await state(), noOp) && same(await history(), noOpHistory),
    await history(),
  );
  await page.locator("#snap").click();
  await beginRing();
  await page.mouse.move(
    (await point((await gizmo()).rings[2][11])).x,
    (await point((await gizmo()).rings[2][11])).y,
    { steps: 8 },
  );
  await page.mouse.up();
  const snappedAngle =
    active(await state()).rotation[2] - active(noOp).rotation[2];
  check(
    "Angle snapping rounds rotation deltas to 15 degrees",
    Math.abs(snappedAngle / 15 - Math.round(snappedAngle / 15)) < 1e-6,
    snappedAngle,
  );
  await page.locator("#undo").click();
  await page.locator("#snap").click();
  await page.screenshot({
    path: "output/playwright/modeling-workspace/rotation.png",
  });

  await tool("scale");
  await page.locator('[data-mode="modeling"]').click();
  await page.locator('[data-mode="object"]').click();
  check("Mode switching resets scale parameters to identity", (await page.locator('.offset-fields input').allTextContents()).length === 3 && await field('Scale factor X').inputValue() === '1' && await field('Scale factor Y').inputValue() === '1' && await field('Scale factor Z').inputValue() === '1', await page.locator('#operation-panel').innerText());
  const scaleBefore = await state();
  await dragAxis(0, 50);
  s = await state();
  check(
    "Axis scale follows the rotated local axis",
    Math.abs(active(s).scale[0] - 1.5) < 0.03 &&
      active(s).scale[1] === 1 &&
      same(active(s).position, active(scaleBefore).position) &&
      same(active(s).vertices, active(scaleBefore).vertices),
    active(s),
  );
  const beforeUniform = await state();
  const center = await point((await gizmo()).origin);
  await page.mouse.move(center.x, center.y);
  await page.mouse.down();
  await page.keyboard.type("2");
  await page.keyboard.press("Enter");
  await page.mouse.up();
  check(
    "Center scale handle accepts a uniform numeric factor",
    active(await state()).scale.every(
      (v, i) => Math.abs(v - active(beforeUniform).scale[i] * 2) < 1e-6,
    ),
    active(await state()).scale,
  );
  const scaleCancel = await state(),
    scaleHistory = await history();
  await dragAxis(1, 25, false);
  await page.keyboard.press("Escape");
  await page.mouse.up();
  check(
    "Scale cancellation restores exact object state and history",
    same(await state(), scaleCancel) && same(await history(), scaleHistory),
    await state(),
  );
  await dragAxis(0, 0, false);
  await page.keyboard.type("0");
  await page.keyboard.press("Enter");
  await page.mouse.up();
  check(
    "Invalid typed scale cancels rather than committing the last preview",
    same(await state(), scaleCancel) && same(await history(), scaleHistory),
    await state(),
  );
  await page.screenshot({
    path: "output/playwright/modeling-workspace/scale.png",
  });

  await fresh();
  await page
    .locator("#hierarchy .object-row")
    .nth(1)
    .click({ modifiers: ["Shift"] });
  original = await state();
  await tool("rotate");
  await field("Rotation angle X").fill("90");
  await page.locator("#apply-offset").click();
  s = await state();
  check(
    "Group rotation moves origins around the shared pivot",
    Math.abs(s.objects[0].position[1] + 0.33) < 1e-6 &&
      Math.abs(s.objects[1].position[1] - 0.33) < 1e-6 &&
      Math.abs(s.objects[0].position[2] - 0.42) < 1e-6,
    s.objects.slice(0, 2).map((o) => o.position),
  );
  check(
    "Group rotation preserves each source mesh and untouched objects",
    s.objects.every((o, i) => same(o.vertices, original.objects[i].vertices)) &&
      same(s.objects.slice(2), original.objects.slice(2)),
    s.objects,
  );
  await tool("scale");
  await field("Scale factor X").fill("2");
  await page.locator("#apply-offset").click();
  check(
    "Group local scaling preserves individual origins",
    (await state()).objects
      .slice(0, 2)
      .every(
        (o, i) => o.scale[0] === 2 && same(o.position, s.objects[i].position),
      ),
    (await state()).objects.slice(0, 2),
  );

  await fresh();
  await input("Rotation Z", 90);
  await input("Scale X", 2);
  await page.locator('[data-mode="modeling"]').click();
  await tool("select");
  projected = await page.evaluate(() => modelingProbe.projectedVertices());
  const top = {
    x: projected.slice(4).reduce((a, p) => a + p.x, 0) / 4,
    y: projected.slice(4).reduce((a, p) => a + p.y, 0) / 4,
  };
  await click(top);
  check(
    "Transformed mesh picking still selects the true top polygon",
    same((await state()).elements, [1]),
    await state(),
  );
  const beforeFace = await state();
  const beforeFaceHistory = await history();
  await tool("scale");
  await dragAxis(0, 0);
  await page.locator("#apply-offset").click();
  check(
    "Identity component transforms on a rotated mesh add no edits",
    same(await state(), beforeFace) && same(await history(), beforeFaceHistory),
    await history(),
  );
  await tool("move");
  await field("Move offset X").fill("1");
  await page.locator("#apply-offset").click();
  s = await state();
  check(
    "World axis face move converts back into rotated local coordinates",
    active(s)
      .vertices.slice(4)
      .every(
        (v, i) =>
          Math.abs(v[1] - active(beforeFace).vertices[i + 4][1] + 1) < 1e-6 &&
          Math.abs(v[0] - active(beforeFace).vertices[i + 4][0]) < 1e-6,
      ) &&
      same(
        active(s).vertices.slice(0, 4),
        active(beforeFace).vertices.slice(0, 4),
      ),
    active(s).vertices,
  );
  check(
    "Component editing preserves the object transform",
    same(active(s).position, active(beforeFace).position) &&
      same(active(s).rotation, active(beforeFace).rotation) &&
      same(active(s).scale, active(beforeFace).scale),
    active(s),
  );
  await page.locator('[data-mode="object"]').click();
  check(
    "Returning to Object retains the same edited object identity",
    (await state()).active === beforeFace.active &&
      (await display()).opacity.every((n) => n === 1) &&
      !(await page.locator(".domains").isVisible()),
    await state(),
  );
  await page.locator("#undo").click();
  check(
    "Undo a component edit in Object restores geometry without switching mode",
    (await state()).mode === "object" &&
      same(active(await state()).vertices, active(beforeFace).vertices) &&
      !(await page.locator(".domains").isVisible()),
    await state(),
  );
  await page.locator("#redo").click();
  check(
    "Redo retains the current mode while restoring component geometry",
    (await state()).mode === "object" &&
      same(active(await state()).vertices, active(s).vertices),
    await state(),
  );

  await fresh();
  original = await state();
  let originalCamera = await camera();
  await page.locator("#isolate").click();
  check(
    "Focus in Object isolates selection without changing visibility or history",
    same((await display()).visibleIds, original.selection) &&
      same(await state(), original) &&
      (await history()).past.length === 0,
    { state: await state(), display: await display() },
  );
  check(
    "Focus orbit begins at the selected bounding box center",
    (await camera()).target.every(
      (v, i) => Math.abs(v - active(original).position[i]) < 1e-6,
    ),
    await camera(),
  );
  const focusedCamera = await camera();
  let rect = await page.locator("#scene-canvas").boundingBox();
  await page.mouse.move(rect.x + rect.width * 0.7, rect.y + rect.height * 0.6);
  await page.mouse.down({ button: "middle" });
  await page.mouse.move(
    rect.x + rect.width * 0.7 + 65,
    rect.y + rect.height * 0.6 + 20,
    { steps: 10 },
  );
  await page.mouse.up({ button: "middle" });
  check(
    "Focused orbit keeps its center fixed without changing selection",
    same((await camera()).target, focusedCamera.target) &&
      !same((await camera()).position, focusedCamera.position) &&
      same(await state(), original),
    await camera(),
  );
  await page.locator('[data-mode="modeling"]').click();
  check(
    "Focus remains independent of Object and Modeling",
    (await camera()).focus.length === 1 && (await state()).mode === "modeling",
    await camera(),
  );
  await page.locator("#isolate").click();
  check(
    "Leaving focus restores the original scene camera and visible objects",
    (await camera()).position.every(
      (v, i) => Math.abs(v - originalCamera.position[i]) < 1e-8,
    ) &&
      same((await camera()).target, originalCamera.target) &&
      (await display()).visibleIds.length === 9 &&
      (await state()).mode === "modeling",
    await camera(),
  );
  check(
    "Focus and mode changes add no geometry history",
    (await history()).past.length === 0,
    await history(),
  );
  await tool("select");
  projected = await page.evaluate(() => modelingProbe.projectedVertices());
  await click({
    x: projected.slice(4).reduce((a, p) => a + p.x, 0) / 4,
    y: projected.slice(4).reduce((a, p) => a + p.y, 0) / 4,
  });
  await page.locator("#isolate").click();
  await page.locator("#focus").click();
  check(
    "Frame in Modeling retargets orbit to the selected face",
    Math.abs((await camera()).target[2] - 1.5) < 1e-6,
    await camera(),
  );
  await page.locator("#isolate").click();
  await page.locator('[data-mode="object"]').click();
  await page.getByLabel("Hide Back wall", { exact: true }).click();
  const hiddenBefore = await state();
  await page.locator("#isolate").click();
  await page.locator("#isolate").click();
  check(
    "Leaving focus keeps previously hidden objects hidden",
    same(await state(), hiddenBefore) &&
      (await display()).visibleIds.length === 8,
    await display(),
  );
  await page.locator("#isolate").click();
  await page.locator("#selection-menu-toggle").click(); await page.locator("#select-all").click();
  check(
    "Select all while focused is limited to visible focus members",
    (await state()).selection.length === 1,
    (await state()).selection,
  );
  await page.locator("#hierarchy .object-row").nth(1).click();
  check(
    "Selecting an outside object in Hierarchy exits focus coherently",
    (await camera()).focus.length === 0 &&
      active(await state()).name === "Foundation" &&
      (await display()).visibleIds.length === 8,
    await camera(),
  );

  await fresh();
  await page.locator("#projection").click();
  originalCamera = await camera();
  projected = await page.evaluate(() => modelingProbe.projectedVertices());
  await page.locator("#isolate").click();
  await page.locator("#projection").click();
  await page.locator("#isolate").click();
  const restoredProjection = await page.evaluate(() =>
    modelingProbe.projectedVertices(),
  );
  check(
    "Focus exit restores orthographic framing after projection changes",
    (await camera()).orthographic &&
      restoredProjection.every(
        (p, i) =>
          Math.hypot(p.x - projected[i].x, p.y - projected[i].y) < 0.001,
      ),
    { before: projected, after: restoredProjection },
  );
  await page.locator("#isolate").click();
  await page.locator("#delete").click();
  check(
    "Deleting the last focused object returns to the scene",
    (await camera()).focus.length === 0 &&
      (await display()).visibleIds.length === 8,
    await camera(),
  );
  await page.locator("#undo").click();
  check(
    "Undo focus deletion restores the object without reinstating a view mode",
    (await state()).objects.length === 9 && (await camera()).focus.length === 0,
    await state(),
  );
  await input("Rotation Z", 15);
  await page.locator("#hierarchy .object-row").nth(1).click();
  await page.locator("#isolate").click();
  await page.locator("#undo").click();
  check("Undo selecting an object outside focus reveals it in the scene",
    (await camera()).focus.length === 0 && active(await state()).name === "Loading platform" &&
    (await display()).visibleIds.includes((await state()).active), await camera());

  await fresh();
  original = await state();
  originalCamera = await camera();
  rect = await page.locator("#scene-canvas").boundingBox();
  await page.mouse.move(rect.x + rect.width * 0.7, rect.y + rect.height * 0.6);
  await page.mouse.down({ button: "right" });
  await page.mouse.move(
    rect.x + rect.width * 0.7 + 70,
    rect.y + rect.height * 0.6 - 30,
    { steps: 8 },
  );
  check(
    "RMB looks around from a fixed camera position",
    (await camera()).flying &&
      (await camera()).position.every(
        (v, i) => Math.abs(v - originalCamera.position[i]) < 1e-8,
      ) &&
      !same((await camera()).target, originalCamera.target),
    await camera(),
  );
  await page.keyboard.down("w");
  await page.waitForFunction(position => modelingProbe.camera().position.some(
    (value, index) => Math.abs(value - position[index]) > 1e-6), originalCamera.position,
    { timeout: 5000 });
  await page.keyboard.up("w");
  check(
    "WASD fly moves the camera without invoking editor actions",
    !same((await camera()).position, originalCamera.position) &&
      same(await state(), original) &&
      (await page.evaluate(() => modelingProbe.tool())) === "move" &&
      (await history()).past.length === 0,
    { camera: await camera(), state: await state() },
  );
  const flyBeforeUp = await camera();
  await page.keyboard.down("e");
  await page.waitForFunction(z => modelingProbe.camera().position[2] > z,
    flyBeforeUp.position[2], { timeout: 5000 });
  await page.keyboard.up("e");
  check(
    "Fly E changes elevation without selecting Rotate",
    (await camera()).position[2] > flyBeforeUp.position[2] &&
      (await page.evaluate(() => modelingProbe.tool())) === "move",
    await camera(),
  );
  const speedBefore = (await camera()).speed;
  await page.mouse.wheel(0, -150);
  check(
    "Scroll while flying changes navigation speed",
    (await camera()).speed > speedBefore,
    await camera(),
  );
  await page.keyboard.down("w");
  await page.mouse.up({ button: "right" });
  const stoppedCamera = await camera();
  await page.waitForTimeout(150);
  await page.keyboard.up("w");
  check(
    "Releasing RMB clears held movement keys and stops flight",
    !(await camera()).flying &&
      (await camera()).position.every(
        (v, i) => Math.abs(v - stoppedCamera.position[i]) < 1e-8,
      ),
    await camera(),
  );
  await page.locator("#viewport").press("e");
  check(
    "Editor transform shortcuts resume after flight ends",
    (await page.evaluate(() => modelingProbe.tool())) === "rotate",
    await page.evaluate(() => modelingProbe.tool()),
  );
  await field("Object name").fill("weqr");
  check(
    "Typing navigation and tool letters stays inside text inputs",
    active(await state()).name === "weqr" &&
      !(await camera()).flying &&
      (await page.evaluate(() => modelingProbe.tool())) === "rotate",
    await state(),
  );
  await field("Object name").press("Escape");
  await page.mouse.move(rect.x + rect.width * 0.7, rect.y + rect.height * 0.6);
  await page.mouse.down({ button: "right" });
  await page.keyboard.down("w");
  await page.keyboard.press("Escape");
  const escapedCamera = await camera();
  await page.waitForTimeout(120);
  await page.keyboard.up("w");
  await page.mouse.up({ button: "right" });
  check(
    "Esc releases flight and clears its movement state",
    !(await camera()).flying &&
      (await camera()).position.every(
        (v, i) => Math.abs(v - escapedCamera.position[i]) < 1e-8,
      ),
    await camera(),
  );

  await fresh();
  await tool("rotate");
  await page.locator("#isolate").click();
  await page.mouse.move(20, 20);
  await page.screenshot({
    path: "output/playwright/modeling-workspace/focus.png",
  });
  await page.setViewportSize({ width: 1280, height: 800 });
  await page.screenshot({
    path: "output/playwright/modeling-workspace/scene-compact.png",
  });
  check(
    "Compact scene layout fits and keeps mode and focus controls accessible",
    (await page.evaluate(
      () =>
        document.documentElement.scrollWidth === innerWidth &&
        document.documentElement.scrollHeight === innerHeight,
    )) && (await page.locator("#isolate").isVisible()),
    await page.locator("#isolate").innerText(),
  );
  check(
    "Scene interactions produce no unhandled errors",
    errors.length === 0,
    errors,
  );
  await page.setViewportSize({ width: 1600, height: 1000 });
  return {
    passed: checks.length,
    failed: checks.filter((c) => !c.passed).length,
    checks,
    errors,
  };
}
