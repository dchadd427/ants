import fs from 'node:fs'
import assert from 'node:assert/strict'
import {open,V} from '../glb.mjs'
const {bounds,views,rows}=JSON.parse(fs.readFileSync('actions/moves.json'))
let actions=0,keys=0,frames=0,viewsTested=0
for(const k of Object.keys(bounds)){
 const old=open('rig/r84/'+k+'.glb'),cur=open('actions/out/'+k+'.glb')
 const a=cur.doc.animations
 assert.deepEqual(a.slice(0,2).map(c=>c.channels),old.doc.animations.map(c=>c.channels))
 for(const [i,clip] of old.doc.animations.entries())for(const [j,s] of clip.samplers.entries())for(const id of ['input','output'])assert.deepEqual(cur.read(a[i].samplers[j][id]),old.read(s[id]))
 const clips=Object.keys(cur.clips).slice(2)
 assert.deepEqual(clips.sort(),Object.keys(bounds[k]).sort())
 for(const name of clips){
  actions++
  const tag=name.toLowerCase(),src=cur.clips[name],t=a.find(x=>x.name===name)
  const times=cur.read(t.samplers[0].input)
  assert(Math.abs(src.length-rows[k][4][tag].dur/1000)<1e-5)
  assert(t.channels.length>8)
  if(name!=='Blink')for(const d of views[k][tag]){
   const r=rows[k][d][tag]
   assert(r.seq.length&&r.seq.at(-1)[1]===r.dur)
   assert(r.span.every(x=>x>0&&x<400))
   frames+=r.seq.length
   viewsTested++
  }
  let center
  for(const x of times){
   keys++
   cur.reset();src.set(x/src.length);cur.world.updateMatrixWorld()
   for(const o of cur.all){
    assert(o.matrixWorld.elements.every(Number.isFinite))
    if(/^Sash pin /.test(o.name)&&o.scale.x>0)assert(o.position.y>.04)
   }
   for(const part of ['Neck pivot','Abdomen pivot','Wrist left','Wrist right','Elbow left','Elbow right']){
    const p=cur.ns[part]
    assert(p.position.distanceTo(p.base.p)<.0001,k+' '+name+' '+part)
   }
   if(name.startsWith('Carry')){
    const hand=cur.ns['Wrist left'].getWorldPosition(V()),box=cur.ns.Lunchbox
    const contact=cur.ns['Wrist left'].worldToLocal(box.localToWorld(V(0,.698,0)))
    if(!center)center=contact.clone()
    assert(contact.distanceTo(center)<1e-5)
    assert(cur.ns['Carry curl 1'].scale.x===1)
    const b=cur.bounds('Lunchbox').applyMatrix4(box.matrixWorld)
    assert(b.min.y>.015,k+' '+name+' box '+b.min.y)
   }
   if(name==='Enter'&&x===src.length)assert(cur.ns['Articulated stance'].scale.x===0)
  }
 }
 console.log(k,clips.length,'new clips')
}
assert.equal(actions,115)
assert.equal(viewsTested,420)
console.log({actions,keys,frames,viewsTested})
