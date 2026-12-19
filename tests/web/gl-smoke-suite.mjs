// WG2a: the native gl_smoke tests (tests/gl_smoke_*.cpp, one page each, built by
// tests/web_gl_smoke) run in a real browser on WebGL 2. Each page runs main() synchronously and
// reports its exit code; 0 = pass, 77 = the test skipped itself (feature not available on WebGL 2).
// The outcome of every test must match tests/web/gl-smoke-expected.json, and a passing test must
// not leave a WebGL error in the console.
// Usage: node gl-smoke-suite.mjs <pageDir> [baseUrl] [artifactDir] [test[,test...]]
//   pageDir: directory with the built web_gl_smoke_*.html (to list the tests)
//   baseUrl: where pageDir is served (default http://127.0.0.1:8000/)
// Writes <artifactDir>/gl-smoke-results.json and gl-smoke-results.md (name, outcome, time).
import assert from 'node:assert/strict';
import { mkdir, readdir, readFile, writeFile } from 'node:fs/promises';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { chromium } from 'playwright';

const pageDir=process.argv[2];
const base=(process.argv[3]||'http://127.0.0.1:8000/').replace(/\/?$/,'/');
const directory=process.argv[4]||'build-web/artifacts';
const only=process.argv[5]?process.argv[5].split(','):null;
assert.ok(pageDir,'usage: node gl-smoke-suite.mjs <pageDir> [baseUrl] [artifactDir] [tests]');
await mkdir(directory,{recursive:true});
const here=dirname(fileURLToPath(import.meta.url));
const expected=JSON.parse(await readFile(join(here,'gl-smoke-expected.json'),'utf8'));

const pages=(await readdir(pageDir)).filter(f=>/^web_gl_smoke_.*\.html$/.test(f)).sort();
const tests=pages.map(f=>f.slice(4,-5)).filter(t=>!only||only.includes(t));
assert.ok(tests.length>0,'no gl_smoke pages found in '+pageDir);

const browser=await chromium.launch({headless:true,args:['--use-gl=angle','--use-angle=swiftshader','--enable-unsafe-swiftshader']});
const results=[];
try{
  for(const test of tests){
    const page=await browser.newPage({viewport:{width:320,height:320}});
    const glErrors=[];
    page.on('console',m=>{const t=m.text();if(m.type()==='error'||/WebGL: INVALID|GL_INVALID|GL ERROR/i.test(t))glErrors.push(t);});
    page.on('pageerror',e=>glErrors.push('pageerror: '+e.message));
    const t0=Date.now();
    await page.goto(base+'web_'+test+'.html');
    let state='timeout';
    try{
      await page.waitForFunction(()=>document.documentElement.dataset.result!=='loading',null,{timeout:300000,polling:250});
      state=await page.evaluate(()=>document.documentElement.dataset.result);
    }catch(e){/* timeout */}
    const ms=Date.now()-t0;
    const code=await page.evaluate(()=>document.documentElement.dataset.code??null).catch(()=>null);
    const log=await page.evaluate(()=>window.fuhglLog||[]).catch(()=>[]);
    await page.close();
    const outcome=state==='exit'?(code==='0'?'pass':code==='77'?'skip':'fail('+code+')'):state;
    // the page's own errors (printErr) are not GL errors; WebGL reports its own console messages
    const webglErrors=glErrors.filter(t=>!log.includes(t));
    results.push({test,outcome,ms,webglErrors:webglErrors.slice(0,5),log:log.slice(-40)});
    console.log(`${test}: ${outcome} (${ms} ms)${webglErrors.length?' WebGL errors: '+webglErrors.length:''}`);
    if(outcome!=='pass')for(const l of log.slice(-15))console.log('    '+l);
  }
}finally{
  await browser.close();
}
await writeFile(join(directory,'gl-smoke-results.json'),JSON.stringify(results,null,1));
const md=['| Test | Outcome | Time (ms) |','| --- | --- | ---: |',...results.map(r=>`| ${r.test} | ${r.outcome} | ${r.ms} |`)].join('\n')+'\n';
await writeFile(join(directory,'gl-smoke-results.md'),md);

const failures=[];
if(!only)for(const t of Object.keys(expected.tests))
  if(!tests.includes(t))failures.push(`${t}: expected ${expected.tests[t].outcome}, but no page was built`);
for(const r of results){
  const want=expected.tests[r.test];
  if(!want)failures.push(`${r.test}: no expectation in gl-smoke-expected.json (got ${r.outcome})`);
  else if(want.outcome!==r.outcome)failures.push(`${r.test}: expected ${want.outcome}, got ${r.outcome}`);
  if(r.outcome==='pass'&&r.webglErrors.length)failures.push(`${r.test}: WebGL errors: ${r.webglErrors.join(' | ')}`);
}
const counts=results.reduce((a,r)=>(a[r.outcome]=(a[r.outcome]||0)+1,a),{});
console.log('gl-smoke suite:',JSON.stringify(counts));
assert.deepEqual(failures,[],failures.join('\n'));
