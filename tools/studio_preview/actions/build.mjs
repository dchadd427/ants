import {upright} from './posture.mjs'
import {neck} from './neck.mjs'
import {exposedHead} from './exposed.mjs'
import fs from 'node:fs'
import {open,path} from './glb.mjs'
import {animator} from './body.mjs'
import {effects} from './props.mjs'
const records=JSON.parse(fs.readFileSync(path+'actions149.json'))[0]
for(const k of process.argv.slice(2)){
 const rig=open('rig/out/'+k+'.glb'),src=open(path+'playable160/ant_'+k+'.glb'),donor=open(path+'ant_'+k+'_lod0.glb')
 const feeler=rig.doc.materials.find(m=>m.name==='Auburn feelers')
 if(feeler){
  feeler.pbrMetallicRoughness.baseColorFactor=[.046,.024,.015,1]
  feeler.pbrMetallicRoughness.roughnessFactor=.37
 }
 if(k==='thief')exposedHead(rig)
 if(k==='combat')neck(rig)
 const fx=effects(k,rig,donor),pose=animator(k,rig,src,donor,fx)
 for(const [name,clip] of Object.entries(src.clips)){
  const row=records[k][4][name.toLowerCase()]
  if(!row)throw Error('No timing '+k+'/'+name)
  const sec=row.dur/1000,frames=name==='Drown'?Math.round(sec*100):k==='thief'&&name==='Attack'?72:Math.max(12,Math.round(sec*40))
  const times=Array.from({length:frames+1},(_,i)=>i*sec/frames)
  rig.bake(name,times,t=>pose({name},t))
 }
 if(k==='combat')upright(rig)
 const file='actions/out/'+k+'.glb'
 rig.write(file)
 console.log(k,rig.doc.animations.length,rig.doc.nodes.length,fs.statSync(file).size)
}
