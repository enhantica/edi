// Execute the shipped storage script with real Chromium handles, independent of Qt rendering.
import assert from 'node:assert/strict';
import {createServer} from 'node:http';
import {readFile,writeFile} from 'node:fs/promises';
import {join} from 'node:path';
const [root,input,output,chrome,scenario='population']=process.argv.slice(2);
assert(root&&input&&output&&chrome,'Storage observations require source, independent files, output and pinned Chromium');
const source=await readFile(join(root,'app/src/web_storage.cpp'),'utf8');
const bodies={};
for(const name of ['edi_storage_install','edi_storage_pick_open','edi_storage_write','edi_storage_drop','edi_storage_resume']) {
  const match=source.match(new RegExp('EM_JS\\([^,]+,\\s*'+name+',\\s*\\([^]*?\\), \\{([^]*?)\\n\\}\\);'));
  assert(match,'The storage observer must execute each actual production entry point');bodies[name]=match[1];
}
const toolchain=process.env.EDI_WASM_TOOLCHAIN||join(process.env.HOME,'.cache/edi-wasm');
const {chromium}=await import(join(toolchain,'playwright/node_modules/playwright-core/index.mjs'));
const server=createServer((req,res)=>{res.writeHead(200,{'Content-Type':'text/html'});res.end('<!doctype html><title>Storage boundary</title>');});
await new Promise(ok=>server.listen(0,'127.0.0.1',ok));
const browser=await chromium.launch({executablePath:chrome,args:['--no-sandbox'],headless:true});
try {
 const page=await browser.newPage();await page.goto('http://127.0.0.1:'+server.address().port);
 const files=JSON.parse(await readFile(input,'utf8'));
 const result=await page.evaluate(async({bodies,files,scenario})=>{
   const root=await navigator.storage.getDirectory();const chosen=await root.getDirectoryHandle('existing-project',{create:true});
   const bytes=text=>Uint8Array.from(atob(text),c=>c.charCodeAt(0));
   const write=async(name,body)=>{const parts=name.split('/');let parent=chosen;for(const part of parts.slice(0,-1))parent=await parent.getDirectoryHandle(part,{create:true});const stream=await(await parent.getFileHandle(parts.at(-1),{create:true})).createWritable();await stream.write(body);await stream.close();};
   for(const [name,body] of Object.entries(files))await write(name,bytes(body));
   const structure=Object.keys(files).find(name=>name.startsWith('structures/'));
   const experiment=Object.keys(files).find(name=>name.startsWith('experiments/'));
   if(!structure||!experiment)throw Error('The source must contain both entity families');
   await write('structures/obsolete.edi',bytes(files[structure]));
   await write('experiments/obsolete.edi',bytes(files[experiment]));
   const answers=new Map(),pending=new Map();
   const Module={
     _edi_storage_answered:(job,text)=>{const value=JSON.parse(text);answers.set(job,value);pending.get(job)?.(value);},
     _edi_storage_serial_finished:()=>{},
   };
   const UTF8ToString=value=>value,stringToNewUTF8=value=>value;
   const FS={mkdirTree:()=>{},writeFile:()=>{}};
   window.showDirectoryPicker=async()=>chosen;window.showSaveFilePicker=async()=>{};window.showOpenFilePicker=async()=>{};
   new Function('FS','Module','UTF8ToString','stringToNewUTF8',bodies.edi_storage_install)(FS,Module,UTF8ToString,stringToNewUTF8);
   const invoke=(name,args)=>new Function('FS','Module','UTF8ToString','stringToNewUTF8',...args.map(([key])=>key),bodies[name])(FS,Module,UTF8ToString,stringToNewUTF8,...args.map(([,value])=>value));
   const answer=job=>answers.has(job)?Promise.resolve(answers.get(job)):new Promise(ok=>pending.set(job,ok));
   const loaded=new Map();
   let revision=0;
   // Stand in for the native data bridge while exercising the shipped browser reads, writes and record transactions.
   ediStorage.policy=(operation,args)=>{
     switch(operation) {
       case 0: return crypto.randomUUID();
       case 2: return void loaded.set(args.key,args.paths);
       case 3: return loaded.get(args.key).filter(path=>!args.paths.includes(path));
       case 5: return {...args.record,key:args.key,kind:args.kind,name:args.name,
         ...(args.handle?{handle:args.handle}:{}),
         ...(args.recovery?{recovery:true}:{saved:true,time:++revision})};
       case 7: return ['edi',args.recovery?'recovery':'projects',args.key];
       case 8: return args.root+'/'+args.name;
       case 9:
         if(!args.record)return 'none';
         if(args.whole||!args.record.saved)return 'remove';
         args.record.recovery=false;
         return 'put';
       case 10: return ['recovery'];
       case 12: return {key:args.key,kind:args.kind,name:args.name,handle:args.handle,saved:true,time:++revision};
       case 15: return args.recovery?'browser':args.kind;
       case 18: return {ok:true,key:args.key,kind:args.kind,name:args.handle.name};
       // Members a stored copy leaves out (ADR-0052).
       case 22: return args.path.split('/').some(part=>part.startsWith('.')||part==='__pycache__'||part==='build')
         ||/\.(pyc|edi-staged)$/.test(args.path);
       default: throw Error('Unexpected storage marshalling operation '+operation);
     }
   };
   const resume=job=>invoke('edi_storage_resume',[['job',job]]);
   const open=async(job,folder)=>{
     // OPFS substitutes for the user-granted disk handle.
     for(const name of ['queryPermission','requestPermission'])if(typeof folder[name]!=='function')
       Object.defineProperty(folder,name,{value:async()=> 'granted'});
     window.showDirectoryPicker=async()=>folder;
     invoke('edi_storage_pick_open',[['job',job],['kind_utf8','folder'],['root_utf8','/opened']]);
     return answer(job);
   };
   const writePicked=async(job,picked)=>{
     ediStorage.staged.set(job,Object.entries(files).map(([name,body])=>[name,bytes(body)]));
     invoke('edi_storage_write',[['job',job],['key_utf8',picked.key],['kind_utf8','folder'],['name_utf8',picked.name],['recovery',0]]);
     resume(job);
     return answer(job);
   };
   const picked=await open(1,chosen);if(!picked.ok)throw Error(JSON.stringify(picked));
   // Files added outside the app after Open were never part of its project inventory.
   await write('keep.txt','independent unrelated content');await write('photos/keep.txt','independent nested content');
   const written=await writePicked(2,picked);const actual={};
   for(const [name,handle] of await ediStorage.walk(chosen,'',[]))actual[name]=btoa(String.fromCharCode(...new Uint8Array(await(await handle.getFile()).arrayBuffer())));
   const cleanup=[];let nextJob=100;
   const faultSpecs=[];
   if(scenario.startsWith('cleanup'))for(const category of ['structures','experiments']) {
     for(const error of ['NotAllowedError','NoModificationAllowedError','UnknownError','Error','NotFoundError'])faultSpecs.push({stage:'remove',category,error});
     for(const stage of ['lookup','list'])for(const error of ['NotAllowedError','UnknownError'])faultSpecs.push({stage,category,error});
   }
   for(const spec of faultSpecs.filter(s=>scenario==='cleanup'||scenario===`cleanup:${s.stage}:${s.category}:${s.error}`)) {
     const destination=await root.getDirectoryHandle('cleanup-'+nextJob,{create:true});
     const put=async(path,body)=>{let parent=destination;const parts=path.split('/');for(const part of parts.slice(0,-1))parent=await parent.getDirectoryHandle(part,{create:true});const stream=await(await parent.getFileHandle(parts.at(-1),{create:true})).createWritable();await stream.write(body);await stream.close();};
     for(const [path,body] of Object.entries(files))await put(path,bytes(body));
     await put('structures/obsolete.edi',bytes(files[structure]));await put('experiments/obsolete.edi',bytes(files[experiment]));
     const categoryHandle=await destination.getDirectoryHandle(spec.category);
     const originalGet=destination.getDirectoryHandle.bind(destination),originalRemove=categoryHandle.removeEntry.bind(categoryHandle);
     const originalEntries=destination.entries.bind(destination);
     let failing=spec.stage==='list',attempts=0;
     const fault=()=>{++attempts;throw spec.error==='Error'?new Error('independent cleanup refusal'):new DOMException('independent cleanup refusal',spec.error);};
     Object.defineProperty(destination,'getDirectoryHandle',{value:async(name,options)=>{
       if(name!==spec.category)return originalGet(name,options);
       if(failing&&spec.stage==='lookup'&&!options?.create)fault();
       return categoryHandle;
     }});
     Object.defineProperty(destination,'entries',{value:async function*(){
       for await(const entry of originalEntries()){
         if(failing&&spec.stage==='list'&&entry[0]===spec.category)fault();
         yield entry;
       }
     }});
     Object.defineProperty(categoryHandle,'removeEntry',{value:async(name,options)=>{if(name==='obsolete.edi'){++attempts;if(failing)throw spec.error==='Error'?new Error('independent cleanup refusal'):new DOMException('independent cleanup refusal',spec.error);}return originalRemove(name,options);}});
     const firstPick=await open(nextJob++,destination);
     const knownBefore=firstPick.ok?[...loaded.get(firstPick.key)].sort():null;
     const revisionBefore=firstPick.ok?(await ediStorage.record(firstPick.key)).time:null;
     if(firstPick.ok)await put('keep.txt','independent unrelated content');
     if(spec.stage==='remove'&&spec.error==='NotFoundError')await originalRemove('obsolete.edi');
     failing=true;
     const first=firstPick.ok?await writePicked(nextJob++,firstPick):firstPick;
     const knownAfter=firstPick.ok?[...loaded.get(firstPick.key)].sort():null;
     const revisionAfter=firstPick.ok?(await ediStorage.record(firstPick.key)).time:null;
     const attemptsBeforeRetry=attempts;failing=false;
     const membersAfterFailure=(await ediStorage.walk(destination,'',[])).map(([name])=>name).sort();
     const retryPick=firstPick.ok?firstPick:await open(nextJob++,destination);
     if(!firstPick.ok&&retryPick.ok)await put('keep.txt','independent unrelated content');
     const retry=retryPick.ok?await writePicked(nextJob++,retryPick):retryPick;
     const members=(await ediStorage.walk(destination,'',[])).map(([name])=>name).sort();
     cleanup.push({...spec,firstPick,first,retry,knownBefore,knownAfter,revisionBefore,revisionAfter,attemptsBeforeRetry,attemptsAfterRetry:attempts,membersAfterFailure,members,knownAfterRetry:[...loaded.get(retryPick.key)||[]].sort()});
   }
   // Hold the write across Discard while the browser owns the actual record and lock.
   let releaseWrite, announceHeld, recoveryPresent=true;
   const held=new Promise(ok=>announceHeld=ok), gate=new Promise(ok=>releaseWrite=ok);
   await ediStorage.put({key:'held-recovery',saved:true,kind:'browser',name:'held'});
   ediStorage.opfs=async()=>({removeEntry:async()=>{recoveryPresent=false;}});
   ediStorage.writeBrowser=async()=>{announceHeld();await gate;recoveryPresent=true;};
   ediStorage.staged.set(10,[['project.edi',new Uint8Array([1])]]);
   invoke('edi_storage_write',[['job',10],['key_utf8','held-recovery'],['kind_utf8','browser'],['name_utf8','held'],['recovery',1]]);
   resume(10);
   await Promise.race([held,answer(10).then(result=>{
     throw Error('The recovery write must reach the held boundary: '+JSON.stringify(result));
   })]);
   invoke('edi_storage_drop',[['job',11],['key_utf8','held-recovery'],['whole',0]]);
   resume(11);
   await new Promise(ok=>requestAnimationFrame(ok));
   const discardedBeforeWriteSettled=answers.has(11);
   releaseWrite();
   const [recoveryWrite,drop]=await Promise.all([answer(10),answer(11)]);
   if(!recoveryWrite.ok||!drop.ok)throw Error('Both the held write and Discard must finish: '+JSON.stringify([recoveryWrite,drop]));
   return {picked,written,actual,cleanup,recoveryRace:{discardedBeforeWriteSettled,recoveryPresent}};
 },{bodies,files,scenario});
 await writeFile(output,JSON.stringify(result,null,2));
} finally {await browser.close();await new Promise(ok=>server.close(ok));}
