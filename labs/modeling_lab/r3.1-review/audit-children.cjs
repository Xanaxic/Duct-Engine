const path = require('node:path');
const { pathToFileURL } = require('node:url');
const { spawn } = require('node:child_process');
const { chromium } = require(path.resolve(__dirname, '../r3/node_modules/playwright'));

const root = path.resolve(__dirname, '../r3');
const server = spawn(process.execPath, ['serve.cjs'], { cwd: root, stdio: 'ignore' });

async function rects(page, selectors) {
  return page.evaluate(list => list.map(selector => {
    const element = document.querySelector(selector);
    if (!element) return `${selector}=MISSING`;
    const rect = element.getBoundingClientRect();
    const style = getComputedStyle(element);
    return `${selector}=[${Math.round(rect.x)},${Math.round(rect.y)},${Math.round(rect.width)},${Math.round(rect.height)}]` +
      ` opacity=${style.opacity} color=${style.color} fw=${style.fontWeight} fs=${style.fontSize}`;
  }), selectors);
}

(async () => {
  for (let i = 0; i < 50; i++) {
    try { if ((await fetch('http://localhost:4390')).ok) break; } catch {}
    await new Promise(r => setTimeout(r, 100));
  }
  const browser = await chromium.launch({ headless: true });
  const options = { viewport: { width: 1920, height: 1040 }, deviceScaleFactor: 1 };
  const r2 = await browser.newPage(options), r3 = await browser.newPage(options);
  await r2.goto(pathToFileURL(path.resolve(root, '../prototype/duct_modeling_r2.html')).href);
  await r2.locator('#new-scene').waitFor();
  const nb = await r2.locator('#new-scene').boundingBox();
  await r2.mouse.click(nb.x + nb.width / 2, nb.y + nb.height / 2);
  await r3.goto('http://localhost:4390');
  await r3.locator('#viewport').waitFor();
  await r3.waitForTimeout(300);

  const modebar = ['#space-btn', '#space-btn .icon', '#space-btn .chevron', '#pivot-btn', '.snap-control', '#snap-size', '#snap-btn'];
  const toolbar = ['#undo-btn', '#redo-btn', '#new-scene .icon', '#new-scene', '.document-title', '#dirty-dot'];
  const dock = ['.dock-grip', '.tray-tab[data-tray="assets"]', '.tray-tab[data-tray="log"]', '.tray-tab[data-tray="console"]',
    '#tray-toggle', '.asset-action', '#asset-import', '.asset-sources'];
  const right = ['.hierarchy-pane .dock-tab', '.context-inspector'];
  const tools = ['[data-tool="block"]', '[data-tool="cylinder"]', '[data-tool="hollow"]', '[data-tool="opening"]'];
  for (const [name, group] of [['modebar', modebar], ['toolbar', toolbar], ['dock', dock], ['right', right], ['tools', tools]]) {
    console.log(`\n==== ${name}`);
    console.log('R2', (await rects(r2, group)).join('\n   '));
    console.log('R3', (await rects(r3, group)).join('\n   '));
  }

  const grip = async page => page.evaluate(() => {
    const element = document.querySelector('.dock-grip');
    return JSON.stringify({ text: element.textContent, html: element.outerHTML.slice(0, 120),
      before: getComputedStyle(element, '::before').content });
  });
  console.log('\ndock-grip R2:', await grip(r2));
  console.log('dock-grip R3:', await grip(r3));

  const rightHead = async page => page.evaluate(() => {
    const pane = document.querySelector('.hierarchy-pane');
    const context = document.querySelector('.context-inspector');
    return JSON.stringify({ hierarchyHead: pane.querySelector('.hierarchy-subtabs')?.outerHTML.slice(0, 260),
      inspectorHead: context?.outerHTML.slice(0, 200) });
  });
  console.log('\nR2 right heads:', await rightHead(r2));
  console.log('R3 right heads:', await rightHead(r3));

  await browser.close();
  server.kill();
})().catch(e => { console.error(e); server.kill(); process.exitCode = 1; });
