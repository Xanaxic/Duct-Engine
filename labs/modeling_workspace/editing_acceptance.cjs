async page => {
 page.setDefaultTimeout(10000);
 const errors=[], checks=[];
 page.on('pageerror',e=>errors.push(e.message));
 const check=(name,ok)=>{if(!ok)throw Error(name);checks.push(name)};
 const state=()=>page.evaluate(()=>modelingProbe.state());
 const history=()=>page.evaluate(()=>modelingProbe.history());
 const mesh=async()=>JSON.stringify((await state()).objects);
 const tool=()=>page.evaluate(()=>modelingProbe.tool());
 await page.goto('http://127.0.0.1:4387'); await page.waitForFunction(()=>window.modelingProbe);
 await page.locator('.tool-rail [data-tool=move]').click();
 await page.keyboard.press('Shift+E');
 check('Shift E in Object never falls through to Rotate',await tool()==='move');
 await page.locator('[data-mode=modeling]').click();
 await page.keyboard.press('3'); await page.keyboard.press('a');
 const source=await mesh(), count=(await history()).past.length;
 await page.locator('#modeling-tools [data-tool=extrude]').click();
 check('Extrusion tool waits without a current-operation form',
   await page.locator('#operation-overlay').count()===0 &&
   await mesh()===source && !(await history()).preview &&
   (await history()).past.length===count);
 await page.keyboard.press('Shift+E');
 check('Closed-shell extrusion starts at zero with no premature commit',
   (await history()).preview && await mesh()===source &&
   (await history()).past.length===count);
 await page.keyboard.press('e');
 check('Unconsumed modal E cannot switch to Rotate',await tool()==='extrude');
 await page.keyboard.type('0.2');
 check('Explicit input extrudes individual faces',await mesh()!==source);
 await page.keyboard.press('Enter');
 check('Extrusion commits Individual once and exposes it in Last operation',
   (await history()).past.length===count+1 &&
   await page.locator('#operation-properties [data-param=style]').inputValue()==='individual');
 const individualState=await state(), individualHistory=await history();
 await page.locator('#operation-properties [data-param=style]').selectOption('region');
 check('Changing Last to invalid Region keeps geometry, selection and history',
   JSON.stringify(await state())===JSON.stringify(individualState) &&
   JSON.stringify((await history()).past)===JSON.stringify(individualHistory.past));
 await page.locator('#operation-properties [data-param=style]').selectOption('individual');
 check('Returning Last to Individual keeps one edit',(await history()).past.length===count+1);
 await page.keyboard.press('Control+z'); check('Undo restores exact source',await mesh()===source);
 await page.keyboard.press('Control+r'); check('Ctrl R starts Loop Cut instead of falling through',await tool()==='loopCut');
 await page.keyboard.press('Escape');
 await page.locator('#scene-search').fill(''); await page.locator('#scene-search').press('Shift+E');
 check('Search owns its keyboard',await tool()==='select' && await mesh()===source);
 await page.locator('#scene-search').fill('');
 await page.locator('[data-domain=face]').click(); await page.keyboard.press('a');
 await page.keyboard.press('Delete');
 let s=await state(), active=s.objects.find(o=>o.id===s.active);
 check('Delete in Modeling empties mesh and retains scene object',active.vertices.length===0 && active.faces.length===0 && s.objects.length===9 && s.mode==='modeling');
 check('Empty mesh inspector remains finite',await page.getByLabel('Dimension X',{exact:true}).inputValue()==='0' );
 await page.keyboard.press('Delete'); check('Empty selection produces no extra history',(await history()).past.length===count+1);
 await page.keyboard.press('Control+z'); check('Undo empty mesh restores geometry and face selection',await mesh()===source && (await state()).elements.length===6);
 await page.keyboard.press('Control+Shift+z'); check('Redo returns to empty mesh',(await state()).objects.find(o=>o.id===(s.active)).faces.length===0);
 await page.keyboard.press('Control+z');
 for(const domain of ['vertex','edge','face']) {
   await page.locator(`[data-domain=${domain}]`).click(); await page.keyboard.press('a');
   await page.keyboard.press('Delete');
   check(`${domain} delete uses element command`,(await state()).objects.find(o=>o.id===s.active).faces.length===0);
   await page.keyboard.press('Control+z');
 }
 await page.keyboard.press('Alt+a');
 const projected=await page.evaluate(()=>modelingProbe.projectedVertices());
 const rect=await page.locator('#scene-canvas').boundingBox();
 const center={x:rect.x+projected.slice(4).reduce((sum,p)=>sum+p.x,0)/4,y:rect.y+projected.slice(4).reduce((sum,p)=>sum+p.y,0)/4};
 await page.mouse.click(center.x,center.y);
 check('Partial face selection is real',(await state()).elements.length===1);
 await page.keyboard.press('Delete');
 check('Partial delete opens selected face only',(await state()).objects.find(o=>o.id===s.active).faces.length===5);
 await page.keyboard.press('Control+z');
 await page.mouse.click(center.x,center.y,{button:'right'});
 await page.getByRole('menuitem',{name:/^Delete faces/}).click();
 check('Context deletion uses the same geometry command',(await state()).objects.find(o=>o.id===s.active).faces.length===5);
 await page.keyboard.press('Control+z'); await page.keyboard.press('a');
 await page.locator('#modeling-tools [data-tool=extrude]').click();
 check('Closed-shell drag uses the same Extrude tool',await tool()==='extrude');
 await page.screenshot({path:'output/playwright/modeling-workspace/individual-prepared.png'});
 const beforeDrag=await mesh(), beforeDragHistory=(await history()).past.length;
 const gizmo=await page.evaluate(()=>modelingProbe.gizmo());
 const canvasRect=await page.locator('#scene-canvas').boundingBox();
 const axis=gizmo.axes.find(axis=>axis.visible);
 const handle={x:canvasRect.x+axis.origin.x+(axis.end.x-axis.origin.x)*.8,y:canvasRect.y+axis.origin.y+(axis.end.y-axis.origin.y)*.8};
 await page.mouse.move(handle.x,handle.y); await page.mouse.down();
 check('Pressing Individual handle starts at zero without deformation',await mesh()===beforeDrag);
 await page.mouse.move(handle.x+axis.screen.x*.2,handle.y+axis.screen.y*.2,{steps:8});
 check('Dragging Individual handle creates the actual extrusion',await mesh()!==beforeDrag && (await history()).preview);
 await page.mouse.up();
 check('Handle release commits once',(await history()).past.length===beforeDragHistory+1 && !(await history()).preview);
 await page.keyboard.press('Control+z');
 check('Dragged Individual extrusion undoes exactly',await mesh()===beforeDrag);
 check('No page exceptions',errors.length===0);
 return {passed:checks.length,checks,errors};
}
