import fs from 'node:fs'
import assert from 'node:assert/strict'
import {AnimationMixer, LoopOnce} from 'three'
import {GLTFLoader} from 'three/examples/jsm/loaders/GLTFLoader.js'
globalThis.self = globalThis
// Only geometry and animation are needed for this headless check.
globalThis.createImageBitmap = async () => ({width:1,height:1,close(){}})
const bytes=fs.readFileSync('sculpt/actions/p91/native/exports/hyper_choc_eatable.glb')
const {scene,animations}=await new GLTFLoader().parseAsync(Uint8Array.from(bytes).buffer,'')
const clip=animations.find(c=>c.name==='Demo_Eat_Unwrap')
assert.equal(clip.duration,6)
const mixer=new AnimationMixer(scene)
const action=mixer.clipAction(clip)
action.setLoop(LoopOnce,1)
action.clampWhenFinished=true
action.play()
const chunks=scene.children.filter(c=>c.name.startsWith('Chunk_'))
assert.equal(chunks.length,12)
for(const t of [0,3,6,2.5,1,5.5,0]){
 action.paused=false
 mixer.setTime(t)
 const remaining=chunks.filter(c=>c.scale.x>0).length
 assert.equal(remaining,12-Math.floor(t/.48))
 let count=0
 scene.getObjectByName('Wrapper_Shell').traverse(o=>{
  if(!o.isMesh)return
  count++
  assert.equal(o.morphTargetInfluences.length,24)
  if(t>0)assert(Math.abs(o.morphTargetInfluences[t*4-1]-1)<1e-5)
  else assert(o.morphTargetInfluences.every(x=>x===0))
 })
 assert.equal(count,2)
 console.log(t,remaining)
}
