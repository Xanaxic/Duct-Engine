// Run through playwright-cli run-code --filename. All edits use real browser inputs.
async (page) => {
  const failures = [];
  const checks = [];
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  const state = () => page.evaluate(() => window.modelingProbe.state());
  const history = () => page.evaluate(() => window.modelingProbe.history());
  const active = s => s.objects.find(o => o.id === s.active);
  const same = (a,b) => JSON.stringify(a) === JSON.stringify(b);
  const check = (name,passed,actual) => {
    checks.push({name,passed});
    if (!passed) { failures.push({name,actual}); throw new Error(name+'\nActual: '+JSON.stringify(actual)); }
    console.log('PASS: '+name);
  };
  const canvas = page.locator('#scene-canvas');
  const canvasPoint = async p => {
    const rect = await canvas.boundingBox();return {x:rect.x+p.x,y:rect.y+p.y};
  };
  const clickPoint = async p => {const q=await canvasPoint(p);await page.mouse.click(q.x,q.y);};
  const gizmoAxis = async axis => {
    const g=await page.evaluate(()=>window.modelingProbe.gizmo());
    const end=g.axes[axis].end;
    const p=await canvasPoint({x:g.origin.x+(end.x-g.origin.x)*.8,y:g.origin.y+(end.y-g.origin.y)*.8});
    return {point:p,screen:g.axes[axis].screen};
  };
  const drag = async(axis,amount,finish=true) => {
    const {point,screen}=await gizmoAxis(axis);
    await page.mouse.move(point.x,point.y);await page.mouse.down();
    await page.mouse.move(point.x+screen.x*amount,point.y+screen.y*amount,{steps:12});
    if(finish)await page.mouse.up();
  };
  const ensurePanelOpen = async () => {
    if (await page.getByLabel('Expand tool panel').isVisible())
      await page.getByLabel('Expand tool panel').click();
  };
  const openModeling = async () => {
    await page.goto('http://127.0.0.1:4387');
    await page.waitForFunction(()=>window.modelingProbe?.gizmo());
    await page.locator('[data-mode="modeling"]').click();
    const vertices=await page.evaluate(()=>window.modelingProbe.projectedVertices());
    await clickPoint({x:vertices.slice(4).reduce((sum,p)=>sum+p.x,0)/4,y:vertices.slice(4).reduce((sum,p)=>sum+p.y,0)/4});
  };
  await page.setViewportSize({width:1600,height:1000});
  await openModeling();
  const initial=await state();
  check('Entering Modeling allows a real source quad to be selected',initial.objects.length===9&&initial.elements[0]===1,initial);
  await drag(2,.5);
  let s=await state(),h=await history();
  const moved=active(s),original=active(initial);
  check('Face drag moves its four shared vertices and leaves the bottom fixed',moved.vertices.slice(0,4).every((v,i)=>same(v,original.vertices[i]))&&moved.vertices.slice(4).every((v,i)=>Math.abs(v[2]-original.vertices[i+4][2]-.5)<.03),moved.vertices);
  check('A drag commits exactly one undo step',h.past.length===1&&!h.preview,h);
  await page.keyboard.press('Control+z');
  check('Undo restores source polygon geometry',same((await state()).objects,initial.objects),(await state()).objects);
  await page.keyboard.press('Control+Shift+z');
  check('Redo restores the completed move',same((await state()).objects,s.objects),(await state()).objects);
  const beforeCancel=await state(),beforeCancelHistory=await history();
  await drag(2,.8,false);await page.keyboard.press('Escape');await page.mouse.up();
  check('Esc during an axis drag restores geometry and selection',same(await state(),beforeCancel),await state());
  check('Cancelled drag does not add history',same(await history(),beforeCancelHistory),await history());
  await drag(2,0);
  check('Clicking a handle without movement creates no undo record',same(await history(),beforeCancelHistory),await history());

  await page.locator('[data-domain="vertex"]').click();
  await page.locator('.tool-rail [data-tool="select"]').click();
  let vertices=await page.evaluate(()=>window.modelingProbe.projectedVertices());
  await clickPoint(vertices[5]);
  check('Vertex mode picks a real visible source vertex',same((await state()).elements,[5]),(await state()).elements);
  await page.keyboard.down('Shift');await clickPoint(vertices[4]);await page.keyboard.up('Shift');
  check('Shift-click adds another vertex',same([...(await state()).elements].sort(),[4,5]),(await state()).elements);
  await page.locator('.tool-rail [data-tool="move"]').click();
  const beforeVertices=await state();await drag(0,.35);
  check('Vertex move changes only the selected vertices',active(await state()).vertices.every((v,i)=>[4,5].includes(i)?Math.abs(v[0]-active(beforeVertices).vertices[i][0]-.35)<.03:same(v,active(beforeVertices).vertices[i])),active(await state()).vertices);

  await page.locator('[data-domain="edge"]').click();
  await page.locator('.tool-rail [data-tool="select"]').click();
  vertices=await page.evaluate(()=>window.modelingProbe.projectedVertices());
  await clickPoint({x:(vertices[4].x+vertices[5].x)/2,y:(vertices[4].y+vertices[5].y)/2});
  check('Edge mode picks a polygon edge',same((await state()).elements,[4]),(await state()).elements);
  await page.locator('.tool-rail [data-tool="move"]').click();
  const beforeEdge=await state();await drag(2,.2);
  check('Edge move changes exactly its two endpoints',active(await state()).vertices.every((v,i)=>[4,5].includes(i)?Math.abs(v[2]-active(beforeEdge).vertices[i][2]-.2)<.03:same(v,active(beforeEdge).vertices[i])),active(await state()).vertices);

  await page.locator('[data-domain="face"]').click();
  await page.locator('.tool-rail [data-tool="select"]').click();
  vertices=await page.evaluate(()=>window.modelingProbe.projectedVertices());
  await clickPoint({x:vertices.slice(4).reduce((sum,p)=>sum+p.x,0)/4,y:vertices.slice(4).reduce((sum,p)=>sum+p.y,0)/4});
  check('Face picking selects the source quad, not a display triangle',same((await state()).elements,[1]),(await state()).elements);

  await page.locator('[data-mode="object"]').click();
  await page.locator('.tool-rail [data-tool="move"]').click();
  const beforeObject=await state();await drag(0,.6);
  s=await state();
  check('Object move changes placement without rewriting mesh vertices',same(active(s).vertices,active(beforeObject).vertices)&&Math.abs(active(s).position[0]-active(beforeObject).position[0]-.6)<.03,active(s));

  const inputBefore=await state(),inputHistory=await history();
  await page.getByLabel('Position X',{exact:true}).fill('4.25');
  check('Numeric inspector input gives a live preview',active(await state()).position[0]===4.25,active(await state()).position);
  await page.getByLabel('Position X',{exact:true}).press('Escape');
  check('Esc in numeric input restores its value and leaves history unchanged',same(await state(),inputBefore)&&same(await history(),inputHistory),{state:await state(),history:await history()});
  await page.getByLabel('Position X',{exact:true}).fill('2.5');
  await page.getByLabel('Position X',{exact:true}).press('Enter');
  check('Enter commits one numeric edit',active(await state()).position[0]===2.5&&(await history()).past.length===inputHistory.past.length+1,await history());
  const name=page.getByLabel('Object name',{exact:true});
  const objectCount=(await state()).objects.length;
  await name.fill('Test');await name.press('Control+a');await name.press('Delete');
  check('Delete inside text input never deletes scene objects',(await state()).objects.length===objectCount,(await state()).objects.length);
  await name.press('Escape');
  check('Cancelling rename restores the original name',active(await state()).name==='Loading platform',active(await state()).name);
  const invalidBefore=await state();
  await page.locator('[data-mode="modeling"]').click();
  await page.getByLabel('Dimension X',{exact:true}).fill('-2');await page.getByLabel('Dimension X',{exact:true}).press('Enter');
  check('Invalid dimensions preserve valid geometry',same((await state()).objects,invalidBefore.objects),(await state()).objects);
  await page.locator('[data-mode="object"]').click();

  await page.locator('[data-tab="create"]').click();
  await page.getByLabel('Box width',{exact:true}).fill('1.5');await page.getByLabel('Box width',{exact:true}).press('Enter');
  await page.getByLabel('Box depth',{exact:true}).fill('1');await page.getByLabel('Box depth',{exact:true}).press('Enter');
  await page.getByLabel('Box height',{exact:true}).fill('1.25');await page.getByLabel('Box height',{exact:true}).press('Enter');
  await page.locator('[data-primitive="box"]').click();
  const beforeCreate=await state();const createHistory=await history();
  const rect=await canvas.boundingBox();
  await page.mouse.move(rect.x+rect.width*.65,rect.y+rect.height*.77);
  check('Choosing Create and moving its ghost does not alter the scene',same((await state()).objects,beforeCreate.objects)&&(await history()).past.length===createHistory.past.length,await history());
  await page.mouse.click(rect.x+rect.width*.65,rect.y+rect.height*.77);
  s=await state();
  check('Ground click creates a box with the chosen dimensions',s.objects.length===beforeCreate.objects.length+1&&Math.abs(active(s).vertices[6][0]-active(s).vertices[0][0]-1.5)<.001&&Math.abs(active(s).vertices[6][2]-active(s).vertices[0][2]-1.25)<.001,active(s));
  check('Creation is one undoable action',(await history()).past.length===createHistory.past.length+1,await history());
  await page.keyboard.press('Escape');
  check('Esc leaves placement mode',await page.evaluate(()=>window.modelingProbe.tool())==='select',await page.evaluate(()=>window.modelingProbe.tool()));
  await page.keyboard.press('Control+z');
  check('Undo creation removes only the new object and restores selection',same(await state(),beforeCreate),await state());
  await page.keyboard.press('Control+Shift+z');
  check('Redo creation restores the same object identity',(await state()).active===s.active,(await state()).active);

  await page.getByLabel('Collapse tool panel').click();
  check('Collapsed toolbox retains its reopen button',await page.getByLabel('Expand tool panel').isVisible(),await page.locator('#workspace').getAttribute('class'));
  await page.getByLabel('Expand tool panel').click();
  check('Toolbox reopens in its previous tab',await page.locator('#tab-edit').isVisible(),await page.locator('#tab-edit').isVisible());

  const beforeNav=await state(),beforeCamera=await page.evaluate(()=>window.modelingProbe.camera());
  await page.mouse.move(rect.x+rect.width*.7,rect.y+rect.height*.4);await page.mouse.down({button:'middle'});
  await page.mouse.move(rect.x+rect.width*.7+65,rect.y+rect.height*.4+20,{steps:12});await page.mouse.up({button:'middle'});
  await page.waitForTimeout(350);
  check('Scene pan changes camera while preserving geometry and selection',same(await state(),beforeNav)&&!same(await page.evaluate(()=>window.modelingProbe.camera()),beforeCamera),{state:await state(),camera:await page.evaluate(()=>window.modelingProbe.camera())});

  await page.locator('[data-tab="edit"]').click();
  await page.locator('#duplicate').click();
  check('Duplicate is a one-shot object command',(await state()).objects.length===beforeNav.objects.length+1,(await state()).objects.length);
  await page.locator('#delete').click();
  check('Delete runs once without becoming an active tool',(await state()).objects.length===beforeNav.objects.length&&await page.evaluate(()=>window.modelingProbe.tool())==='select',await state());
  await page.locator('#undo').click();
  check('Deleted object and selection can be restored',(await state()).selection.length===1&&(await state()).objects.length===beforeNav.objects.length+1,await state());
  await page.locator('#scene-search').fill('nonsense');
  check('Hierarchy search has a clear empty state',await page.locator('#hierarchy').innerText()==='No matching objects.',await page.locator('#hierarchy').innerText());
  await page.locator('#scene-search').fill('');

  // Preview interruption, snapping, empty selection and multi-object state boundaries.
  await openModeling();
  await ensurePanelOpen();
  await page.locator('#viewport').focus();
  const beforeFree=await state(),freeHistory=await history();
  const moveOrigin=await canvasPoint((await page.evaluate(()=>window.modelingProbe.gizmo())).origin);
  await page.mouse.move(moveOrigin.x+120,moveOrigin.y+40);
  await page.keyboard.press('g');await page.mouse.move(moveOrigin.x+170,moveOrigin.y+60,{steps:5});
  check('G starts a real geometry preview',!same((await state()).objects,beforeFree.objects)&&(await history()).preview,await history());
  await page.keyboard.press('q');
  check('Changing tool cancels an unfinished move',same(await state(),beforeFree)&&same(await history(),freeHistory)&&await page.evaluate(()=>window.modelingProbe.tool())==='select',await history());
  await page.keyboard.press('w');
  const clickHandle=await gizmoAxis(2);
  await page.mouse.move(clickHandle.point.x,clickHandle.point.y);await page.mouse.down();await page.keyboard.press('Escape');await page.mouse.up();
  check('Esc before dragging does not turn the release into a selection click',same(await state(),beforeFree)&&same(await history(),freeHistory),await state());
  await page.locator('#snap').click();
  await drag(2,.38);
  check('Grid snapping quantizes the complete gesture to quarter meters',Math.abs(active(await state()).vertices[4][2]-active(beforeFree).vertices[4][2]-.5)<.0001,active(await state()).vertices[4]);
  await page.locator("#selection-menu-toggle").click(); await page.locator('#select-none').click();
  const emptySelection=await state(),emptyHistory=await history();
  await page.locator('.tool-rail [data-tool="move"]').click();
  check('Activating Move without selection does not change geometry',same(await state(),emptySelection)&&same(await history(),emptyHistory)&&await page.locator('#apply-offset').isDisabled(),await history());
  await page.locator('[data-tab="create"]').click();await page.locator('[data-primitive="box"]').click();
  await page.locator('[data-tab="edit"]').click();
  check('Leaving Create ends placement mode',await page.evaluate(()=>window.modelingProbe.tool())==='select',await page.evaluate(()=>window.modelingProbe.tool()));
  await page.locator('[data-mode="object"]').click();
  const rows=page.locator('#hierarchy .object-row');
  await rows.nth(0).click();await rows.nth(1).click({modifiers:['Shift']});
  const multiBefore=await state();
  await page.locator('.tool-rail [data-tool="move"]').click();
  await page.getByLabel('Move offset Z',{exact:true}).fill('0.5');await page.locator('#apply-offset').click();
  const multiAfter=await state();
  check('Numeric offset moves every selected object exactly once',multiBefore.selection.length===2&&multiAfter.objects.every((o,i)=>Math.abs(o.position[2]-multiBefore.objects[i].position[2]-(multiBefore.selection.includes(o.id)?.5:0))<.0001),multiAfter.objects.map(o=>o.position));
  const noOpHistory=await history();await page.locator('#apply-offset').click();
  check('Applying a zero offset does not create history',same(await history(),noOpHistory),await history());

  await openModeling();
  await ensurePanelOpen();
  await page.locator('[data-tab="surface"]').click();
  const beforeMaterial = await state(), materialHistory = await history();
  const selectedFaces = beforeMaterial.components[beforeMaterial.active] || [];
  const faceColor = (object, index) => object.materials?.[object.faceMaterials?.[index] || 0]?.color || object.color;
  await page.getByRole('button',{name:'Clay',exact:true}).click();
  const colored = active(await state()), materialSource = active(beforeMaterial);
  check('Surface palette assigns selected faces without recoloring unrelated faces',
    selectedFaces.length > 0 && selectedFaces.every(i => faceColor(colored,i)==='#aa7354') &&
    materialSource.faces.every((_,i) => selectedFaces.includes(i) || faceColor(colored,i)===faceColor(materialSource,i)) &&
    (await history()).past.length===materialHistory.past.length+1, colored.faceMaterials);
  await page.locator('#undo').click();
  check('Surface material is undoable',same((await state()).objects,beforeMaterial.objects),active(await state()).faceMaterials);
  await page.getByLabel('Hide Loading platform',{exact:true}).click();
  check('Hidden geometry has no active viewport manipulator',!active(await state()).visible&&await page.evaluate(()=>window.modelingProbe.gizmo())===null,active(await state()).visible);
  await page.getByLabel('Show Loading platform',{exact:true}).click();
  await page.locator('#projection').click();
  await page.waitForTimeout(100);
  const orthoGizmo = await page.evaluate(()=>window.modelingProbe.gizmo());
  const orthoHandle = await gizmoAxis(2);
  await page.mouse.move(orthoHandle.point.x, orthoHandle.point.y);
  const hoveredOrthoGizmo = await page.evaluate(()=>window.modelingProbe.gizmo());
  check('Projection switch keeps the first gizmo hit position stable',
    Math.hypot(hoveredOrthoGizmo.origin.x-orthoGizmo.origin.x,
      hoveredOrthoGizmo.origin.y-orthoGizmo.origin.y)<.01,
    {before:orthoGizmo.origin,after:hoveredOrthoGizmo.origin});
  const beforeOrtho=await state();await drag(2,.3);
  check('Orthographic mode preserves working axis manipulation',Math.abs(active(await state()).vertices[4][2]-active(beforeOrtho).vertices[4][2]-.3)<.03,active(await state()).vertices[4]);
  await page.locator('#projection').click();
  await page.getByLabel('Dimension X',{exact:true}).fill('5');await page.getByLabel('Dimension X',{exact:true}).press('Enter');
  const resized=active(await state());
  check('Positive dimension input resizes real geometry',Math.abs(Math.max(...resized.vertices.map(v=>v[0]))-Math.min(...resized.vertices.map(v=>v[0]))-5)<.0001,resized.vertices);
  const exported=page.waitForEvent('download');await page.getByLabel('Export scene as OBJ').click();
  const download=await exported;await download.saveAs('output/playwright/modeling-workspace/workshop.obj');
  check('Export produces an OBJ download',download.suggestedFilename()==='workshop.obj',download.suggestedFilename());
  await page.getByLabel('Keyboard and navigation').click();
  check('Navigation and keyboard help is accessible',await page.locator('#help-dialog').isVisible(),await page.locator('#help-dialog').isVisible());
  await page.getByRole('button',{name:'Back to the workspace',exact:true}).click();

  // Object is the scene workspace; modeling UI and display effects cannot leak into it.
  await page.goto('http://127.0.0.1:4387');await page.waitForFunction(()=>window.modelingProbe?.gizmo());
  check('Workspace starts in Object mode without an element selection',(await state()).mode==='object'&&(await state()).elements.length===0,await state());
  const modelingControls=['.domains','#mesh-edges','#xray','#grid','[data-tab="surface"]','#dimension-fields','.mesh-stats'];
  const visibility=async()=>Promise.all(modelingControls.map(async selector=>({selector,visible:await page.locator(selector).isVisible()})));
  check('Object hides all modeling-only controls rather than disabling them',(await visibility()).every(item=>!item.visible),await visibility());
  check('Object retains its scene operations and Transform inspector',await page.locator('#duplicate').isEnabled()&&await page.locator('#delete').isEnabled()&&await page.locator('#position-fields').isVisible()&&await page.locator('[data-tab="create"]').isVisible(),await page.locator('#property-title').innerText());
  const objectPanel = await page.locator('#left-panel').boundingBox();
  await page.screenshot({path:'output/playwright/modeling-workspace/object-revised.png'});
  await page.locator('[data-mode="modeling"]').click();
  await ensurePanelOpen();
  const modelingPanel = await page.locator('#left-panel').boundingBox();
  const modelingViewport = await page.locator('#viewport').boundingBox();
  check('Modeling toolbox stays docked with a stable width and no canvas overlap',
    Math.abs(modelingPanel.width-objectPanel.width)<1 &&
    Math.abs(modelingPanel.height-modelingViewport.height)<1 &&
    modelingPanel.x+modelingPanel.width<=modelingViewport.x+1,
    {objectPanel,modelingPanel,modelingViewport});
  check('Modeling exposes its controls and geometric properties',(await visibility()).every(item=>item.visible)&&!await page.locator('#position-fields').isVisible(),await visibility());
  const modeSource=await state();
  await page.locator('#xray').click();await page.locator('#mesh-edges').click();await page.locator('#grid').click();
  let display=await page.evaluate(()=>window.modelingProbe.display());
  check('Modeling display controls change actual rendering',display.xray&&display.opacity.every(value=>value===.27)&&display.edgeObjects===0&&!display.grid,display);
  await page.locator('[data-tab="surface"]').click();
  await page.locator('[data-mode="object"]').click();
  display=await page.evaluate(()=>window.modelingProbe.display());
  check('Returning to Object removes transparency and topology overlays',!display.xray&&display.opacity.every(value=>value===1)&&display.edgeObjects===1&&display.grid,display);
  check('A modeling-only tab cannot remain visible in Object',await page.locator('#tab-edit').isVisible()&&!await page.locator('#tab-surface').isVisible(),await page.locator('.panel-tabs').innerText());
  const objectBoundary=await state();
  await page.locator('#viewport').press('Alt+z');await page.locator('#viewport').press('1');
  check('Modeling shortcuts do not act in Object',same(await state(),objectBoundary)&&!(await page.evaluate(()=>window.modelingProbe.display())).xray,await page.evaluate(()=>window.modelingProbe.display()));
  await page.locator('[data-mode="modeling"]').click();
  display=await page.evaluate(()=>window.modelingProbe.display());
  check('Modeling restores its own display settings and active tab',display.xray&&!display.grid&&display.edgeObjects===0&&await page.locator('#tab-surface').isVisible(),display);
  check('Mode and display switches do not mutate geometry or create undo entries',same((await state()).objects,modeSource.objects)&&(await history()).past.length===0,await history());

  await openModeling();
  await ensurePanelOpen();
  await page.locator('#viewport').focus();
  const beforeModeCancel=await state(),modeCancelHistory=await history();
  const freeOrigin=await canvasPoint((await page.evaluate(()=>window.modelingProbe.gizmo())).origin);
  await page.mouse.move(freeOrigin.x+110,freeOrigin.y+40);await page.keyboard.press('g');
  await page.mouse.move(freeOrigin.x+150,freeOrigin.y+60,{steps:5});
  await page.locator('[data-mode="object"]').click();
  check('Changing mode cancels the pending geometry preview',same((await state()).objects,beforeModeCancel.objects)&&same(await history(),modeCancelHistory),await history());
  await page.locator('[data-mode="modeling"]').click();
  check('Explicit mode switch clears the component selection after cancellation',
    (await state()).elements.length===0,(await state()).elements);
  await page.getByLabel('Collapse tool panel').click();await page.locator('[data-mode="object"]').click();
  check('Mode switching restores each workspace panel preference',await page.locator('#left-panel').isVisible(),await page.locator('#workspace').getAttribute('class'));
  await page.locator('[data-tab="create"]').click();
  check('Create has three direct primitive entries and no redundant start card',await page.locator('#tab-create [data-primitive]').count()===3&&await page.getByRole('button',{name:'Start placing',exact:true}).count()===0,await page.locator('#tab-create').innerText());
  await page.locator('[data-primitive="box"]').click();
  const placementRect=await canvas.boundingBox();
  await page.mouse.move(placementRect.x+placementRect.width*.7,placementRect.y+placementRect.height*.7);
  check('Choosing Box directly activates placement without an instructional footer',await page.evaluate(()=>window.modelingProbe.tool())==='create'&&(await page.evaluate(()=>window.modelingProbe.display())).placementObjects===2&&await page.locator('#viewport-hint').count()===0);
  const beforePlacementMode=await state();
  await page.locator('[data-mode="modeling"]').click();
  check('Changing mode exits placement without creating an object',await page.evaluate(()=>window.modelingProbe.tool())==='select'&&(await page.evaluate(()=>window.modelingProbe.display())).placementObjects===0&&same((await state()).objects,beforePlacementMode.objects),await page.evaluate(()=>window.modelingProbe.display()));

  await openModeling();
  await page.mouse.move(20,20);
  await page.screenshot({path:'output/playwright/modeling-workspace/workspace.png'});
  await ensurePanelOpen();
  await page.locator('[data-tab="create"]').click();
  await page.screenshot({path:'output/playwright/modeling-workspace/create.png'});
  await page.locator('[data-tab="surface"]').click();
  await page.screenshot({path:'output/playwright/modeling-workspace/surface.png'});
  await page.locator('[data-tab="edit"]').click();
  await page.setViewportSize({width:1280,height:800});
  await page.screenshot({path:'output/playwright/modeling-workspace/compact.png'});
  check('1280×800 layout fits without page overflow',await page.evaluate(()=>document.documentElement.scrollWidth===innerWidth&&document.documentElement.scrollHeight===innerHeight),await page.evaluate(()=>({width:innerWidth,scrollWidth:document.documentElement.scrollWidth,height:innerHeight,scrollHeight:document.documentElement.scrollHeight})));
  check('No unhandled browser errors',errors.length===0,errors);
  await page.setViewportSize({width:1600,height:1000});
  return {passed:checks.length,failed:failures.length,checks,errors};
}
