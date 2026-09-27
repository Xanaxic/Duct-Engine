// node tests/crop.cjs name x y w h [query] [aoOff]
const { chromium } = require('playwright');
(async () => {
  const [name, x, y, w, h, q = '', ao = ''] = process.argv.slice(2);
  const b = await chromium.launch({ args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'] });
  const p = await b.newPage({ viewport: { width: 1600, height: 900 }, deviceScaleFactor: 2 });
  await p.goto(`http://127.0.0.1:4391/${q}`);
  await p.waitForTimeout(1500);
  if (ao) await p.evaluate(() => { window.__studio.r.gtao.enabled = false; window.__studio.r.render = function () { this.grid.material.uniforms.uCam.value.copy(this.camera.position); this.camera.updateMatrixWorld(); this.grid.material.uniforms.uViewProj.value.multiplyMatrices(this.camera.projectionMatrix, this.camera.matrixWorldInverse); this.gtao.enabled = false; this.composer.render(); this.gl.autoClear = false; this.gl.clearDepth(); this.gl.render(this.overlayScene, this.camera); this.gl.autoClear = true; }; });
  await p.waitForTimeout(300);
  await p.screenshot({ path: `test-output/${name}.png`, clip: { x: +x, y: +y, width: +w, height: +h } });
  await b.close();
})();
