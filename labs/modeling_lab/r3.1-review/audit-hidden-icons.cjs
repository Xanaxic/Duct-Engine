const path = require('node:path');
const { pathToFileURL } = require('node:url');
const { chromium } = require(path.resolve(__dirname, '../r3/node_modules/playwright'));

(async () => {
  const browser = await chromium.launch({ headless: true });
  const r2 = await browser.newPage({ viewport: { width: 1920, height: 1040 } });
  await r2.goto(pathToFileURL(path.resolve(__dirname, '../prototype/duct_modeling_r2.html')).href);
  await r2.locator('#new-scene').waitFor();
  const b = await r2.locator('#new-scene').boundingBox();
  await r2.mouse.click(b.x + b.width / 2, b.y + b.height / 2);
  const info = await r2.evaluate(() => {
    return [...document.querySelectorAll('use[href="#i-bevel"], use[href="#i-check"], use[href="#i-delete"]')].map(use => {
      const chain = [];
      let el = use.closest('svg.icon');
      while (el && el !== document.body) {
        const style = getComputedStyle(el);
        chain.push(`${el.tagName.toLowerCase()}${el.id ? '#' + el.id : ''}${el.className && typeof el.className === 'string' ? '.' + el.className.trim().replace(/\s+/g, '.') : ''}[display=${style.display},vis=${style.visibility},h=${Math.round(el.getBoundingClientRect().height)}]`);
        el = el.parentElement;
      }
      return `${use.getAttribute('href')}\n    ${chain.join('\n    -> ')}`;
    });
  });
  console.log(info.join('\n'));
  await browser.close();
})().catch(e => { console.error(e); process.exitCode = 1; });
