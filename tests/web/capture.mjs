// Take one real compositor screenshot, after the example explicitly stops
// submitting GL work. A slow compositor still has a finite timeout; neither
// a missing frame nor a failed screenshot is retried or treated as a pass.
import assert from 'node:assert/strict';
import { inflateSync } from 'node:zlib';

export const captureFrameNumber = 25;
export const captureTimeoutMs = 120_000;

export function captureUrl(url) {
  const target = new URL(url);
  target.searchParams.set('capture', '1');
  return target.href;
}

export async function captureFrame(page, path, frameTimeoutMs, label) {
  // A timer poll does not depend on the application's animation frames.
  await page.waitForFunction(
    () => document.documentElement.dataset.captureReady === 'yes' ||
          document.documentElement.dataset.result === 'failed',
    null, {timeout: frameTimeoutMs, polling: 250});
  const readData = () => page.locator('html').evaluate(el => ({...el.dataset}));
  const verify = data => {
    assert.equal(data.result, 'passed', `${label}: page checks ${JSON.stringify(data)}`);
    assert.equal(data.api, 'WebGL', label);
    assert.equal(data.glError, 'none', label);
    assert.equal(data.frames, String(captureFrameNumber), `${label}: capture frame`);
    assert.equal(data.captureReady, 'yes', label);
  };
  verify(await readData());
  const shot = await page.screenshot({path, timeout: captureTimeoutMs});
  // Confirm the renderer stayed on the same frame and no late GL error was reported.
  verify(await readData());
  return shot;
}

// Inspect the compositor image below the status bar. Luminance alone can
// mistake the dark page background for an image; a non-uniform canvas must
// also have measurable contrast. Keep the existing PNG decoding algorithm.
export function screenshotStats(png,skipRows){
  let pos=8,width=0,height=0,channels=0;const idat=[];
  while(pos<png.length){
    const len=png.readUInt32BE(pos),type=png.toString('ascii',pos+4,pos+8),data=png.subarray(pos+8,pos+8+len);
    if(type==='IHDR'){width=data.readUInt32BE(0);height=data.readUInt32BE(4);assert.ok(data[9]===2||data[9]===6,'RGB/RGBA screenshot');channels=data[9]===6?4:3;assert.equal(data[8],8);assert.equal(data[12],0);}
    else if(type==='IDAT')idat.push(data);
    pos+=12+len;
  }
  const raw=inflateSync(Buffer.concat(idat)),stride=width*channels;
  assert.ok(width>0&&height>skipRows,'screenshot contains canvas rows');
  assert.equal(raw.length,height*(stride+1),'complete screenshot rows');
  let prev=Buffer.alloc(stride),sum=0,sumSquares=0,n=0;
  for(let y=0;y<height;++y){
    const filter=raw[y*(stride+1)],line=Buffer.from(raw.subarray(y*(stride+1)+1,(y+1)*(stride+1)));
    for(let x=0;x<stride;++x){
      const a=x>=channels?line[x-channels]:0,b=prev[x],c=x>=channels?prev[x-channels]:0;
      const p=a+b-c,pa=Math.abs(p-a),pb=Math.abs(p-b),pc=Math.abs(p-c);
      const pred=filter===1?a:filter===2?b:filter===3?((a+b)>>1):filter===4?(pa<=pb&&pa<=pc?a:pb<=pc?b:c):0;
      line[x]=(line[x]+pred)&255;
    }
    if(y>=skipRows)for(let x=0;x<width;++x){const o=x*channels;const lum=0.2126*line[o]+0.7152*line[o+1]+0.0722*line[o+2];sum+=lum;sumSquares+=lum*lum;++n;}
    prev=line;
  }
  const mean=sum/n;
  return {mean,contrast:Math.sqrt(Math.max(0,sumSquares/n-mean*mean))};
}

export function assertVisibleCanvas(png,label) {
  const {mean,contrast}=screenshotStats(png,40);
  assert.ok(mean>20&&contrast>4,
    `${label}: canvas must show a non-uniform lit image (luminance ${mean.toFixed(1)}, contrast ${contrast.toFixed(1)})`);
  return mean;
}
