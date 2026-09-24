async page => {
 const checks=[],errors=[];const check=(n,v)=>{if(!v)throw Error(n);checks.push(n)};
 page.on('pageerror',e=>errors.push(e.message));
 const state=()=>page.evaluate(()=>modelingProbe.state());
 const row=n=>page.locator('.object-row').filter({has:page.getByText(n,{exact:true})});
 await page.goto('http://127.0.0.1:4387');await page.waitForFunction(()=>window.modelingProbe);
 await row('Step 01').click();await page.locator('#object-color').fill('#d47145');await page.locator('#object-color').dispatchEvent('change');
 await row('Step 02').click({modifiers:['Shift']});await page.keyboard.press('Control+j');
 let s=await state(),o=s.objects.find(o=>o.id===s.active);
 const joinedCount=s.objects.length;
 check('Join retains two surface materials',o.materials.length===2 && new Set(o.faceMaterials).size===2);
 await page.locator('#focus').click();await page.screenshot({path:'output/playwright/modeling-workspace/material-join.png'});
 await page.locator('#viewport').focus();await page.keyboard.press('p');await page.locator('#separate-material').click();
 s=await state();check('Material split keeps the source selected',s.selection.length===1 && s.selection[0]===o.id && s.objects.length===joinedCount+1 && s.objects.find(o=>o.id===s.selection[0])?.materials.length===1);
 await page.keyboard.press('Control+z');check('Undo restores joined material assignment',JSON.stringify((await state()).objects.find(a=>a.id===o.id))===JSON.stringify(o));
 for(const domain of ['vertex','edge']){
  await page.goto('http://127.0.0.1:4387');await page.waitForFunction(()=>window.modelingProbe);
  await page.locator('[data-mode=modeling]').click();await page.locator(`[data-domain=${domain}]`).click();await page.locator('#focus').click();
  const ps=await page.evaluate(()=>modelingProbe.projectedVertices());const r=await page.locator('#scene-canvas').boundingBox();
  let selected=false;
  const candidates=domain==='vertex'?ps:await page.evaluate(async()=>{const {edgesOf}=await import('./document.js');const s=modelingProbe.state(),o=s.objects.find(o=>o.id===s.active),ps=modelingProbe.projectedVertices();return edgesOf(o).map(([a,b])=>({x:(ps[a].x+ps[b].x)/2,y:(ps[a].y+ps[b].y)/2}));});
  for(const p of candidates){await page.mouse.click(r.x+p.x,r.y+p.y);if((await state()).elements.length===1){selected=true;break;}}
  check(`${domain} selected through viewport`,selected);const before=await state();
  await page.keyboard.press('p');await page.locator('#separate-selection').click();s=await state();const part=s.objects.find(o=>!before.objects.some(a=>a.id===o.id));
  check(`${domain} split retains independent geometry`,!!part && part.vertices.length===(domain==='vertex'?1:2) && part.faces.length===0 && (domain==='vertex'||part.looseEdges.length===1));
  await page.locator('[data-mode=object]').click();await row(part.name).click();await page.locator('#viewport').focus();await page.keyboard.press('g');await page.keyboard.press('z');await page.keyboard.type('2');await page.keyboard.press('Enter');
  s=await state();check(`${domain} result can move`,Math.abs(s.objects.find(o=>o.id===part.id).position[2]-part.position[2]-2)<1e-8);
  const point=await page.evaluate(()=>{const p=modelingProbe.projectedVertices();return p.reduce((a,v)=>({x:a.x+v.x/p.length,y:a.y+v.y/p.length}),{x:0,y:0});});
  await row('Foundation').click();await page.mouse.click(r.x+point.x,r.y+point.y);
  check(`${domain} result can be picked after deselection`,(await state()).active===part.id);
  await page.screenshot({path:`output/playwright/modeling-workspace/separate-${domain}.png`});
  await page.keyboard.press('Delete');check(`${domain} result can be deleted`,!(await state()).objects.some(o=>o.id===part.id));await page.keyboard.press('Control+z');check(`${domain} deletion undo restores identity`,(await state()).objects.some(o=>o.id===part.id));
 }
 check('No runtime errors',!errors.length);return {passed:checks.length,checks,errors};
}
