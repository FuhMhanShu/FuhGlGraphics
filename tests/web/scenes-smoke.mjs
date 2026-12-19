// WG1b: the reference scenes of examples/web_scenes (terrain, dungeon, character, props) in a real
// browser on the pinned FuhGLCore web SDK. Each scene must pass its page checks (lit image,
// geometry coverage, scene checks such as CPU culling or CPU skinning) without any WebGL error in
// the console. Usage: node scenes-smoke.mjs [baseUrl] [artifactDir] [scene[,scene...]] [query]
import assert from 'node:assert/strict';
import { mkdir } from 'node:fs/promises';
import { inflateSync } from 'node:zlib';
import { chromium } from 'playwright';
const base=process.argv[2]||'http://127.0.0.1:8000/fuhglgraphics_web_scenes.html';
const directory=process.argv[3]||'build-web/artifacts';
const scenes=(process.argv[4]||'terrain,dungeon,character,props').split(',');
const extra=process.argv[5]||''; // e.g. "&gbuffer=4"
await mkdir(directory,{recursive:true});
// mean luminance of an 8-bit RGB/RGBA PNG (Playwright screenshot) below the status bar: the
// canvas must show the image, not only the offscreen target the page checks read back
function screenshotLuminance(png,skipRows){
  let pos=8,width=0,height=0,channels=0;const idat=[];
  while(pos<png.length){
    const len=png.readUInt32BE(pos),type=png.toString('ascii',pos+4,pos+8),data=png.subarray(pos+8,pos+8+len);
    if(type==='IHDR'){width=data.readUInt32BE(0);height=data.readUInt32BE(4);channels=data[9]===6?4:3;assert.equal(data[8],8);assert.equal(data[12],0);}
    else if(type==='IDAT')idat.push(data);
    pos+=12+len;
  }
  const raw=inflateSync(Buffer.concat(idat)),stride=width*channels;
  let prev=Buffer.alloc(stride),sum=0,n=0;
  for(let y=0;y<height;++y){
    const filter=raw[y*(stride+1)],line=Buffer.from(raw.subarray(y*(stride+1)+1,(y+1)*(stride+1)));
    for(let x=0;x<stride;++x){
      const a=x>=channels?line[x-channels]:0,b=prev[x],c=x>=channels?prev[x-channels]:0;
      const p=a+b-c,pa=Math.abs(p-a),pb=Math.abs(p-b),pc=Math.abs(p-c);
      const pred=filter===1?a:filter===2?b:filter===3?((a+b)>>1):filter===4?(pa<=pb&&pa<=pc?a:pb<=pc?b:c):0;
      line[x]=(line[x]+pred)&255;
    }
    if(y>=skipRows)for(let x=0;x<width;++x){const o=x*channels;sum+=0.2126*line[o]+0.7152*line[o+1]+0.0722*line[o+2];++n;}
    prev=line;
  }
  return sum/n;
}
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
    await page.goto(`${base}?scene=${scene}${extra}`);
    await page.waitForFunction(()=>['passed','failed','unsupported'].includes(document.documentElement.dataset.result),null,{timeout:300000});
    const data=await page.locator('html').evaluate(el=>({...el.dataset}));
    assert.equal(data.result,'passed',`${scene}: ${await page.locator('#status').textContent()} ${JSON.stringify(data)}`);
    assert.equal(data.api,'WebGL');
    assert.equal(data.glError,'none');
    assert.equal(data.gbufferPasses,/gbuffer=[1-5]\b/.test(extra)?'2':'1',`${scene}: G-buffer passes`);
    await page.waitForFunction(()=>+document.documentElement.dataset.frames>24,null,{timeout:300000});
    const shot=await page.screenshot({path:`${directory}/web-scene-${scene}${extra?'-fallback':''}.png`});
    const canvasLum=screenshotLuminance(shot,40);
    assert.ok(canvasLum>20,`${scene}: the canvas shows the image (mean luminance ${canvasLum.toFixed(1)})`);
    assert.deepEqual(errors,[],scene);
    assert.deepEqual(warnings,[],`${scene}: no WebGL errors, feedback loops or disabled effects`);
    const {result,api,glError,frames,...rest}=data;
    console.log(`web scene ${scene}: canvas luminance ${canvasLum.toFixed(0)}, ${JSON.stringify(rest)}`);
    await page.close();
  }
}finally{await browser.close();}
