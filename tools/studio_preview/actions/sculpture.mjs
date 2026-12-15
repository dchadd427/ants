// Small, indexed solids with color baked into the surface. One draw per bone.
import {T,V,Q,clamp} from './glb.mjs'
export const pigment=h=>new T.Color(h)
export const mix=(a,b,x)=>pigment(a).lerp(pigment(b),clamp(x))
export const tau=Math.PI*2
export function rng(n){
 let h=(n*11311+937)>>>0
 return ()=>{h=(Math.imul(1664525,h)+1013904223)>>>0;return h/4294967296}
}
export function sculpture(rig){
 const p=[],colors=[],indices=[]
 function vertex(at,c){
  const k=p.length/3
  p.push(at.x,at.y,at.z)
  const {r,g,b}=pigment(c)
  colors.push(r,g,b)
  return k
 }
 function bands(n,m,point){
  let prior=[]
  for(let j=0;j<=m;j++){
   const ring=[],cnt=(j===0||j===m)?1:n
   for(let i=0;i<cnt;i++)ring.push(point(j/m,tau*i/n,j))
   if(j)for(let i=0;i<n;i++){
    const a=prior[i%prior.length],b=prior[(i+1)%prior.length],c=ring[i%cnt],d=ring[(i+1)%cnt]
    if(a!==b)indices.push(a,b,c)
    if(c!==d)indices.push(b,d,c)
   }
   prior=ring
  }
 }
 function orb(o,s,color,segments=12,rings=8,wobble=null,q=Q()){
  if(typeof s==='number')s=V(s,s,s)
  bands(segments,rings,(v,a)=>{
   const y=-Math.cos(v*Math.PI),r=Math.sin(v*Math.PI)
   const n=V(r*Math.cos(a),y,-r*Math.sin(a))
   const x=n.clone()
   if(wobble)wobble(x,n)
   x.multiply(s).applyQuaternion(q).add(o)
   return vertex(x,typeof color==='function'?color(n,x):color)
  })
 }
 function sweep(curve,rad,color,n=9,m=14){
  const c=new T.CatmullRomCurve3(curve),basis=c.computeFrenetFrames(m,false)
  bands(n,m,(t,a,j)=>{
   const r=(j===0||j===m)?0:typeof rad==='function'?rad(t,a):rad
   const v=c.getPointAt(t).addScaledVector(basis.normals[j],r*Math.cos(a)).addScaledVector(basis.binormals[j],r*Math.sin(a))
   return vertex(v,typeof color==='function'?color(t,a,v):color)
  })
 }
 function finish(mat){
  const g=new T.BufferGeometry()
  g.setAttribute('position',new T.Float32BufferAttribute(p,3));g.setIndex(indices);g.computeVertexNormals()
  const normal=g.attributes.normal
  for(let i=0;i<normal.count;i++)if(V().fromBufferAttribute(normal,i).lengthSq()<.9)normal.setXYZ(i,0,1,0)
  const prim=rig.part(g,mat)
  prim.attributes.COLOR_0=rig.add(colors,'VEC3')
  return {prim,points:p}
 }
 return {sweep,orb,finish}
}
