import {open,T,V} from '../glb.mjs'
import assert from 'node:assert/strict'
let checks=0,samples=0,other=0,deep=0,drift=Infinity
for (const ant of ['worker','swimmer','fire','thief','combat','bomber']) {
 const old=open('rig/r910/'+ant+'.glb')
 for(const level of ['studio',0,1]){
 const g=open(level==='studio'?'actions/out/'+ant+'.glb':'actions/p91/native/exports/ant_'+ant+'_lod'+level+'.glb')
 const groups=label=>g.all.filter(o=>o.name.startsWith(label))
 const pieces=groups('Remains '),powder=groups('Powder '),steam=groups('smoke roll'),flame=groups('Fire tongue')
 assert.equal(pieces.length,16);assert.equal(powder.length,16)
 for(const anim of g.doc.animations){
 const name=anim.name
 assert.equal(g.clips[name].length,old.clips[name].length)
 if(!/^Death[1234]$/.test(name)){
  if(level!=='studio')continue
  if((ant==='thief'&&['Steal','IdleLookout'].includes(name))||(ant==='combat'&&name==='Attack')||['StartFire','PlantBomb','Shovel','ShovelWater','BridgeDemolishLand','BridgeDemolishWater'].includes(name))continue
  const prev=old.doc.animations.find(c=>c.name===name)
  assert.equal(prev.channels.length,anim.channels.length)
  for(let j=0;j<anim.channels.length;j++){
   const a=prev.channels[j],b=anim.channels[j]
   assert.equal(g.doc.nodes[b.target.node].name,old.doc.nodes[a.target.node].name)
   assert.equal(a.target.path,b.target.path)
   for(const k of ['input','output'])assert.deepEqual(g.read(anim.samplers[b.sampler][k]),old.read(prev.samplers[a.sampler][k]))
  }
  other++
  continue
 }
 checks++
 g.reset()
 const phase={},visible=(parts)=>parts.filter(o=>o.scale.length()>.065).length
 for(let j=0;j<=100;j++){
  g.clips[name].set(j/100);g.world.updateMatrixWorld(true);samples++
  const note=ant+' '+level+' '+name+' '+j
  if(j===0||j===100)assert.equal(visible([...pieces,...powder,...steam,...flame]),0,note)
  if(name==='Death4'){
   if(j===18)assert(visible(flame)>=4,note)
   if(j===56)assert.equal(visible(steam),8,note)
   if(j===85)assert(visible(steam)>=3,note)
   assert(!visible(pieces),note)
  }else{
   if(j>=34&&j<=51)assert.equal(visible(pieces),16,note)
   if(j===40||j===61)phase[j]=pieces.map(o=>o.position.clone())
   if(j===73||j===90)phase[j]=powder.reduce((sum,o)=>sum+o.position.x,0)/powder.length
   if(j>=73&&j<=89)assert(visible(powder)>=14,note)
   if(j===82)assert.equal(visible(pieces),0,note)
  }
 }
 if(name!=='Death4'){
  assert(phase[40].filter((p,i)=>p.distanceTo(phase[61][i])>.06).length>=12,ant+name)
  drift=Math.min(drift,phase[90]-phase[73])
 }
 }
 }
}
assert.equal(checks,72);assert.equal(other,94);assert(drift>.23)
console.log({checks,samples,other,drift})
