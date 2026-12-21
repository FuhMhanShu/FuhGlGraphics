// W3b: the G3 demo (examples/web_demo) in a real browser, built against the pinned FuhGLCore
// web SDK. Fails on any WebGL error in the console: WebGL drops draws (feedback loops,
// invalid texture formats) that desktop GL would execute, and the image checks may miss that.
import assert from 'node:assert/strict';
import { mkdir } from 'node:fs/promises';
import { chromium } from 'playwright';
import { captureFrame, captureUrl, assertVisibleCanvas } from './capture.mjs';
const url=process.argv[2]??'http://127.0.0.1:8000/fuhglgraphics_web_demo.html';
const directory=process.argv[3]??'build-web/artifacts';
// WG1: expected G-buffer geometry passes (1, or 2 with "?gbuffer=4" in the URL)
const expectPasses=process.argv[4]||(/[?&]gbuffer=[1-5]\b/.test(url)?'2':'1');
const shot=process.argv[5]??'web-demo-running.png';
await mkdir(directory,{recursive:true});
const browser=await chromium.launch({headless:true,args:['--use-gl=angle','--use-angle=swiftshader','--enable-unsafe-swiftshader']});
try{
  const page=await browser.newPage({viewport:{width:960,height:600},deviceScaleFactor:1});
  const errors=[],warnings=[];
  page.on('pageerror',error=>errors.push(error.message));
  page.on('console',message=>{
    const text=message.text();
    // the only expected degradation on WebGL 2: GPU skinning needs GL 4.3 compute/SSBOs
    if(/disabled/.test(text)&&/GPU skinning/.test(text))return;
    if(/disabled|INVALID|incomplete|Feedback loop|failed/i.test(text)&&!/Failed to load resource/.test(text))warnings.push(text);
  });
  await page.goto(captureUrl(url));
  await page.waitForFunction(()=>['passed','failed','unsupported'].includes(document.documentElement.dataset.result),null,{timeout:240000,polling:250});
  const data=await page.locator('html').evaluate(el=>({...el.dataset}));
  assert.equal(data.result,'passed',`${await page.locator('#status').textContent()} ${JSON.stringify(data)}`);
  assert.equal(data.api,'WebGL');
  assert.equal(data.glError,'none');
  assert.ok(+data.meanLum>40,'scene lit');
  assert.equal(data.gbufferPasses,expectPasses,'G-buffer passes');
  assert.ok(+data.decalPixels>500,'decal visible');
  const screenshot=await captureFrame(page,directory+'/'+shot,240000,'web demo');
  assertVisibleCanvas(screenshot,'web demo');
  assert.deepEqual(errors,[]);
  assert.deepEqual(warnings,[],'no WebGL errors, feedback loops or disabled effects');
  console.log(`web demo smoke: mean luminance ${data.meanLum}, sky ${data.sky}, first image ${data.firstImageMs} ms, G-buffer passes ${data.gbufferPasses}, decal pixels ${data.decalPixels}`);
}finally{await browser.close();}
