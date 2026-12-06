// Run from repository root: node tests/t07/test_web_ui.js
// Or pass a source file path for a focused test fixture.
const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict');
const source=fs.readFileSync(process.argv[2]||'firmware/src/local_webserver.cpp','utf8');
const script=source.match(/<script>([\s\S]*?)<\/script>/)[1];
new vm.Script(script); // syntax-check the real embedded page
assert(!script.includes('127.0.0.1:8765'));
const post=script.slice(script.indexOf('async function post('),script.indexOf("$('fanPwmSlider').addEventListener('input'"));
assert(post.startsWith('async function post('));
async function scenario(responses,expected,first='/api/relay',payload={on:true}) {
  const calls=[],alarms=[],elements={};
  const state={pump:{online:true,busy:false,status:{device:'pump'},epoch:0}};
  let now=0;
  const c={nodes:state,localDevice:'pump',peer:null,pwmDirty:false,commandMessageUntil:0,
    $:id=>elements[id]|| (elements[id]={}),Date,performance:{now:()=>now},
    setTimeout:fn=>{now+=400;fn();},
    requestNode:async(route,path,body)=>{
      assert.equal(route,null);calls.push([path,body]);
      const next=responses.shift();if(next instanceof Error)throw next;
      if(next===undefined)return {pending:true,success:false};return next;
    },addAlarm:(...args)=>alarms.push(args),refresh:async()=>{}};
  vm.createContext(c);vm.runInContext(post,c);
  await c.post('pump',first,payload,'PUMP');
  assert.equal(state.pump.busy,false);assert.equal(alarms.length,1);
  assert.equal(alarms[0][3],expected);assert.equal(calls[0][0],first);
  assert(calls.slice(1).every(x=>x[0]==='/api/t07/result?id=12'));
  assert.equal(calls.filter(x=>x[0]===first).length,1); // never auto-repeat actuation
  return calls.length;
}
(async()=>{
  assert.equal(await scenario([{success:true}],'OBSERVED','/api/relay',{on:false}),1);
  assert.equal(await scenario([{queued:true,id:12},{pending:true},{pending:false,success:true}],'OBSERVED'),3);
  assert.equal(await scenario([{queued:true,id:12},{pending:false,success:false,error:'denied'}],'NOT CONFIRMED'),2);
  assert.equal(await scenario([new Error('network')],'NOT CONFIRMED'),1);
  assert.equal(await scenario([{queued:true,id:0}],'NOT CONFIRMED'),1);
  assert(await scenario([{queued:true,id:12}],'NOT CONFIRMED')>10);
  console.log('6 Webserver JavaScript scenarios PASS');
})().catch(e=>{console.error(e);process.exit(1);});
