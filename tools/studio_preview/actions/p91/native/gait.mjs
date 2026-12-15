import assert from 'node:assert/strict'
import {T,V,Q,rot,aim,sub} from '../../glb.mjs'
const tau=2*Math.PI,wrap=t=>t-Math.floor(t)
const xyz=o=>o.getWorldPosition(V())
const roles={
 // scale, step height, loaded part of a stride, toe roll, rear lane
 worker:[1.015,.079,.341,22,.045], fire:[.96,.077,.33,19,.046],
 swimmer:[.96,.072,.318,12,.030], bomber:[.985,.066,.328,18,.038],
 combat:[.885,.064,.345,14,.062], thief:[.985,.061,.334,23,.041]
}
// Recover the lower hinge from the bind-pose leg, then solve the three
// sections as a chain with the animated hip and the planted foot fixed.
function leg(r,role,key) {
 const [size,height,stance,roll,lane]=roles[role]
 const stride=1.2/(1.4*size), mid=key.startsWith('mid'),s=key.endsWith('left')?1:-1
 const hip=r.ns['Move_leg_'+key],knee=r.ns['Knee_'+key],heel=r.ns['Ankle_'+key],pad=r.ns[hip.name+'_pad']
 const foot=pad.children[0],bind=pad.rest.clone(),P=xyz(hip),K0=xyz(knee),E0=xyz(heel)
 const skin=r.doc.skins.find(a=>a.joints.includes(r.ids[hip.name]))
 const local=hip.rest.clone().multiply(new T.Matrix4().fromArray(r.read(skin.inverseBindMatrices),16))
 const points=name=>{
  const n=r.doc.nodes[r.ids[name]]
  return r.doc.meshes[n.mesh].primitives.flatMap(p=>{
   const a=r.read(p.attributes.POSITION)
   return Array.from({length:a.length/3},(_,i)=>V().fromArray(a,i*3))
  })
 }
 const bottom=points(foot.name).map(v=>v.applyMatrix4(foot.rest).sub(E0))
 const end=(part,up)=>{
  const pts=points('Body_'+part+'_'+key)
  const top=Math.max(...pts.map(v=>up*v.y))
  const zone=pts.filter(v=>top-up*v.y<.020)
  return zone.reduce((a,b)=>a.add(b),V()).divideScalar(zone.length)
 }
 const J0=end('Leg',-1).lerp(end('Tarsus',1),.5).applyMatrix4(local)
 const lengths=[P.distanceTo(K0),K0.distanceTo(J0),J0.distanceTo(E0)]
 const reach=lengths.reduce((a,b)=>a+b)
 const home=E0.clone().add(V(s*(mid?-.24:.82)*lane,0,mid?.035:-.036))
 const reachTo=(a,b,len)=>a.sub(b).setLength(len).add(b)
 return {hip,knee,heel,pad,pose(t){
  const u=wrap(t+stance/2)
  const w=Math.max(0,(u-stance)/(1-stance))
  const h=Math.sin(Math.PI*w),lift=h*h*(1+.23*Math.sin(tau*w))
  // Constant backward speed throughout contact. Recover only after toe-off,
  // with a quick pickup and gentle landing under the next weight transfer.
  const f=w*w*(3-2*w)
  const angle=roll*h*h*Math.sin(tau*w+.35)
  const q=rot(angle)
  const E=home.clone()
  E.z+=stride*(stance*.5-u+f)
  E.x+=s*lift*(mid?-.014:.018)
  let low=Infinity
  for(const d of bottom)low=Math.min(low,d.y*Math.cos(angle*Math.PI/180)-d.z*Math.sin(angle*Math.PI/180))
  E.y=.00045+height*(lift+Math.max(0,h**1.46-h*h)*(1-Math.min(1,h*h*6)))-low
  const mat=new T.Matrix4().makeRotationFromQuaternion(q).multiply(bind)
  mat.setPosition(V().setFromMatrixPosition(bind).sub(E0).applyQuaternion(q).add(E))
  mat.premultiply(pad.parent.matrixWorld.clone().invert()).decompose(pad.position,pad.quaternion,pad.scale)
  const H=xyz(hip),dh=sub(H,P),de=sub(E,E0)
  const K=K0.clone().addScaledVector(dh,.77).addScaledVector(de,.23).add(V(.013*s,.019,mid?.012:.004).multiplyScalar(lift))
  const J=J0.clone().addScaledVector(dh,.26).addScaledVector(de,.74).add(V(.014*s,-.008,-.010).multiplyScalar(lift))
  if(role==="combat"){K.z+=mid?.047:-.047;J.z+=mid?.030:-.030;}
  const stretch=1+Math.log1p(Math.exp((H.distanceTo(E)/reach-.982)*70))/69
  const [a,b,c]=lengths.map(v=>v*stretch)
  for(let i=0;i<42;i++){
   reachTo(J,E,c);reachTo(K,J,b);reachTo(K,H,a);reachTo(J,K,b)
  }
  const q1=aim(sub(K0,P),sub(K,H)),q2=aim(sub(J0,K0),sub(J,K))
  hip.quaternion.copy(hip.parent.getWorldQuaternion(Q()).invert().multiply(q1))
  knee.position.copy(sub(K,H).applyQuaternion(q1.clone().invert()))
  knee.quaternion.copy(q1.clone().invert().multiply(q2))
  heel.position.copy(E)
  heel.quaternion.copy(aim(sub(J0,E0),sub(J,E)))
 }}
}
export function syncFootfalls(r,role,append) {
 const g=r.doc,adjusted=new Set(),beats=role==='bomber'?2:1,N=144*beats
 r.reset();r.world.updateMatrixWorld(true)
 const legs=['mid_left','rear_right','mid_right','rear_left'].map(k=>leg(r,role,k))
 const nodes=new Set(legs.flatMap(({hip,knee,heel,pad})=>[hip,knee,heel,pad]))
 // Keep each ant's existing arm/leg phase. Stagger each diagonal pair so
 // the next pad takes weight before the previous one rolls off the floor.
 let re=0,im=0
 for(let j=0;j<96;j++){
  r.clips.Walk.set(j/96)
  const z=legs[0].heel.position.z,t=tau*beats*j/96
  re+=z*Math.cos(t);im-=z*Math.sin(t)
 }
 const center=.25-Math.atan2(im,re)/tau
 for(const clip of g.animations.filter(c=>['Walk','CarryWalk'].includes(c.name))){
  const move=r.clips[clip.name],dur=move.length
  const input=append(Float32Array.from({length:N+1},(_,j)=>dur*j/N),{componentType:5126,count:N+1,type:'SCALAR',min:[0],max:[dur]})
  const chans=clip.channels.filter(c=>nodes.has(r.all[c.target.node])&&c.target.path!=='scale')
  const tracks=chans.map(c=>{
   const q=c.target.path==='rotation',v=r.all[c.target.node][q?'quaternion':'position']
   const L=q?4:3,sam=clip.samplers[c.sampler]
   assert(!adjusted.has(sam));adjusted.add(sam)
   return {v,L,sam,keys:new Float32Array((N+1)*L)}
  })
  r.reset()
  for(let j=0;j<N;j++){
   move.set(j/N);r.world.updateMatrixWorld(true)
   for(let i=0;i<4;i++){
    const l=legs[i]
    l.hip.position.copy(l.hip.base.p)
    l.pose(j*beats/N-center-(i>=2?.5:0)+(i%2?.147:-.076))
   }
   for(const {v,L,keys} of tracks)v.toArray(keys,j*L)
  }
  for(const {sam,L,keys} of tracks){
   keys.set(keys.subarray(0,L),N*L)
   sam.input=input;sam.output=append(keys,{componentType:5126,count:N+1,type:L===4?'VEC4':'VEC3'})
  }
 }
 r.reset()
 return adjusted
}
