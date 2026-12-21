import assert from 'node:assert/strict';
import test from 'node:test';
import { deflateSync } from 'node:zlib';
import { assertVisibleCanvas, captureFrame, captureFrameNumber, captureTimeoutMs, captureUrl } from './capture.mjs';

const ready = {result: 'passed', api: 'WebGL', glError: 'none',
               frames: String(captureFrameNumber), captureReady: 'yes'};
function mockPage(states, screenshotError) {
  const calls = [];
  let read = 0;
  return {
    calls,
    async waitForFunction(fn, arg, options) {
      calls.push(['wait', options]);
      // Evaluate the serialized browser predicate against the given fixture.
      // No DOM/browser or Playwright installation is needed for these unit tests.
      const matches = new Function('document', `return (${fn})();`);
      assert.equal(matches({documentElement: {dataset: states[0]}}), true);
    },
    locator(selector) {
      assert.equal(selector, 'html');
      return {evaluate: fn => fn({dataset: states[Math.min(read++, states.length - 1)]})};
    },
    async screenshot(options) {
      calls.push(['shot', options]);
      if (screenshotError) throw screenshotError;
      return Buffer.from('mock PNG');
    }
  };
}

test('capture query preserves scene and fallback settings', () => {
  const url = new URL(captureUrl('http://localhost/reference.html?scene=dungeon&gbuffer=4#canvas'));
  assert.equal(url.searchParams.get('scene'), 'dungeon');
  assert.equal(url.searchParams.get('gbuffer'), '4');
  assert.equal(url.searchParams.get('capture'), '1');
  assert.equal(url.hash, '#canvas');
  assert.equal(new URL(captureUrl('http://localhost/?capture=0')).searchParams.get('capture'), '1');
});

test('one shot after the fixed frame, with bounded timeout and timer polling', async () => {
  const page = mockPage([ready, ready]);
  assert.deepEqual(await captureFrame(page, 'shot.png', 300000, 'dungeon'), Buffer.from('mock PNG'));
  assert.deepEqual(page.calls, [
    ['wait', {timeout: 300000, polling: 250}],
    ['shot', {path: 'shot.png', timeout: captureTimeoutMs}]
  ]);
});

test('page failure and wrong frame cannot pass or capture a screenshot', async () => {
  for (const data of [{...ready, result: 'failed', glError: '1282'},
                      {...ready, frames: '26'},
                      {...ready, glError: '1282'}]) {
    const page = mockPage([data]);
    await assert.rejects(captureFrame(page, 'shot.png', 300000, 'dungeon'));
    assert.equal(page.calls.length, 1);
  }
});

test('a late GL error or moving frame after the screenshot fails the test', async () => {
  for (const data of [{...ready, frames: '26'}, {...ready, result: 'failed', glError: '1282'}]) {
    const page = mockPage([ready, data]);
    await assert.rejects(captureFrame(page, 'shot.png', 300000, 'dungeon'));
    assert.equal(page.calls.length, 2);
  }
});

test('screenshot errors are propagated, without retries or a false success', async () => {
  const page = mockPage([ready], new Error('Screenshot timeout'));
  await assert.rejects(captureFrame(page, 'shot.png', 300000, 'dungeon'), /Screenshot timeout/);
  assert.equal(page.calls.length, 2);
});

// Minimal RGB PNG fixture for the scanline decoder (no CRC validation is
// needed here; production inputs are Playwright's own encoded screenshots).
function pngFixture(pixel) {
  const width=10,height=50;
  const header=Buffer.alloc(13);
  header.writeUInt32BE(width,0);header.writeUInt32BE(height,4);
  header[8]=8;header[9]=2;
  const rows=Buffer.alloc(height*(width*3+1));
  for (let y=0;y<height;++y)
    for (let x=0;x<width;++x)
      rows.set(pixel(x,y),y*(width*3+1)+1+x*3);
  const chunk=(type,data)=>{
    const head=Buffer.alloc(8);head.writeUInt32BE(data.length);head.write(type,4);
    return Buffer.concat([head,data,Buffer.alloc(4)]);
  };
  return Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),chunk('IHDR',header),
                        chunk('IDAT',deflateSync(rows)),chunk('IEND',Buffer.alloc(0))]);
}
test('visible image check rejects the uniform background even when it is brighter than 20', () => {
  assert.throws(()=>assertVisibleCanvas(pngFixture(()=>[16,25,35]),'blank'),/non-uniform/);
  assert.throws(()=>assertVisibleCanvas(pngFixture(()=>[0,0,0]),'black'),/non-uniform/);
  assert.ok(assertVisibleCanvas(pngFixture(x=>x<5?[25,25,25]:[130,130,130]),'image')>20);
});
