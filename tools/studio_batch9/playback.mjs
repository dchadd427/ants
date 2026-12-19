import fs from 'node:fs'
import assert from 'node:assert/strict'
import {AnimationMixer, LoopOnce, Box3} from 'three'
import {GLTFLoader} from 'three/examples/jsm/loaders/GLTFLoader.js'
globalThis.self=globalThis
globalThis.createImageBitmap=async()=>({width:1,height:1,close(){}})
for(const id of ['jelo_s1','jelo_s2','jelo_s3','popsicle','waffle_cone','pizza_eatable','corndog_eatable']){
 const data=fs.readFileSync('sculpt/actions/p91/native/exports/hyper_'+id+'.glb')
 const {scene,animations}=await new GLTFLoader().parseAsync(Uint8Array.from(data).buffer,'')
 const eat=id.endsWith('eatable'), idle=id.startsWith('jelo')
 const clip=animations[0]
 assert.equal(clip.name,idle?'Idle':eat?'Demo_Eat':'Demo_Melt_Decay')
 assert.equal(clip.duration,idle?3:6)
 const mixer=new AnimationMixer(scene), action=mixer.clipAction(clip)
 action.setLoop(LoopOnce,1);action.clampWhenFinished=true;action.play()
 const ground=new Box3().setFromObject(scene,true).min.y
 assert.equal(ground,0)
 for(const t of [0,clip.duration/2,clip.duration,2.5,1,0,...(eat?Array.from({length:10},(_,i)=>i*.6+.3):[])]){
  action.paused=false;mixer.setTime(t)
  if(eat){
   const chunks=scene.children.filter(o=>o.name.startsWith('Chunk_'))
   assert.equal(chunks.length,10)
   chunks.forEach((o,i)=>{
    assert.equal(o.name,'Chunk_'+String(i+1).padStart(2,'0'))
    assert.equal(o.scale.x,Number(i>=Math.floor(t/.6)))
   })
   if(id.startsWith('corn'))assert.equal(scene.getObjectByName('NonEdible_Core').scale.x,1)
  }else{
   scene.traverse(o=>{
    if(!o.isMesh)return
    const w=o.morphTargetInfluences
    assert.equal(w.length,idle?8:2)
    if(!t||idle&&t===3)assert(w.every(x=>Math.abs(x)<1e-6))
    if(!idle&&t===6)assert(w.every(x=>x===1))
   })
  }
 }
 console.log(id,ground.toFixed(4),clip.name,clip.duration,'OK')
}
