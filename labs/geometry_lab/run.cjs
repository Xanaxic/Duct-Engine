// Standalone HTML regression runner. No engine build or repository dependencies are changed.
const fs = require('node:fs');
const path = require('node:path');
const http = require('node:http');
const assert = require('node:assert/strict');
const { createRequire } = require('node:module');
const moduleRoot = process.env.GEOMETRY_NODE_MODULES || 'C:/Users/Administrator/.cache/codex-runtimes/codex-primary-runtime/dependencies/node/node_modules';
const { chromium } = createRequire(path.join(moduleRoot, '_geometry.cjs'))('playwright');
const html = path.join(__dirname, 'Duct_Geometry_Lab_v4.html');
const output = process.env.GEOMETRY_TEST_OUTPUT || path.join(require('node:os').tmpdir(), 'duct-geometry-tests');
fs.mkdirSync(output, { recursive: true });
const results = [], errors = [];
let browser, server;
async function run(name, fn) {
    try { const detail = await fn(); results.push({ name, pass: true, detail }); console.log('PASS', name, JSON.stringify(detail ?? '')); }
    catch (e) { results.push({ name, pass: false, error: e.stack }); console.log('FAIL', name, e.message); }
}
(async () => {
    server = http.createServer((req, res) => { res.setHeader('Content-Type', 'text/html; charset=utf-8'); res.end(fs.readFileSync(html)); });
    await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
    browser = await chromium.launch({ headless: true, channel: 'msedge' });
    const page = await browser.newPage({ viewport: { width: 1600, height: 1000 } });
    page.on('pageerror', e => errors.push(e.message));
    await page.goto(`http://127.0.0.1:${server.address().port}`);
    await page.waitForFunction(() => !!window.DuctLab);
    await run('startup', async () => { assert.deepEqual(errors, []); return await page.evaluate(() => DuctLab.stats()); });
    await page.screenshot({ path: path.join(output, 'studio.png'), fullPage: true });
    await run('display stats and exported studio materials reflect evaluation',async()=>{
        const data=await page.evaluate(()=>{const files=DuctLab.exportFiles(true),used=[...files['visible_scene.obj'].matchAll(/^usemtl (.+)$/gm)].map(x=>x[1]),defined=[...files['geometry.mtl'].matchAll(/^newmtl (.+)$/gm)].map(x=>x[1]);return {used,defined,stats:document.querySelector('.inspect-stats').textContent};});
        assert(data.used.every(x=>data.defined.includes(x)));assert(data.used.some(x=>x.startsWith('color_')));assert(data.stats.includes('SOURCE FACES'));assert(!data.stats.includes('12DISPLAY TRIS'));return {materials:new Set(data.used).size};
    });
    await run('primitive topology and orientation', async () => {
        const data = await page.evaluate(() => {
            const out=[];
            for(const type of ['block','plane','cylinder','uvsphere','icosphere']) {
                const m=DuctLab.modeling.primitive(type,2,2,2); DuctLab.modeling.check(m,type!=='plane');
                let volume=0;for(const f of m.f)for(let i=1;i<f.vs.length-1;i++){const a=m.v[f.vs[0]],b=m.v[f.vs[i]],c=m.v[f.vs[i+1]];volume+=(a[0]*(b[1]*c[2]-b[2]*c[1])+a[1]*(b[2]*c[0]-b[0]*c[2])+a[2]*(b[0]*c[1]-b[1]*c[0]))/6;}
                out.push({type,v:m.v.length,f:m.f.length,volume});
            }return out;
        });
        assert(data.every(x=>x.type==='plane'||x.volume>0));return data;
    });
    await run('local bevel single, adjacent, all; 1/2/4 segments', async () => {
        const data=await page.evaluate(()=>{const out=[];for(const keys of [['0_1'],['0_1','1_2'],null])for(const segments of [1,2,4]){
            const m=DuctLab.modeling.primitive('block',2,2,2),es=[...new Set(m.f.flatMap(f=>f.vs.map((a,i)=>[a,f.vs[(i+1)%f.vs.length]].sort((a,b)=>a-b).join('_'))))];
            try{const b=DuctLab.modeling.bevel(m,keys||es,.1,segments);DuctLab.modeling.check(b,true);out.push({keys,segments,v:b.v.length,f:b.f.length});}catch(e){out.push({keys,segments,error:e.message});}
        }return out;});assert(data.every(x=>!x.error),JSON.stringify(data));return data;
    });
    await run('two convex components bevel', async () => {
        const data=await page.evaluate(()=>{const m=DuctLab.modeling.primitive('block',2,2,2);m.v.push(...m.v.map(p=>[p[0]+4,p[1],p[2]]));m.f.push(...m.f.map(f=>({...f,id:f.id+'copy',vs:f.vs.map(i=>i+8)})));const keys=[...new Set(m.f.flatMap(f=>f.vs.map((a,i)=>[a,f.vs[(i+1)%f.vs.length]].sort((a,b)=>a-b).join('_'))))];const b=DuctLab.modeling.bevel(m,keys,.08,2);DuctLab.modeling.check(b,true);return {faces:b.f.length};});return data;
    });
    await run('subdivision preserves source and closes surface', async () => {
        return await page.evaluate(()=>{const m=DuctLab.modeling.primitive('block',2,2,2);const before=JSON.stringify(m);const r=DuctLab.modeling.evaluate({...m,modifiers:[{type:'subdivision',level:2,crease:0}]});DuctLab.modeling.check(r,true);if(JSON.stringify(m)!==before||r.f.length!==96)throw Error('source changed or wrong face count');return {source:m.f.length,evaluated:r.f.length};});
    });
    await run('solidify subdivision array chain', async()=>await page.evaluate(()=>{const m=DuctLab.modeling.primitive('plane',2,2,2);m.modifiers=[{type:'solidify',thickness:.2,offset:0},{type:'subdivision',level:1,crease:.7},{type:'array',axis:0,count:3,spacing:3}];const r=DuctLab.modeling.evaluate(m);DuctLab.modeling.check(r,true);return {faces:r.f.length};}));
    await run('real mouse plane extrusion with closed bottom', async () => {
        await page.evaluate(async()=>{DuctLab.loadPreset('empty');DuctLab.modeling.settings({primitive:'plane',width:2,depth:2,height:2,closeExtrusion:true});DuctLab.setTool('create');});
        await page.locator('[data-model-action="create"]').click();
        await page.evaluate(()=>{const o=DuctLab.getState().objects[0],m=o.meshes[0];DuctLab.setDomain('face');DuctLab.select([{type:'face',oid:o.id,mid:m.id,id:m.f[0].id}]);DuctLab.setTool('extrude');DuctLab.command('focus');DuctLab.render();});
        const g=await page.evaluate(()=>{const g=DuctLab.gizmo()[0],r=document.querySelector('#overlay').getBoundingClientRect();return {x:r.x+g.end[0],y:r.y+g.end[1]+8};});
        await page.mouse.move(g.x,g.y);await page.mouse.down();await page.mouse.move(g.x,g.y-110,{steps:12});await page.mouse.up();
        const stats=await page.evaluate(()=>DuctLab.stats());assert.equal(stats.f,6);assert.equal(stats.open,0);assert.equal(stats.error,'');
        await page.evaluate(()=>DuctLab.command('undo'));assert.equal((await page.evaluate(()=>DuctLab.stats())).f,1);
        await page.evaluate(()=>DuctLab.command('redo'));assert.equal((await page.evaluate(()=>DuctLab.stats())).f,6);return stats;
    });
    await run('UI modifiers, shading, save reopen, evaluated OBJ',async()=>{
        await page.evaluate(()=>{DuctLab.setDomain('object');const o=DuctLab.getState().objects[0];DuctLab.select([{type:'object',oid:o.id}]);});
        await page.locator('[data-model-shade="angle"]').click();await page.locator('[data-model-add="subdivision"]').click();
        const data=await page.evaluate(async()=>{const doc=DuctLab.document(),before=JSON.stringify(doc.objects),obj=DuctLab.exportFiles(true)['visible_scene.obj'],toast=document.querySelector('#toast').textContent;await DuctLab.loadDocument(doc);return {same:before===JSON.stringify(DuctLab.document().objects),version:doc.version,mods:doc.objects[0].meshes[0].modifiers,toast,normals:obj.split('\n').filter(x=>x.startsWith('vn ')).length,faces:obj.split('\n').filter(x=>x.startsWith('f ')).length};});
        assert(data.same);assert.equal(data.version,5);assert(data.faces>12,JSON.stringify(data));return data;
    });
    await run('cylinder cap types and bevel',async()=>{
        const data=await page.evaluate(()=>{const results=[];for(const capType of ['ngon','fan','open'])for(const segments of [4,8,16,32]){
            DuctLab.modeling.settings({capType,segments});const m=DuctLab.modeling.primitive('cylinder',2,2,2);try{DuctLab.modeling.check(m,capType!=='open');if(capType!=='open'){const keys=Array.from({length:segments},(_,i)=>[i,(i+1)%segments].sort((a,b)=>a-b).join('_'));const b=DuctLab.modeling.bevel(m,keys,.04,3);DuctLab.modeling.check(b,true);}results.push({capType,segments});}catch(e){results.push({capType,segments,error:e.message});}
        }DuctLab.modeling.settings({capType:'ngon',segments:16});return results;});assert(data.every(x=>!x.error),JSON.stringify(data));return data;
    });
    await run('L shaped prism local bevel',async()=>{
        const data=await page.evaluate(()=>{const p=[[0,0],[0,2],[1,2],[1,1],[2,1],[2,0]],v=p.map(([x,z])=>[x,0,z]);v.push(...v.map(p=>[p[0],1,p[2]]));const polys=[[5,4,3,2,1,0],[6,7,8,9,10,11]];for(let i=0;i<6;i++)polys.push([i,(i+1)%6,(i+1)%6+6,i+6]);const m={id:'L',name:'L prism',v,f:polys.map((vs,i)=>({id:'lf'+i,vs}))};const oriented=DuctLab.modeling.orient(m),results=[];for(const keys of [['0_6'],['1_7'],['0_1','1_2']]){try{const b=DuctLab.modeling.bevel(oriented,keys,.04,2);DuctLab.modeling.check(b,true);results.push({keys,f:b.f.length});}catch(e){results.push({keys,error:e.message});}}return results;});assert(data.every(x=>!x.error),JSON.stringify(data));return data;
    });
    await run('mirror subdivision source validity',async()=>await page.evaluate(()=>{const m=DuctLab.modeling.primitive('block',2,2,2);m.modifiers=[{type:'mirror',axis:0,plane:0},{type:'subdivision',level:1,crease:0}];const r=DuctLab.modeling.evaluate(m);DuctLab.modeling.check(r,true);return {faces:r.f.length};}));
    await run('inward cube diagnosis and repair',async()=>await page.evaluate(()=>{const m=DuctLab.modeling.primitive('block',2,2,2);m.f.forEach(f=>f.vs.reverse());let error='';try{DuctLab.modeling.bevel(m,['0_1'],.1,1);}catch(e){error=e.message;}if(!error.includes('朝向'))throw Error('wrong diagnosis: '+error);const b=DuctLab.modeling.bevel(DuctLab.modeling.orient(m),['0_1'],.1,1);DuctLab.modeling.check(b,true);return error;}));
    await run('modifier coordinates follow numeric object rotation and save',async()=>{
        await page.evaluate(()=>{DuctLab.loadPreset('empty');DuctLab.modeling.settings({primitive:'block',width:2,depth:2,height:2});DuctLab.setTool('create');});
        await page.locator('[data-model-action="create"]').click();
        await page.locator('[data-model-add="array"]').click();
        const before=await page.evaluate(()=>DuctLab.modeling.evaluate(DuctLab.document().objects[0].meshes[0]).v);
        await page.evaluate(()=>{DuctLab.setTool('rotate');DuctLab.modeling.settings({delta:[0,90,0]});DuctLab.command('numeric');});
        const after=await page.evaluate(()=>DuctLab.modeling.evaluate(DuctLab.document().objects[0].meshes[0]).v);
        assert.equal(before.length,after.length);
        before.forEach((p,i)=>{assert(Math.abs(after[i][0]-p[2])<1e-6);assert(Math.abs(after[i][2]+p[0])<1e-6);});
        await page.evaluate(async()=>DuctLab.loadDocument(DuctLab.document()));
        assert.deepEqual(await page.evaluate(()=>DuctLab.modeling.evaluate(DuctLab.document().objects[0].meshes[0]).v),after);
        return {vertices:after.length};
    });
    await run('independent closed-surface checks and normalized corner normals',async()=>{
        const meshes=await page.evaluate(()=>['block','cylinder','uvsphere','icosphere'].map(type=>{const m=DuctLab.modeling.primitive(type,2,2,2);m.surface={mode:'smooth',angle:45,weighted:true};return {type,m,normals:DuctLab.modeling.normals(m)};}));
        for(const {type,m,normals} of meshes){const edges=new Map();for(const f of m.f){assert.equal(new Set(f.vs).size,f.vs.length);for(let i=0;i<f.vs.length;i++){const a=f.vs[i],b=f.vs[(i+1)%f.vs.length],key=[a,b].sort((a,b)=>a-b).join('_');const e=edges.get(key)||[];e.push([a,b]);edges.set(key,e);assert(Math.hypot(...m.v[a].map((x,k)=>x-m.v[b][k]))>1e-8);}}
            assert.equal(m.v.length-edges.size+m.f.length,2,type+' Euler');for(const e of edges.values()){assert.equal(e.length,2,type);assert.deepEqual(e[0],[e[1][1],e[1][0]],type+' winding');}for(const [,n] of normals)assert(Math.abs(Math.hypot(...n)-1)<1e-6,type+' normal');}
        return meshes.map(x=>x.type);
    });
    await run('invalid modifier edit rolls back; apply and undo restore source',async()=>{
        await page.evaluate(()=>{const o=DuctLab.getState().objects[0];DuctLab.select([{type:'object',oid:o.id}]);});
        const before=await page.evaluate(()=>DuctLab.document().objects);
        assert.equal(await page.evaluate(()=>DuctLab.modeling.modifierControl(0,'count',99)),false);
        assert.deepEqual(await page.evaluate(()=>DuctLab.document().objects),before);
        await page.locator('[data-mod-apply="0"]').click();
        const applied=await page.evaluate(()=>DuctLab.document().objects[0].meshes[0]);assert.equal(applied.modifiers.length,0);assert.equal(applied.f.length,18);
        await page.evaluate(()=>DuctLab.command('undo'));assert.deepEqual(await page.evaluate(()=>DuctLab.document().objects),before);
    });
    await run('Prefab retains evaluated shape through source edit and unpack',async()=>{
        const before=await page.evaluate(()=>DuctLab.modeling.evaluate(DuctLab.document().objects[0].meshes[0]).v);
        await page.evaluate(()=>DuctLab.command('prefab'));
        assert.deepEqual(await page.evaluate(()=>DuctLab.modeling.evaluate(DuctLab.document().objects[0].meshes[0]).v),before);
        await page.evaluate(()=>{DuctLab.command('editPrefab');DuctLab.command('saveSource');});
        const after=await page.evaluate(()=>DuctLab.modeling.evaluate(DuctLab.document().objects[0].meshes[0]).v);
        before.forEach((p,i)=>p.forEach((v,k)=>assert(Math.abs(v-after[i][k])<1e-6)));
        await page.evaluate(()=>DuctLab.command('unpack'));
        assert.equal(await page.evaluate(()=>!!DuctLab.document().objects[0].prefab),false);
    });
    await run('real Ctrl B preview, Escape cancel, commit and undo',async()=>{
        await page.evaluate(()=>{DuctLab.loadPreset('empty');DuctLab.modeling.settings({primitive:'block'});DuctLab.setTool('create');});await page.locator('[data-model-action="create"]').click();
        const before=await page.evaluate(()=>DuctLab.document().objects);
        const box=await page.locator('#overlay').boundingBox();const x=box.x+box.width/2,y=box.y+box.height/2;
        await page.mouse.move(x,y);await page.locator('#overlay').focus();await page.keyboard.press('Control+b');await page.mouse.move(x+30,y-15,{steps:5});
        assert.equal(await page.evaluate(()=>DuctLab.gesture()?.kind),'bevel');await page.keyboard.press('Escape');
        assert.deepEqual(await page.evaluate(()=>DuctLab.document().objects),before);
        await page.keyboard.press('Control+b');await page.mouse.move(x+55,y-25,{steps:5});await page.mouse.click(x+55,y-25);
        assert((await page.evaluate(()=>DuctLab.stats())).f>6);await page.evaluate(()=>DuctLab.command('undo'));assert.deepEqual(await page.evaluate(()=>DuctLab.document().objects),before);
    });
    await run('real Alt click edge and Alt drag orbit stay separate',async()=>{
        await page.evaluate(()=>{DuctLab.setDomain('edge');DuctLab.setTool('select');DuctLab.setSetting('xray',true);DuctLab.command('focus');DuctLab.render();});
        const candidate=await page.evaluate(()=>{const m=DuctLab.document().objects[0].meshes[0],r=document.querySelector('#overlay').getBoundingClientRect();for(const e of DuctLab.topology(m.id).edges){const p=e.a!==undefined?m.v[e.a].map((v,i)=>(v+m.v[e.b][i])/2):null;if(!p)continue;const s=DuctLab.project(p),loop=DuctLab.loopAt(s[0],s[1]);if(loop?.items.length)return {x:r.x+s[0],y:r.y+s[1],items:loop.items};}throw Error('no visible edge');});
        await page.keyboard.down('Alt');await page.mouse.click(candidate.x,candidate.y);await page.keyboard.up('Alt');
        assert.deepEqual(await page.evaluate(()=>DuctLab.getState().selection),candidate.items);
        const selected=await page.evaluate(()=>DuctLab.getState().selection);
        await page.keyboard.down('Alt');await page.mouse.move(candidate.x,candidate.y);await page.mouse.down();await page.mouse.move(candidate.x+70,candidate.y+30,{steps:8});await page.mouse.up();await page.keyboard.up('Alt');
        assert.deepEqual(await page.evaluate(()=>DuctLab.getState().selection),selected);
    });
    await run('UV control changes export; invalid documents preserve current scene',async()=>{
        await page.evaluate(()=>{DuctLab.setDomain('object');const o=DuctLab.document().objects[0];DuctLab.select([{type:'object',oid:o.id}]);});
        const before=await page.evaluate(()=>DuctLab.exportFiles(true)['visible_scene.obj']);
        await page.locator('[data-model-uv="scale"]').fill('2');await page.locator('[data-model-uv="scale"]').press('Tab');
        assert.notEqual(await page.evaluate(()=>DuctLab.exportFiles(true)['visible_scene.obj']),before);
        const objects=await page.evaluate(()=>DuctLab.document().objects);
        await page.evaluate(async()=>{const doc=DuctLab.document();doc.objects[0].meshes[0].modifiers=[{type:'unknown'}];await DuctLab.loadDocument(doc);});
        assert.deepEqual(await page.evaluate(()=>DuctLab.document().objects),objects);
    });
    await run('triangle fan cap perimeter excludes internal spokes',async()=>{
        await page.evaluate(()=>{DuctLab.loadPreset('empty');DuctLab.modeling.settings({primitive:'cylinder',capType:'fan',segments:16,width:2,height:2,depth:2});DuctLab.setTool('create');});await page.locator('[data-model-action="create"]').click();
        await page.evaluate(()=>{const o=DuctLab.document().objects[0],m=o.meshes[0],cap=m.f.filter(f=>f.vs.every(i=>Math.abs(m.v[i][1]-2)<1e-6));if(cap.length!==16)throw Error('missing center fan');DuctLab.setDomain('face');DuctLab.select(cap.map(f=>({type:'face',oid:o.id,mid:m.id,id:f.id})));});
        await page.locator('[data-model-action="perimeter"]').click();const selection=await page.evaluate(()=>DuctLab.getState().selection);assert.equal(selection.length,16);assert(selection.every(s=>s.type==='edge'));
        await page.evaluate(()=>DuctLab.modeling.settings({capType:'ngon'}));
    });
    await run('negative plane extrusion remains outward closed',async()=>{
        await page.evaluate(()=>{DuctLab.loadPreset('empty');DuctLab.modeling.settings({primitive:'plane',closeExtrusion:true});DuctLab.setTool('create');});await page.locator('[data-model-action="create"]').click();
        await page.evaluate(()=>{const o=DuctLab.document().objects[0],m=o.meshes[0];DuctLab.setDomain('face');DuctLab.select([{type:'face',oid:o.id,mid:m.id,id:m.f[0].id}]);DuctLab.setTool('extrude');DuctLab.command('focus');DuctLab.render();});
        const g=await page.evaluate(()=>{const g=DuctLab.gizmo()[0],r=document.querySelector('#overlay').getBoundingClientRect();return {x:r.x+g.end[0],y:r.y+g.end[1]+8};});
        await page.mouse.move(g.x,g.y);await page.mouse.down();await page.mouse.move(g.x,g.y+110,{steps:12});await page.mouse.up();
        const stats=await page.evaluate(()=>DuctLab.stats());assert.equal(stats.f,6);assert.equal(stats.open,0);assert.equal(stats.error,'');
        await page.evaluate(()=>{const m=DuctLab.document().objects[0].meshes[0];DuctLab.modeling.check(m,true);DuctLab.modeling.bevel(m,[DuctLab.topology(m.id).edges[0].key],.025,2);});
    });
    await run('hard edge and crease propagate through subdivision and array',async()=>{
        const detail=await page.evaluate(()=>{const m=DuctLab.modeling.primitive('block',2,2,2),shared=m.f.filter(f=>f.vs.includes(0)&&f.vs.includes(1)).map(f=>f.id).sort().join('|');m.hardEdges=[shared];m.creases=[{faces:shared,amount:1}];m.modifiers=[{type:'subdivision',level:1,crease:0},{type:'array',axis:0,spacing:3,count:2}];const out=DuctLab.modeling.evaluate(m);return {hard:out.hardEdges.length,crease:out.creases.length};});
        assert.equal(detail.hard,4);assert.equal(detail.crease,4);return detail;
    });
    await require('./mesh_edit_checks.cjs')(page, run, assert, output);
    await require('./interaction_checks.cjs')(page, run, assert, output);
    await run('offline file opening and software renderer fallback',async()=>{
        const software=await browser.newPage({viewport:{width:1280,height:900}});
        await software.addInitScript(()=>{const original=HTMLCanvasElement.prototype.getContext;HTMLCanvasElement.prototype.getContext=function(type,...args){return /^webgl|experimental-webgl/.test(type)?null:original.call(this,type,...args);};});
        const failures=[];software.on('pageerror',e=>failures.push(e.message));await software.goto(require('node:url').pathToFileURL(html).href);await software.waitForFunction(()=>!!window.DuctLab);
        const stats=await software.evaluate(()=>DuctLab.stats());assert.equal(stats.webgl,false);assert.equal(stats.error,'');assert.deepEqual(failures,[]);
        await software.screenshot({path:path.join(output,'software.png')});await software.close();return {renderer:stats.renderer};
    });
    await page.screenshot({ path: path.join(output, 'modeling.png'), fullPage: true });
    await run('no uncaught browser exceptions',async()=>assert.deepEqual(errors,[]));
})().catch(e=>{console.error(e);results.push({name:'runner',pass:false,error:e.stack});}).finally(async()=>{
    if(browser)await browser.close();if(server)server.close();fs.writeFileSync(path.join(output,'results.json'),JSON.stringify({results,errors},null,2));console.log('Evidence:',output);process.exitCode=results.some(x=>!x.pass)?1:0;
});
