async page => {
  const checks=[],errors=[];
  page.on('pageerror',e=>errors.push(e.message));
  const check=(name,condition)=>{if(!condition)throw Error(name);checks.push(name);};
  const state=()=>page.evaluate(()=>modelingProbe.state());
  const history=()=>page.evaluate(()=>modelingProbe.history());
  const selectionKey=s=>JSON.stringify(Object.entries(s.components).sort(([a],[b])=>a.localeCompare(b)).map(([id,indices])=>[id,[...indices].sort((a,b)=>a-b)]));
  await page.goto('http://127.0.0.1:4387');
  await page.waitForFunction(()=>window.modelingProbe);
  await page.setViewportSize({width:1440,height:1000});
  await page.locator('#selection-menu-toggle').click();await page.locator('#select-all').click();await page.locator('#delete').click();
  await page.locator('[data-tab=create]').click();await page.locator('[data-primitive=box]').click();
  const canvas=page.locator('#scene-canvas'), rect=await canvas.boundingBox();
  await page.mouse.click(rect.x+rect.width/2,rect.y+rect.height*.55);await page.keyboard.press('Escape');
  const position=async(x,y,z)=>{for(const [axis,value] of [['X',x],['Y',y],['Z',z]]){const field=page.getByLabel('Position '+axis,{exact:true});await field.fill(String(value));await field.press('Enter');}};
  await position(-2,0,1);
  const first=(await state()).active;
  await page.locator('#duplicate').click();
  const second=(await state()).objects.find(o=>o.id!==first).id;
  check('Duplicate retains original object selection', (await state()).active===first);
  await page.locator(`[data-object="${second}"]`).click();
  await position(2,0,5);
  await page.locator('#frame-all').click();
  await page.locator('#viewport').focus();await page.keyboard.press('a');
  await page.locator('[data-mode=modeling]').click();await page.locator('[data-domain=face]').click();
  const clickVertices=async(id,indices,{shift=false,alt=false}={})=>{
    const points=await page.evaluate(id=>modelingProbe.projectedVertices(id),id);
    const p=indices.reduce((p,i)=>({x:p.x+points[i].x/indices.length,y:p.y+points[i].y/indices.length}),{x:0,y:0});
    if(shift)await page.keyboard.down('Shift');if(alt)await page.keyboard.down('Alt');
    await page.mouse.click(rect.x+p.x,rect.y+p.y);
    if(alt)await page.keyboard.up('Alt');if(shift)await page.keyboard.up('Shift');
  };
  await clickVertices(first,[4,5,6,7]);await clickVertices(second,[4,5,6,7],{shift:true});
  let s=await state();check('Select faces on two independent boxes',s.components[first]?.length===1&&s.components[second]?.length===1&&s.objects.length===2);
  await page.keyboard.press('Delete');s=await state();check('Delete opens both boxes without joining',s.objects.length===2&&s.objects.every(o=>o.faces.length===5));
  await page.locator('[data-mode=object]').click();
  await page.locator(`[data-object="${second}"]`).click();
  await page.getByLabel('Rotation X',{exact:true}).fill('180');await page.getByLabel('Rotation X',{exact:true}).press('Enter');
  await page.locator('#viewport').focus();await page.keyboard.press('a');
  await page.locator('[data-mode=modeling]').click();
  await page.keyboard.press('Alt+z');
  await page.locator('[data-domain=edge]').click();
  await clickVertices(first,[4,5],{alt:true});
  s=await state();check('Pick first open boundary',s.components[first]?.length===4);
  await page.locator('[data-tool=rotate]').click();
  await page.locator('#offset-z').fill('15');await page.locator('#apply-offset').click();
  await page.keyboard.press('q');
  const rotated=await state();check('Rotate only first opening',JSON.stringify(rotated.objects.find(o=>o.id===second))===JSON.stringify(s.objects.find(o=>o.id===second)));
  await clickVertices(second,[4,5],{alt:true,shift:true});
  s=await state();check('Add second boundary without losing first',s.components[first]?.length===4&&s.components[second]?.length===4);
  const before=s,count=(await history()).past.length;
  await clickVertices(second,[4,5],{shift:true});
  check('Shift can remove a source edge before committing',
    (await history()).past.length===count && (await state()).objects.length===2 &&
    (await state()).components[second]?.length===3);
  await clickVertices(second,[4,5],{shift:true});
  check('Correcting source selection restores both loops before Bridge',
    selectionKey(await state())===selectionKey(before));
  await page.locator('[data-tool=bridge]').click();
  check('Cross-object Bridge commits with one history step',
    !(await history()).preview&&(await history()).past.length===count+1&&
    (await state()).objects.length===1);
  await page.locator('#operation-properties [data-param=cuts]').fill('2');
  await page.locator('#operation-properties [data-param=cuts]').press('Enter');
  check('Cuts revision stays in one Bridge history step',(await history()).past.length===count+1);
  await page.locator('#operation-properties [data-param=cuts]').fill('3');await page.locator('#operation-properties [data-param=cuts]').press('Enter');
  check('Revision retains one history step',(await history()).past.length===count+1);
  await page.locator('#viewport').focus();await page.keyboard.press('Control+z');
  check('Undo restores objects and both boundary selections',JSON.stringify((await state()).objects)===JSON.stringify(before.objects)&&selectionKey(await state())===selectionKey(before));
  await page.keyboard.press('Control+Shift+z');check('Redo restores connected result',(await state()).objects.length===1);
  check('Removed Target Weld is absent',await page.locator('[data-tool=targetWeld]').count()===0);
  await page.keyboard.press('Escape');
  await page.keyboard.press('Control+z');
  await page.locator('[data-domain=vertex]').click();await page.keyboard.press('Alt+a');
  await clickVertices(first,[4]);
  await clickVertices(second,[4],{shift:true});
  const beforeWeld=await state(),weldHistory=(await history()).past.length;
  check('Cross-object vertices are both selected',
    beforeWeld.components[first]?.length===1&&beforeWeld.components[second]?.length===1);
  await page.keyboard.press('m');
  await page.getByRole('menuitem',{name:'At active',exact:true}).click();
  check('Ordered Merge reaches a different object',
    (await state()).objects.length===1 && (await state()).objects[0].vertices.length===15);
  check('Cross-object Merge and object merge share one undo entry',
    (await history()).past.length===weldHistory+1);
  await page.keyboard.press('Control+z');
  check('Undo cross-object Merge restores both original meshes',JSON.stringify((await state()).objects)===JSON.stringify(beforeWeld.objects));
  await page.keyboard.press('q');await page.keyboard.press('Alt+a');
  const allPoints=[...(await page.evaluate(id=>modelingProbe.projectedVertices(id),first)),...(await page.evaluate(id=>modelingProbe.projectedVertices(id),second))];
  const left=Math.min(...allPoints.map(p=>p.x))-12,top=Math.min(...allPoints.map(p=>p.y))-12;
  const right=Math.max(...allPoints.map(p=>p.x))+12,bottom=Math.max(...allPoints.map(p=>p.y))+12;
  await page.mouse.move(rect.x+left,rect.y+top);await page.mouse.down();
  await page.mouse.move(rect.x+right,rect.y+bottom,{steps:10});await page.mouse.up();
  check('Box selection includes vertices of both objects',Object.values((await state()).components).reduce((n,a)=>n+a.length,0)===16);
  const beforeBox=await state();
  await page.mouse.move(rect.x+left,rect.y+top);await page.mouse.down();await page.mouse.move(rect.x+left+30,rect.y+top+30,{steps:3});
  await page.keyboard.press('Escape');await page.mouse.up();
  check('Cancel box selection retains prior components',selectionKey(await state())===selectionKey(beforeBox));
  await clickVertices(first,[4]);
  const beforeCut=await state();await page.locator('.tool-rail [data-tool=loopCut]').click();
  const edge=await page.evaluate(id=>{const p=modelingProbe.projectedVertices(id);return {x:(p[3].x+p[4].x)/2,y:(p[3].y+p[4].y)/2};},second);
  await page.mouse.move(rect.x+edge.x,rect.y+edge.y);
  check('Loop cut previews on a different object', (await page.evaluate(()=>modelingProbe.loopCut())).hover?.objectId===second);
  await page.mouse.click(rect.x+edge.x,rect.y+edge.y);
  check('Loop cut edits its hit object without changing the other', (await state()).objects.find(o=>o.id===second).faces.length>5&&JSON.stringify((await state()).objects.find(o=>o.id===first))===JSON.stringify(beforeCut.objects.find(o=>o.id===first)));
  await page.keyboard.press('Escape');await page.keyboard.press('Control+z');
  check('Undo loop cut restores the previous object and component selection',(await state()).active===beforeCut.active&&selectionKey(await state())===selectionKey(beforeCut));
  check('No unhandled browser errors',errors.length===0);
  await page.screenshot({path:'output/playwright/modeling-workspace/multi-object-bridge.png'});
  return {passed:checks.length,checks,errors};
}
