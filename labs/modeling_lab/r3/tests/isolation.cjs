const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { state, worldPoint, click, createBlock, start } = require('./input-helpers.cjs');

function sourceFiles(directory) {
  return fs.readdirSync(directory, { withFileTypes: true }).flatMap(item => {
    const filename = path.join(directory, item.name);
    return item.isDirectory() ? sourceFiles(filename) : item.name.endsWith('.js') ? [filename] : [];
  });
}

async function run() {
  const root = path.resolve(__dirname, '../src');
  for (const filename of sourceFiles(root)) {
    if (path.basename(filename) === 'input-router.js') continue;
    const source = fs.readFileSync(filename, 'utf8');
    assert.doesNotMatch(source, /(?:app\.|this\.)?level\s*(?:===|!==)\s*['"](?:object|modeling)['"]/);
  }
  console.log('PASS only input-router.js tests the active editing level');

  const session = await start();
  const { page } = session;
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  try {
    await page.keyboard.press('Tab');
    assert.equal((await state(page)).level, 'object');
    assert.equal((await state(page)).status, 'Modeling · select a mesh first');
    console.log('PASS Tab refuses Modeling without a selected mesh');
    await createBlock(page, [0, 0], [2, 2], 2);
    await createBlock(page, [4, 0], [6, 2], 2);
    await click(page, page.locator('[data-mode="modeling"]'));
    assert.equal((await state(page)).level, 'modeling');
    assert.equal((await state(page)).status,
      'Modeling · 1 vertex · 2 edge · 3 face · Alt+click loop · L linked · G R S · Tab object');
    await click(page, page.locator('[data-mode="object"]'));
    assert.equal((await state(page)).level, 'object');
    console.log('PASS mode bar buttons and Tab switch the same editing level');
    const front = await worldPoint(page, [1, 0, 1]);
    const top = await worldPoint(page, [1, 1, 2]);
    const other = await worldPoint(page, [5, 0, 1]);
    await page.mouse.click(front.x, front.y);
    let current = await state(page);
    const empty = current.scene.componentSelection;
    for (const key of ['1', '2', '3']) await page.keyboard.press(key);
    current = await state(page);
    assert.deepEqual(current.scene.componentSelection, empty);
    assert.equal(current.level, 'object');
    assert.ok(!current.status.includes('selection'));
    console.log('PASS Object face click and 1/2/3 leave component selection unchanged');

    await page.keyboard.press('Tab');
    await page.mouse.click(front.x, front.y);
    await page.keyboard.down('Shift');
    await page.mouse.click(top.x, top.y);
    await page.keyboard.up('Shift');
    current = await state(page);
    assert.equal(current.scene.componentSelection.byObject['block-1'].faces.length, 2);
    await page.keyboard.press('Tab');
    assert.equal((await state(page)).componentHighlightCount, 0);
    await page.keyboard.press('Tab');
    assert.equal((await state(page)).scene.componentSelection.byObject['block-1'].faces.length, 2);
    console.log('PASS Modeling faces survive Tab while Object renders no component highlights');

    const objectsBefore = (await state(page)).scene.objectSelection;
    await page.mouse.click(other.x, other.y);
    assert.deepEqual((await state(page)).scene.objectSelection, objectsBefore);
    console.log('PASS Modeling click on a non-participant does not alter Object selection');

    await page.mouse.click(top.x, top.y);
    const oldZ = (await state(page)).scene.objects[0].mesh.vertices[4][2];
    await page.keyboard.press('g');
    await page.keyboard.press('z');
    await page.keyboard.type('0.32');
    await page.keyboard.press('Enter');
    current = await state(page);
    assert.ok(current.scene.objects[0].mesh.vertices[4][2] > oldZ + 0.319);
    await page.keyboard.press('Tab');
    await page.keyboard.press('Control+Z');
    current = await state(page);
    assert.equal(current.level, 'modeling');
    assert.equal(current.status, 'Undo: Move (Modeling)');
    assert.equal(current.scene.objects[0].mesh.vertices[4][2], oldZ);
    console.log('PASS undo of a Modeling move from Object restores Modeling level and status');

    await page.keyboard.press('Tab');
    await page.keyboard.press('Control+Y');
    current = await state(page);
    assert.equal(current.level, 'modeling');
    assert.equal(current.status, 'Redo: Move (Modeling)');
    await page.keyboard.press('Control+Z');
    assert.equal((await state(page)).scene.objects[0].mesh.vertices[4][2], oldZ);
    console.log('PASS redo of a Modeling move from Object restores Modeling level and status');

    await page.keyboard.press('Tab');
    const material = await page.locator('[data-material="Concrete"]').boundingBox();
    await page.mouse.move(material.x + material.width / 2, material.y + material.height / 2);
    await page.mouse.down();
    await page.mouse.move(front.x, front.y, { steps: 12 });
    await page.mouse.up();
    current = await state(page);
    assert.equal(current.scene.objects[0].mesh.faces.filter(face => face.material === 'Concrete').length, 1);
    assert.ok(current.scene.componentSelection.byObject['block-1'].faces.length > 0);
    console.log('PASS Object material drag paints one hovered face despite saved Modeling faces');

    await page.keyboard.down('Shift');
    await click(page, page.locator('[data-object="block-2"]'));
    await page.keyboard.up('Shift');
    await page.keyboard.press('Tab');
    const secondTop = await worldPoint(page, [5, 1, 2]);
    await page.mouse.click(top.x, top.y);
    await page.keyboard.down('Shift');
    await page.mouse.click(secondTop.x, secondTop.y);
    await page.keyboard.up('Shift');
    current = await state(page);
    assert.equal(current.scene.componentSelection.byObject['block-1'].faces.length, 1);
    assert.equal(current.scene.componentSelection.byObject['block-2'].faces.length, 1);
    await page.keyboard.press('g');
    await page.keyboard.press('z');
    await page.keyboard.type('0.32');
    await page.keyboard.press('Enter');
    current = await state(page);
    assert.equal(current.scene.objects[0].mesh.vertices[4][2], 2.32);
    assert.equal(current.scene.objects[1].mesh.vertices[4][2], 2.32);
    assert.deepEqual(current.scene.objects.map(object => object.transform.position), [[1, 1, 0], [5, 1, 0]]);
    console.log('PASS one Modeling move edits selected faces across two local meshes');
    await page.keyboard.press('Tab');
    const ordinaryTarget = (await state(page)).camera.target;
    await page.keyboard.press('/');
    const viewport = await page.locator('#viewport').boundingBox();
    await page.mouse.move(viewport.x + viewport.width / 2, viewport.y + viewport.height / 2);
    await page.mouse.wheel(0, 100);
    assert.notDeepEqual((await state(page)).camera.target, ordinaryTarget);
    await page.keyboard.press('Tab');
    assert.equal((await state(page)).focus.active, true);
    await page.keyboard.press('/');
    assert.equal((await state(page)).focus.active, false);
    assert.deepEqual((await state(page)).camera.target, ordinaryTarget);
    console.log('PASS Focus survives Tab and can exit in Modeling while restoring the ordinary target');
    assert.deepEqual(errors, []);
  } finally { await session.close(); }
}

run().catch(error => { console.error(error); process.exitCode = 1; });
