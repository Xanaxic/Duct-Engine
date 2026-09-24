async page => {
 page.setDefaultTimeout(10000);
 const checks=[],errors=[];
 page.on('pageerror',e=>errors.push(e.message));
 const check=(name,ok)=>{if(!ok)throw Error(name);checks.push(name)};
 const cut=()=>page.evaluate(()=>modelingProbe.loopCut());
 const history=()=>page.evaluate(()=>modelingProbe.history());
 await page.goto('http://127.0.0.1:4387'); await page.waitForFunction(()=>window.modelingProbe);
 await page.locator('#viewport').press('a'); await page.keyboard.press('Delete');
 await page.locator('[data-tab=create]').click(); await page.locator('[data-primitive=box]').click();
 const rect=await page.locator('#scene-canvas').boundingBox();
 await page.mouse.click(rect.x+rect.width*.5,rect.y+rect.height*.58);
 await page.keyboard.press('Escape'); await page.keyboard.press('f');
 await page.locator('[data-mode=modeling]').click();
 await page.locator('#modeling-tools [data-tool=loopCut]').click();
 const points=await page.evaluate(()=>modelingProbe.projectedVertices());
 const top=points.slice(4), center={x:top.reduce((s,p)=>s+p.x,0)/4,y:top.reduce((s,p)=>s+p.y,0)/4};
 const move=async p=>page.mouse.move(rect.x+p.x,rect.y+p.y);
 const seg=(p,a,b)=>{const x=b.x-a.x,y=b.y-a.y,t=Math.max(0,Math.min(1,((p.x-a.x)*x+(p.y-a.y)*y)/(x*x+y*y)));return Math.hypot(p.x-a.x-t*x,p.y-a.y-t*y)};
 check('Fixture face interior is beyond old 12px edge target',Math.min(...top.map((p,i)=>seg(center,p,top[(i+1)%4])))>20);
 await move(center);
 check('Entering face center directly acquires a cut',!!(await cut()).hover);
 let last;
 for(let edge=0;edge<4;edge++){
  const a=top[edge],b=top[(edge+1)%4];
  const target={x:(a.x+b.x)*.5*.85+center.x*.15,y:(a.y+b.y)*.5*.85+center.y*.15};
  await move(target); const seed=(await cut()).hover?.seed;
  check(`Edge direction ${edge} remains selectable`,seed!==undefined);
  if(last!==undefined && edge===1)check('Moving decisively to another edge can change direction',seed!==last);
  last=seed;
  for(const t of [.25,.5,.75,1]){
   await move({x:target.x+(center.x-target.x)*t,y:target.y+(center.y-target.y)*t});
   check(`Edge ${edge} to face interior ${t} keeps a preview`,!!(await cut()).hover);
  }
 }
 const source=await page.evaluate(()=>JSON.stringify(modelingProbe.state().objects));
 await page.mouse.move(rect.x+rect.width-25,rect.y+rect.height-25);
 check('Leaving geometry clears preview',!(await cut()).hover);
 await move(center); await page.mouse.wheel(0,-120);
 check('Wheel still adjusts cuts over face interior',(await cut()).count===2);
 check('Hover and wheel leave geometry untouched',await page.evaluate(()=>JSON.stringify(modelingProbe.state().objects))===source);
 await page.screenshot({path:'output/playwright/modeling-workspace/loop-cut-face-hover.png'});
 const before=(await history()).past.length;
 await page.mouse.click(rect.x+center.x,rect.y+center.y);
 check('Clicking face interior commits the displayed cut',(await history()).past.length===before+1);
 await page.keyboard.press('Control+z');
 check('Face-targeted cut undoes exactly',await page.evaluate(()=>JSON.stringify(modelingProbe.state().objects))===source);
 check('No page errors',errors.length===0);
 return {passed:checks.length,checks,errors};
}
