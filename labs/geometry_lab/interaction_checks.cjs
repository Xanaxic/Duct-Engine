module.exports = async function interactionChecks(page, run, assert, output) {
    async function cube() {
        await page.evaluate(async()=>{
            DuctLab.loadPreset('empty');
            const m=DuctLab.modeling.primitive('block',2,2,2),doc=DuctLab.document();
            doc.objects=[{id:'interaction-object',name:'Block',visible:true,locked:false,color:'#c5bba7',meshes:[m]}];
            await DuctLab.loadDocument(doc);
            DuctLab.setDomain('edge');
            DuctLab.select([{type:'edge',oid:'interaction-object',mid:m.id,id:'0_1'}]);
            DuctLab.setSetting('snap',false);DuctLab.setTool('bevel');DuctLab.render();
        });
        return page.evaluate(()=>DuctLab.document());
    }
    await run('bevel handle follows its visible direction and cancel preserves the source',async()=>{
        const before=await cube(),box=await page.locator('#overlay').boundingBox();
        const g=await page.evaluate(()=>DuctLab.gizmo().find(g=>g.kind==='bevel'));
        assert(g);const dx=g.end[0]-g.start[0],dy=g.end[1]-g.start[1],length=Math.hypot(dx,dy);
        const x=box.x+(g.start[0]+g.end[0])/2,y=box.y+(g.start[1]+g.end[1])/2;
        await page.mouse.move(x,y);await page.mouse.down();await page.mouse.move(x+dx/length*20,y+dy/length*20,{steps:3});
        assert((await page.evaluate(()=>DuctLab.gesture())).value>0);
        await page.screenshot({path:require('node:path').join(output,'bevel-interaction.png')});
        await page.keyboard.press('Escape');await page.mouse.up();
        assert.deepEqual((await page.evaluate(()=>DuctLab.document())).objects,before.objects);
        assert.equal(await page.evaluate(()=>DuctLab.getState().tool),'bevel');
    });
    await run('keyboard bevel ignores vertical movement and oversized typed values remain editable',async()=>{
        await cube();const box=await page.locator('#overlay').boundingBox(),x=box.x+box.width/2,y=box.y+box.height/2;
        await page.mouse.move(x,y);await page.locator('#overlay').focus();await page.keyboard.press('Control+b');
        await page.mouse.move(x,y+45,{steps:3});
        assert.equal((await page.evaluate(()=>DuctLab.gesture())).value,0);
        await page.keyboard.type('99');await page.keyboard.press('Enter');
        assert.equal((await page.evaluate(()=>DuctLab.gesture())).kind,'bevel');
        assert.equal(await page.locator('#toast').evaluate(e=>e.classList.contains('show')),false);
        await page.keyboard.press('Escape');
    });
    await run('repeated rejection expires without blocking and full reason remains in reports',async()=>{
        await cube();await page.evaluate(()=>DuctLab.select([]));await page.locator('#overlay').focus();
        await page.keyboard.press('Control+b');
        assert((await page.locator('#statusMessage').textContent()).length>0);
        for(let i=0;i<6;i++){await page.waitForTimeout(450);await page.keyboard.press('Control+b');}
        assert.equal(await page.locator('#statusMessage').textContent(),'');
        assert.equal(await page.locator('#toast').evaluate(e=>e.classList.contains('show')),false);
        await page.locator('#reports summary').click();
        assert((await page.locator('#reportList').textContent()).includes('未选择'));
        await page.locator('#reports summary').click();
    });
    await run('bevel responds immediately when dragging back from its width limit',async()=>{
        await cube();const box=await page.locator('#overlay').boundingBox(),x=box.x+100,y=box.y+100;
        await page.mouse.move(x,y);await page.locator('#overlay').focus();await page.keyboard.press('Control+b');
        await page.mouse.move(x+650,y,{steps:4});
        const maximum=(await page.evaluate(()=>DuctLab.gesture())).value;
        await page.mouse.move(x+640,y);
        const reversed=(await page.evaluate(()=>DuctLab.gesture())).value;
        assert(reversed<maximum,`${reversed} must decrease immediately from ${maximum}`);
        await page.keyboard.press('Escape');
    });
};
