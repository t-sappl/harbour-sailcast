const fs=require('fs'), vm=require('vm');
const src=fs.readFileSync('qml/SleepTimer.qml','utf8');
const a=src.indexOf('    function _autoOn()'), b=src.indexOf('    Timer {\n        id: restoreTimer');
let code=src.slice(a,b);
let store={};
let log=[];
const ctx={store, log, console, Date:null,
 core:{setting:(k,d)=>(k in store?store[k]:d), setSetting:(k,v)=>{store[k]=v}},
 active:false, controller:{stopAtEnd:false}, _expiredAt:0, _expiredMinutes:0, extendFrameMs:600000,
 _run:(m,w)=>{log.push(['run',m,w]); ctx.active=true}, autoDismissed:(u)=>log.push(['dismissed',u.toString()]),
 autoStarted:()=>{}};
let fakeNow=new Date(2026,11,1,12,0,0).getTime();
class FD extends Date{ constructor(...a){ if(a.length===0) super(fakeNow); else super(...a);} static now(){return fakeNow;} }
ctx.Date=FD;
vm.createContext(ctx);
vm.runInContext(code,ctx);
function at(h,m,d=1){ fakeNow=new Date(2026,11,d,h,m,0).getTime(); }
function reset(){ store={}; ctx.store=store; ctx.core.setting=(k,d)=>(k in store?store[k]:d); ctx.core.setSetting=(k,v)=>{store[k]=v}; log.length=0; ctx.active=false; ctx._expiredAt=0; ctx.controller.stopAtEnd=false; ctx.controller.playing=false;}
function t(name,f){ reset(); try{ const r=f(); console.log((r?'OK  ':'FAIL')+' '+name); }catch(e){console.log('ERR '+name+' '+e)} }
const call=(s)=>vm.runInContext(s,ctx);
t('window edges 21:59/22:00/00:00/05:59/06:00',()=>{
  const res=[[21,59,false],[22,0,true],[0,0,true],[5,59,true],[6,0,false]].map(([h,m,e])=>{at(h,m); return call('inWindow(new Date())')===e});
  return res.every(x=>x);});
