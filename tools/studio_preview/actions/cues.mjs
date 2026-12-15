import fs from 'node:fs'
import {open,path,T,V,rot} from './glb.mjs'
const [rows,_,regions]=JSON.parse(fs.readFileSync(path+'actions149.json'))
const scale={worker:1.015,fire:.96,thief:.985,combat:.945,swimmer:.96,bomber:.985}
const units=32*1.4,alt=53*Math.PI/180
const bounds={},views={},totals={}
let clips=0,directions=0,frames=0
const add=(b,x,y)=>{b[0]=Math.min(x,b[0]);b[1]=Math.min(y,b[1]);b[2]=Math.max(x,b[2]);b[3]=Math.max(y,b[3])}
const empty=()=>[1e6,1e6,-1e6,-1e6]
const mid=(b,i)=>(b[i]+b[i+2])/2
const med=v=>v.sort((a,b)=>a-b)[Math.floor(v.length/2)]
for(const k of Object.keys(rows)){
 const rig=open('actions/out/'+k+'.glb')
 const samples=[]
 for(const [i,o] of rig.doc.nodes.entries()){
  if(o.name.startsWith('Sash pin '))samples.push({o:rig.all[i],pts:[V(.05),V(-.05),V(0,.035),V(0,-.035)]})
  if(o.mesh===undefined||(o.skin!==undefined&&o.extras?.kit==='Bandana'))continue
  const pts=[]
  for(const p of rig.doc.meshes[o.mesh].primitives){
   const a=rig.read(p.attributes.POSITION)
   for(let j=0;j<a.length;j+=3*Math.max(1,Math.floor(a.length/220)))pts.push(V().fromArray(a,j))
  }
  samples.push({o:rig.all[i],pts})
 }
 const q=new T.Vector3(),frameset={}
 let clipping=false
 function axes(name,u){
  clipping=name==='Steal'
  rig.reset();rig.clips[name].set(u);rig.world.updateMatrixWorld(true)
 }
 function each(fn){
  for(const {o,pts} of samples){
   if(!o.matrixWorld.determinant())continue
   for(const v of pts){q.copy(v).applyMatrix4(o.matrixWorld);if(!clipping||q.y>=-.005)fn(q)}
  }
 }
 bounds[k]={};views[k]={}
 for(const name of Object.keys(rig.clips).slice(2)){
  const tag=name.toLowerCase()
  clips++
  const range=new T.Box3()
  for(let i=0;i<=36;i++){
   axes(name,i/36)
   each(p=>range.expandByPoint(p))
  }
  const arr=[...range.min.toArray(),...range.max.toArray()].map(v=>+v.toFixed(4))
  if(arr.some(v=>!isFinite(v)||Math.abs(v)>3))throw Error(k+' '+name+arr)
  bounds[k][name]=arr
  const valid=Object.keys(rows[k]).filter(d=>rows[k][d][tag]).map(Number)
  views[k][tag]=valid
  for(const d of valid){
   directions++
   const r=rows[k][d][tag]
   if(tag==='blink')continue
   const a=(4-d)*Math.PI/4,C=Math.cos(a),S=Math.sin(a)
   let prior=0,all=[],dx=[],dy=[],b=empty()
   for(let [id,ms,layers] of r.seq){
    frames++
    const orig=empty(),model=empty()
    for(let [s,x,y] of layers){
     const [u,v,w,h]=regions[s]
     const l=d>4?1-x-w:x
     add(orig,l,y);add(orig,l+w,y+h)
    }
    axes(name,(ms+prior)/2000/r.dur*1000)
    each(({x,y,z})=>add(model,(C*x+S*z)*units*scale[k],5.12+(C*z-S*x-y/Math.tan(alt))*units*scale[k]))
    prior=ms
    if(orig[0]<orig[2]){
     add(b,orig[0],orig[1]);add(b,orig[2],orig[3])
     if(model[0]<model[2]){dx.push(mid(orig,0)-mid(model,0));dy.push(mid(orig,1)-mid(model,1))}
    }
    if(model[0]<model[2])all.push(model)
   }
   // Keep the entire drifting cloud in frame even after the reference ends.
   if(name.startsWith('Death')){
    for(let j=20;j<=40;j++){
     const model=empty()
     axes(name,j/40)
     each(({x,y,z})=>add(model,(C*x+S*z)*units*scale[k],5.12+(C*z-S*x-y/Math.tan(alt))*units*scale[k]))
     if(model[0]<model[2])all.push(model)
    }
   }
   r.align=[dx,dy].map(v=>v.length?+med(v).toFixed(2):0)
   for(const model of all)for(let [x,y] of [[0,0],r.align]){
    add(b,model[0]+x,model[1]+y);add(b,model[2]+x,model[3]+y)
   }
   r.span=[0,1].map(i=>Math.ceil(1.125*(b[i+2]-b[i])+3))
   r.center=[0,1].map(i=>+mid(b,i).toFixed(2))
   delete r.asset;delete r.field;delete r.locks;delete r.fit
  }
 }
 totals[k]=Object.keys(bounds[k]).length
}
console.log({clips,directions,frames,totals})
fs.writeFileSync('actions/moves.json',JSON.stringify({bounds,views,rows,regions}))
fs.copyFileSync(path+'atlas143.png','actions/sprites.png')
