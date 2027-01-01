import {createServer} from 'node:http';
import {readFile,writeFile} from 'node:fs/promises';
import {resolve,extname,sep} from 'node:path';
import assert from 'node:assert/strict';
const [siteArg,out,chrome,playwright,collectionArg,escape] = process.argv.slice(2);
const {chromium}=await import(playwright),site=resolve(siteArg),collection=resolve(collectionArg);
const server=createServer(async(req,res)=>{
 try {
  const request = new URL(req.url, 'http://localhost').pathname;
  const fromCollection = request.startsWith('/collection/');
  const root = fromCollection ? collection : site;
  const relative = fromCollection ? request.slice('/collection'.length) : request;
  const path = resolve(root, '.' + relative);
  assert(path.startsWith(root + sep), 'Selector observations use the qualified app and fixed collection');
  const bytes=await readFile(path);
  res.writeHead(200,{'Cross-Origin-Opener-Policy':'same-origin','Cross-Origin-Embedder-Policy':'require-corp',
   'Content-Type':({'.html':'text/html','.js':'text/javascript','.wasm':'application/wasm'})[extname(path)]||'application/octet-stream'});
  res.end(bytes);
 } catch {res.writeHead(404);res.end();}
});
await new Promise(ok=>server.listen(0,'127.0.0.1',ok));
const browser=await chromium.launch({executablePath:chrome,headless:true,args:['--no-sandbox','--use-angle=swiftshader','--enable-unsafe-swiftshader']});
// The threads the app is built to start with, read from the program itself.
const pool=/pthreadPoolSize=(\d+)/.exec(await readFile(resolve(site,'edi_app.js'),'utf8'));
assert(pool,'The browser program must name the number of threads it starts with');
const results={};
let machine=0;
try {
 for(const count of (escape?['4']:['0','1','4','all','restore'])) {
  const context=await browser.newContext({viewport:{width:1280,height:768}}),page=await context.newPage();
  const origin=`http://127.0.0.1:${server.address().port}`;
  const invoke=async(choice)=>{
   const control=choice==='read'||escape!=='ignored-persistence'?escape:'';
   const query = new URLSearchParams({
    THREAD_SELECTOR_COUNT: choice,
    THREAD_SELECTOR_ESCAPE: control || '',
    THREAD_SELECTOR_COLLECTION: origin + '/collection/',
   });
   await page.goto(`${origin}/edi_app.html?${query}`);
   await page.waitForFunction(()=>!!window.__threadSelectorObservation,undefined,{timeout:150000});
   return await page.evaluate(()=>window.__threadSelectorObservation);
  };
  results[count]={selected:await invoke(String(count)),reopened:await invoke('read')};
  machine=await page.evaluate(()=>navigator.hardwareConcurrency);
  await context.close();
 }
 await writeFile(out,JSON.stringify({backend:'browser',isolated:true,processors:machine,cores:machine,preallocated:Number(pool[1]),results},null,2));
} finally {await browser.close();await new Promise(ok=>server.close(ok));}
