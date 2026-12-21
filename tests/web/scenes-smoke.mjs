// WG1b: the reference scenes of examples/web_scenes (terrain, dungeon, character, props) in a real
// browser on the pinned FuhGLCore web SDK. Each scene must pass its page checks (lit image,
// geometry coverage, scene checks such as CPU culling or CPU skinning) without any WebGL error in
// the console. Usage: node scenes-smoke.mjs [baseUrl] [artifactDir] [scene[,scene...]] [query]
import assert from 'node:assert/strict';
import { mkdir } from 'node:fs/promises';
import { chromium } from 'playwright';
import { captureFrame, captureUrl, assertVisibleCanvas } from './capture.mjs';
const base=process.argv[2]||'http://127.0.0.1:8000/fuhglgraphics_web_scenes.html';
const directory=process.argv[3]||'build-web/artifacts';
const scenes=(process.argv[4]||'terrain,dungeon,character,props').split(',');
const extra=process.argv[5]||''; // e.g. "&gbuffer=4"
await mkdir(directory,{recursive:true});
const browser=await chromium.launch({headless:true,args:['--use-gl=angle','--use-angle=swiftshader','--enable-unsafe-swiftshader']});
try{
  for(const scene of scenes){
    const page=await browser.newPage({viewport:{width:960,height:600},deviceScaleFactor:1});
    const errors=[],warnings=[];
    page.on('pageerror',error=>errors.push(error.message));
    page.on('console',message=>{
      const text=message.text();
      if(/disabled/.test(text)&&/GPU skinning/.test(text))return; // expected on WebGL 2 (needs GL 4.3)
      if(/disabled|INVALID|incomplete|Feedback loop|failed/i.test(text)&&!/Failed to load resource/.test(text))warnings.push(text);
    });
    await page.goto(captureUrl(`${base}?scene=${scene}${extra}`));
    await page.waitForFunction(()=>['passed','failed','unsupported'].includes(document.documentElement.dataset.result),null,{timeout:300000,polling:250});
    const data=await page.locator('html').evaluate(el=>({...el.dataset}));
    assert.equal(data.result,'passed',`${scene}: ${await page.locator('#status').textContent()} ${JSON.stringify(data)}`);
    assert.equal(data.api,'WebGL');
    assert.equal(data.glError,'none');
    assert.equal(data.gbufferPasses,/gbuffer=[1-5]\b/.test(extra)?'2':'1',`${scene}: G-buffer passes`);
    console.log(`web scene ${scene}: checks passed; waiting for capture frame`);
    const shot=await captureFrame(page,`${directory}/web-scene-${scene}${extra?'-fallback':''}.png`,300000,scene);
    const canvasLum=assertVisibleCanvas(shot,scene);
    assert.deepEqual(errors,[],scene);
    assert.deepEqual(warnings,[],`${scene}: no WebGL errors, feedback loops or disabled effects`);
    const {result,api,glError,frames,...rest}=data;
    console.log(`web scene ${scene}: canvas luminance ${canvasLum.toFixed(0)}, ${JSON.stringify(rest)}`);
    await page.close();
  }
}finally{await browser.close();}
