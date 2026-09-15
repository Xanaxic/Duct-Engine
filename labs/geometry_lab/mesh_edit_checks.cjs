// Behavior checks for the standalone modeling tools and mesh edit range.
module.exports = async function meshEditChecks(page, run, assert, output) {
    async function gridScene(bump = 0, skew = 0) {
        return page.evaluate(async ({bump, skew}) => {
            DuctLab.loadPreset('empty');
            const m={id:'grid',name:'Grid',v:[],f:[],surface:{mode:'smooth'}};
            for(let z=0;z<5;z++)for(let x=0;x<5;x++)m.v.push([x-2,0,z-2]);
            m.v[12][1]=bump;m.v[12][0]=skew;
            for(let z=0;z<4;z++)for(let x=0;x<4;x++){const a=z*5+x;m.f.push({id:'grid-face-'+a,vs:[a,a+5,a+6,a+1]});}
            const doc=DuctLab.document();doc.objects=[{id:'grid-object',name:'Grid',visible:true,locked:false,color:'#afc4bc',meshes:[m]}];
            await DuctLab.loadDocument(doc);DuctLab.setDomain('vertex');DuctLab.select([{type:'vertex',oid:'grid-object',mid:'grid',id:12}]);
            DuctLab.command('focus');DuctLab.render();return m;
        },{bump,skew});
    }
    await run('smooth moves selected vertices and cancel restores exact source',async()=>{
        const original=await gridScene(.4);
        await page.locator('[data-mesh-tool="smooth"]').click();
        const current=await page.evaluate(()=>DuctLab.document().objects[0].meshes[0]);
        assert(current.v[12][1]<original.v[12][1],`center ${current.v[12][1]} must decrease from .4`);
        assert(current.v[12][1]>0,`center ${current.v[12][1]} should retain positive height`);
        original.v.forEach((p,i)=>{if(i!==12)assert.deepEqual(current.v[i],p,`unselected vertex ${i}`);});
        await page.locator('#overlay').focus();await page.keyboard.press('Escape');
        assert.deepEqual(await page.evaluate(()=>DuctLab.document().objects[0].meshes[0].v),original.v);
    });
    await run('relax improves planar spacing while preserving boundary and topology',async()=>{
        const original=await gridScene(0,.6);
        await page.locator('[data-mesh-tool="relax"]').click();await page.locator('[data-mesh-finish="apply"]').click();
        const after=await page.evaluate(()=>DuctLab.document().objects[0].meshes[0]);
        assert(Math.abs(after.v[12][0])<.6,`center x ${after.v[12][0]} must move toward regular spacing`);
        assert.equal(after.v[12][1],0);assert.deepEqual(after.f,original.f);
        original.v.forEach((p,i)=>{if(i!==12)assert.deepEqual(after.v[i],p,`fixed vertex ${i}`);});
    });
    await run('normal offset soft influence commits once and undo redo save preserve result',async()=>{
        const original=await gridScene();
        const history=await page.evaluate(()=>DuctLab.history().length);
        await page.locator('#overlay').focus();await page.keyboard.press('Alt+s');
        await page.evaluate(()=>DuctLab.meshEdit.settings({offset:.25,soft:true,radius:2.1}));
        const preview=await page.evaluate(()=>DuctLab.document().objects[0].meshes[0]);
        assert(Math.abs(preview.v[12][1]-.25)<1e-8,`selected offset ${preview.v[12][1]}`);
        assert(preview.v[11][1]>0&&preview.v[11][1]<.25,`soft neighbor ${preview.v[11][1]}`);
        assert.deepEqual(preview.v[0],original.v[0]);
        await page.keyboard.press('Enter');assert.equal(await page.evaluate(()=>DuctLab.history().length),history+1);
        await page.keyboard.press('Control+z');assert.deepEqual(await page.evaluate(()=>DuctLab.document().objects[0].meshes[0].v),original.v);
        await page.keyboard.press('Control+y');assert.deepEqual(await page.evaluate(()=>DuctLab.document().objects[0].meshes[0].v),preview.v);
        const saved=await page.evaluate(()=>DuctLab.document());
        await page.evaluate(async doc=>DuctLab.loadDocument(doc),saved);
        assert.deepEqual(await page.evaluate(()=>DuctLab.document().objects[0].meshes[0].v),preview.v);
        const obj=await page.evaluate(()=>DuctLab.exportFiles(true)['visible_scene.obj']);const vertices=obj.split('\n').filter(line=>line.startsWith('v ')).map(line=>line.split(/\s+/).slice(1).map(Number));assert(vertices.some(p=>Math.abs(p[0])<1e-8&&Math.abs(p[1]-.25)<1e-8&&Math.abs(p[2])<1e-8),'OBJ includes displaced center');
    });
    await run('F radius mode cancels independently then Escape cancels the operation',async()=>{
        await gridScene();await page.locator('#overlay').focus();await page.keyboard.press('Alt+s');
        const before=await page.evaluate(()=>DuctLab.meshEdit.state().settings.radius);
        await page.keyboard.press('f');const r=await page.locator('#overlay').boundingBox();
        await page.mouse.move(r.x+r.width*.6,r.y+r.height*.5);await page.evaluate(()=>new Promise(requestAnimationFrame));
        assert.notEqual(await page.evaluate(()=>DuctLab.meshEdit.state().settings.radius),before);
        await page.keyboard.press('Escape');assert.equal(await page.evaluate(()=>DuctLab.meshEdit.state().settings.radius),before);
        assert.equal(await page.evaluate(()=>DuctLab.meshEdit.state().action),'offset');
        await page.keyboard.press('Escape');assert.equal(await page.evaluate(()=>DuctLab.meshEdit.state()),null);
    });
    await run('soft influence never crosses disconnected geometry in one mesh',async()=>{
        await gridScene();
        await page.evaluate(async()=>{const doc=DuctLab.document(),m=doc.objects[0].meshes[0],n=m.v.length;
            m.v.push(...m.v.map(p=>[p[0],p[1]+.1,p[2]]));m.f.push(...m.f.map(f=>({...f,id:f.id+'copy',vs:f.vs.map(i=>i+n)})));
            await DuctLab.loadDocument(doc);DuctLab.setDomain('vertex');DuctLab.select([{type:'vertex',oid:'grid-object',mid:'grid',id:12}]);
            DuctLab.meshEdit.begin('offset');DuctLab.meshEdit.settings({offset:.3,soft:true,radius:100,boundary:false});});
        const m=await page.evaluate(()=>DuctLab.document().objects[0].meshes[0]);
        assert.equal(m.v[12][1],.3);assert.equal(m.v[37][1],.1);await page.evaluate(()=>DuctLab.meshEdit.finish(true));
    });
    await run('mesh edit range protects sibling mesh through selection conversion and numeric edits',async()=>{
        await page.evaluate(async()=>{
            DuctLab.loadPreset('empty');const doc=DuctLab.document();
            const make=(id,x)=>{const m=DuctLab.modeling.primitive('block',1,1,1);m.id=id;m.v=m.v.map(p=>[p[0]+x,p[1],p[2]]);return m;};
            doc.objects=[{id:'pair',name:'Pair',visible:true,locked:false,color:'#cccccc',meshes:[make('A',-2),make('B',0)]},
                {id:'other',name:'Other',visible:true,locked:false,color:'#cccccc',meshes:[make('C',2)]}];
            await DuctLab.loadDocument(doc);DuctLab.setDomain('mesh');DuctLab.select([{type:'mesh',oid:'pair',mid:'A'},{type:'mesh',oid:'other',mid:'C'}]);
        });
        const before=await page.evaluate(()=>DuctLab.document());
        await page.locator('#overlay').focus();await page.keyboard.press('Alt+l');
        assert.deepEqual((await page.evaluate(()=>DuctLab.getState())).scopeMids,['A','C']);
        await page.evaluate(()=>{DuctLab.select([]);DuctLab.setDomain('object');});await page.keyboard.press('Control+a');
        const state=await page.evaluate(()=>DuctLab.getState());assert.equal(state.domain,'mesh');assert.deepEqual(state.selection.map(x=>x.mid).sort(),['A','C']);
        await page.evaluate(()=>{DuctLab.setTool('move');DuctLab.modeling.settings({delta:[0,1,0]});DuctLab.command('numeric');});
        const after=await page.evaluate(()=>DuctLab.document());
        assert.deepEqual(after.objects[0].meshes[1],before.objects[0].meshes[1]);
        assert.equal(after.objects[0].meshes[0].v[0][1],before.objects[0].meshes[0].v[0][1]+1);
        assert.equal(after.objects[1].meshes[0].v[0][1],before.objects[1].meshes[0].v[0][1]+1);
        await page.keyboard.press('h');assert.equal(await page.evaluate(()=>DuctLab.stats().displayTriangles),24);
        await page.keyboard.press('h');assert.equal(await page.evaluate(()=>DuctLab.stats().displayTriangles),36);
        await page.keyboard.press('Alt+l');assert.equal(await page.evaluate(()=>DuctLab.getState().scopeLocked),false);
    });
    await run('spherical bevel junction follows radius instead of inward centroid',async()=>{
        const m=await page.evaluate(()=>{
            const m=DuctLab.modeling.primitive('block',2,2,2);return DuctLab.modeling.evaluate({...m,modifiers:[{type:'bevel',width:.2,segments:4}]});
        });
        const ids=new Set(m.f.filter(f=>f.id.startsWith('corner.')).flatMap(f=>f.vs));
        let maxError=0;
        for(const i of ids){const p=m.v[i],center=[Math.sign(p[0])*.8,p[1]>1?1.8:.2,Math.sign(p[2])*.8];maxError=Math.max(maxError,Math.abs(Math.hypot(...p.map((v,k)=>v-center[k]))-.2));}
        assert(maxError<1e-7,`corner sphere radial error ${maxError}`);return {maxError,corners:ids.size};
    });
    await run('invalid deformation restores source and does not create history',async()=>{
        const original=await gridScene(.4);
        const history=await page.evaluate(()=>DuctLab.stats().history);
        await page.evaluate(()=>{DuctLab.meshEdit.begin('offset');DuctLab.meshEdit.settings({offset:101});});
        assert.match(await page.evaluate(()=>DuctLab.meshEdit.state().error),/参数/);
        assert.deepEqual(await page.evaluate(()=>DuctLab.document().objects[0].meshes[0].v),original.v);
        await page.evaluate(()=>DuctLab.meshEdit.finish());
        assert.equal(await page.evaluate(()=>DuctLab.stats().history),history);
    });
    await run('camera redraw reuses GPU surface and unchanged evaluation cache',async()=>{
        await page.evaluate(()=>{DuctLab.loadPreset('studio');DuctLab.render();});
        const before=await page.evaluate(()=>DuctLab.stats());
        await page.evaluate(()=>{const camera=DuctLab.getState().camera;for(let i=0;i<10;i++){DuctLab.modeling.settings({camera:{...camera,yaw:camera.yaw+i*.03}});DuctLab.render();}});
        const after=await page.evaluate(()=>DuctLab.stats());
        assert.equal(after.evaluations,before.evaluations);assert.equal(after.surfaceUploads,before.surfaceUploads);assert.equal(after.cachedMeshes,6);
        await page.screenshot({path:require('node:path').join(output,'rounded-corners.png'),fullPage:true});
    });
};
