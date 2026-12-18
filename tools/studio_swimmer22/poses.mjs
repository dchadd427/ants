import fs from 'node:fs'
import * as T from 'three'
import {GLTFLoader} from 'three/examples/jsm/loaders/GLTFLoader.js'
import v from 'gltf-validator'
globalThis.self=globalThis
const raw=fs.readFileSync(process.argv[2]),j=JSON.parse(raw.toString('utf8',20,20+raw.readUInt32LE(12)))
const q=(await v.validateBytes(raw,{maxIssues:50})).issues
if(q.numErrors+q.numWarnings)throw Error(JSON.stringify(q))
console.log(q.numErrors,q.numWarnings,q.messages.filter(m=>m.severity<2).slice(0,4))
j.materials=j.materials.map(()=>({}))
raw.fill(32,20,20+raw.readUInt32LE(12));raw.write(JSON.stringify(j),20)
const {scene,animations,parser}=await new GLTFLoader().parseAsync(raw.buffer.slice(raw.byteOffset,raw.byteOffset+raw.length),'')
const objects=[],vec=new T.Vector3()
scene.updateMatrixWorld(true)
let min=Infinity,body,pack
scene.traverse(o=>{
 if(!o.isMesh)return
 const {meshes:id,primitives:p}=parser.associations.get(o)
 if(id===4)body=o
 if(id===7)pack=o
 if(([8,9,20,21,16,18,28,30].includes(id)&&p===0)||(id===32&&p<2))objects.push({o,id,p})
 for(let i=0;i<o.geometry.attributes.position.count;i++)min=Math.min(min,o.getVertexPosition(i,vec).applyMatrix4(o.matrixWorld).y)
})
console.log('minY',min)
if(Math.abs(min)>1e-7||animations.length!==26)throw Error('Ground or clip count changed')
const mix=new T.AnimationMixer(scene),M=new T.Matrix4(),meta=[],fd=fs.openSync('swimmer22/poses.bin','w')
function record(name,t){
 scene.updateMatrixWorld(true)
 M.copy(body.matrixWorld).invert()
 meta.push([name,t,...pack.morphTargetInfluences,...body.matrixWorld.elements])
 for(const {o} of objects){
 let a=new Float32Array(3*o.geometry.attributes.position.count)
 for(let i=0;i<a.length/3;i++)o.getVertexPosition(i,vec).applyMatrix4(o.matrixWorld).applyMatrix4(M).toArray(a,3*i)
 fs.writeSync(fd,a)
 }
}
record('Rest',0)
for(const clip of animations){
 mix.stopAllAction();const action=mix.clipAction(clip);action.clampWhenFinished=true;action.setLoop(T.LoopOnce,1).play()
 const steps=Math.max(20,Math.ceil(clip.duration*60)),times=new Set(clip.tracks.flatMap(t=>Array.from(t.times)))
 for(let i=0;i<=steps;i++)times.add(clip.duration*i/steps)
 for(const t of [...times].sort((a,b)=>a-b)){mix.setTime(t);record(clip.name,t)}
}
fs.closeSync(fd)
fs.writeFileSync('swimmer22/poses.json',JSON.stringify([objects.map(({id,p})=>[id,p]),meta]))
console.log(meta.length)