t('day window 9-17',()=>{store['sleep.autoFrom']='540';store['sleep.autoTo']='1020';at(9,0);const a=call('inWindow(new Date())');at(17,0);const b=call('inWindow(new Date())');at(8,59);const c=call('inWindow(new Date())');return a&&!b&&!c;});
t('from=to empty window (412)',()=>{store['sleep.autoFrom']='360';store['sleep.autoTo']='360';at(3,0);return !call('inWindow(new Date())')&&(at(15,0),!call('inWindow(new Date())'));});
t('windowEnd 23:00 -> next day 06:00',()=>{at(23,0);const e=call('windowEnd(new Date())');return e.getDate()===2&&e.getHours()===6;});
t('windowEnd 02:00 -> same day 06:00',()=>{at(2,0);const e=call('windowEnd(new Date())');return e.getDate()===1&&e.getHours()===6;});
t('auto start in window',()=>{store['sleep.auto']='1';at(23,0);call('noteExplicitPlay()');return JSON.stringify(log)==='[["run",30,"window"]]';});
t('auto off: no start',()=>{at(23,0);call('noteExplicitPlay()');return log.length===0;});
t('outside window: no start',()=>{store['sleep.auto']='1';at(12,0);call('noteExplicitPlay()');return log.length===0;});
t('running timer not replaced',()=>{store['sleep.auto']='1';at(23,0);ctx.active=true;call('noteExplicitPlay()');return log.length===0;});
t('stopAtEnd blocks',()=>{store['sleep.auto']='1';at(23,0);ctx.controller.stopAtEnd=true;call('noteExplicitPlay()');return log.length===0;});
t('dismiss then no auto, until 06:00; after 06:00 window over',()=>{store['sleep.auto']='1';at(23,0);call('noteDismissed(true)');const d1=log.length===1;log.length=0;at(23,30);call('noteExplicitPlay()');const n1=log.length===0;at(0,30,2);call('noteExplicitPlay()');const n2=log.length===0;at(5,59,2);call('noteExplicitPlay()');const n3=log.length===0;at(22,0,2);call('noteExplicitPlay()');return d1&&n1&&n2&&n3&&log.length===1;});
t('second dismissal: no second message',()=>{store['sleep.auto']='1';at(23,0);call('noteDismissed(true)');log.length=0;call('noteDismissed(true)');return log.length===0;});
t('dismiss outside window: nothing',()=>{store['sleep.auto']='1';at(12,0);call('noteDismissed(true)');return log.length===0&&!store['sleep.dismissedUntil'];});
t('dismissal absurdly far in future ignored',()=>{store['sleep.auto']='1';at(23,0);store['sleep.dismissedUntil']=''+(fakeNow+72*3600000);call('noteExplicitPlay()');return log.length===1;});
t('Off with nothing running: no dismissal, but the extension ends',()=>{store['sleep.auto']='1';store['sleep.extend']='1';at(23,0);ctx._expiredAt=fakeNow;ctx._expiredMinutes=10;call('noteDismissed(false)');return log.length===0&&!store['sleep.dismissedUntil']&&ctx._expiredAt===0;});
t('extend within 10 min, outside window',()=>{store['sleep.extend']='1';at(12,0);ctx._expiredAt=fakeNow;ctx._expiredMinutes=20;at(12,9);call('noteExplicitPlay()');return JSON.stringify(log)==='[["run",20,"extend"]]';});
t('extend after 11 min: no',()=>{store['sleep.extend']='1';at(12,0);ctx._expiredAt=fakeNow;ctx._expiredMinutes=20;at(12,11);call('noteExplicitPlay()');return log.length===0;});
t('extend off: no',()=>{at(12,0);ctx._expiredAt=fakeNow;ctx._expiredMinutes=20;at(12,5);call('noteExplicitPlay()');return log.length===0;});
t('extend beats window duration',()=>{store['sleep.extend']='1';store['sleep.auto']='1';store['sleep.autoMinutes']='45';at(23,0);ctx._expiredAt=fakeNow;ctx._expiredMinutes=15;at(23,5);call('noteExplicitPlay()');return JSON.stringify(log)==='[["run",15,"extend"]]';});
t('autoMinutes falls back to last player duration',()=>{store['player.sleepMinutes']='45';return call('autoMinutes()')===45&&(store['sleep.autoMinutes']='20',call('autoMinutes()')===20);});
t('DST-ish: windowEnd local time across Oct 25 2026 changeover',()=>{fakeNow=new Date(2026,9,24,23,0,0).getTime();const e=call('windowEnd(new Date())');return e.getHours()===6&&e.getDate()===25;});
// (417) "On again"
t('417 resume while playing in window: starts now, dismissal gone',()=>{store['sleep.auto']='1';at(23,0);call('noteDismissed(true)');log.length=0;ctx.controller.playing=true;const r=call('resumeAuto()');return r===true&&JSON.stringify(log)==='[["run",30,"window"]]'&&store['sleep.dismissedUntil']==='0';});
t('417 resume while paused: no start, next play starts',()=>{store['sleep.auto']='1';at(23,0);call('noteDismissed(true)');log.length=0;const r=call('resumeAuto()');const none=log.length===0;call('noteExplicitPlay()');return r===false&&none&&JSON.stringify(log)==='[["run",30,"window"]]';});
t('417 resume with End of episode on: no start',()=>{store['sleep.auto']='1';at(23,0);call('noteDismissed(true)');log.length=0;ctx.controller.playing=true;ctx.controller.stopAtEnd=true;return call('resumeAuto()')===false&&log.length===0&&store['sleep.dismissedUntil']==='0';});
t('417 canResumeAuto: only dismissed, auto on, nothing running',()=>{store['sleep.auto']='1';at(23,0);call('noteDismissed(true)');const d=call('_dismissedUntil()');const a=call('canResumeAuto('+d+')');ctx.active=true;const b=call('canResumeAuto('+d+')');ctx.active=false;ctx.controller.stopAtEnd=true;const c=call('canResumeAuto('+d+')');ctx.controller.stopAtEnd=false;const e=call('canResumeAuto(0)');store['sleep.auto']='0';const f=call('canResumeAuto('+d+')');return a&&!b&&!c&&!e&&!f;});
t('417 resume over midnight (dismissed at 23:00, resumed 01:00 playing)',()=>{store['sleep.auto']='1';at(23,0);call('noteDismissed(true)');log.length=0;at(1,0,2);ctx.controller.playing=true;return call('resumeAuto()')===true&&log.length===1;});
// QML of Qt 5.6 (QtQuick 2.6) has no ES6: let / const / arrow functions / template strings
const path=require('path');
function walk(d){ return fs.readdirSync(d,{withFileTypes:true}).flatMap(e=>e.isDirectory()?walk(path.join(d,e.name)):[path.join(d,e.name)]); }
let es6=0;
for (const f of walk('qml').filter(f=>f.endsWith('.qml'))) {
  fs.readFileSync(f,'utf8').split('\n').forEach((line,i)=>{
    const code=line.replace(/\/\/.*$/,'').replace(/"(?:[^"\\]|\\.)*"/g,'""');
    if (/(^|[^\w.])(let|const)\s+\w+\s*=/.test(code) || /=>/.test(code) || /`/.test(code)) { console.log('ES6? '+f+':'+(i+1)+': '+line.trim()); es6++; }
  });
}
console.log((es6===0?'OK  ':'FAIL')+' no ES6 syntax in qml/');
