import {T,V,Q,rot,sub,sum,smooth,ease,clamp} from './glb.mjs'
// Grab the lower hem on the right cheek. Keep this very same bit of fabric
// between the middle fingers until the bandana is back over the eyes.
const seam=V(-.163,.579,.163)
const center=V(.003,.009,.007)
export function pinch(wrist){return wrist.localToWorld(center.clone())}
export function slapArm(m,t,rest){
 const face=m.Move_face,grip=face.localToWorld(seam.clone())
 const anchor=m['Shoulder right'].getWorldPosition(V())
 const lift=ease(t,0,.145,.87,1),curl=ease(t,.109,.161,.843,.916)
 const pull=ease(t,.161,.359,.668,.843)
 const cross=ease(t,.401,.534,.591,.73)
 const cock=ease(t,.243,.39,.403,.483)
 const sweep=smooth(.38,.555,t)
 const target=grip.clone().lerp(sum(anchor,V(-.139-.053*cock+.218*cross,-.022+.008*cross,.124-.069*cock+.075*cross+.07*Math.sin(sweep*Math.PI))),pull)
 // Lead with the hand, away from the cheek before it lowers.
 const clear=Math.sin(pull*Math.PI)
 target.add(V(-.080*clear,.041*clear,.055*clear).applyQuaternion(face.getWorldQuaternion(Q())))
 const orient=rot(-42*lift+53*pull,23*lift-48*cock+47*cross,-24*lift+55*pull-40*cross)
 rest.lerp(target.sub(center.clone().applyQuaternion(orient)),lift)
 return {orient,close:.12+.81*curl,pole:V(-1,-.51,-.35)}
}
export function sash(rig){
 const {doc,ids,ns,make,add}=rig
 const face=ns.Move_face
 const N=4
 const centers=Array.from({length:N+1},(_,i)=>seam.clone().lerp(V(.156,.68,.012),i/N))
 const pins=centers.map((p,i)=>{
  const o=make('Sash pin '+i,null,'Move_face'),node=doc.nodes[ids[o.name]]
  node.translation=p.toArray();o.base.p.copy(p);o.position.copy(p)
  delete node.scale;o.base.s.setScalar(1);o.scale.setScalar(1)
  return o
 })
 const skin=doc.skins.push({joints:pins.map(o=>ids[o.name]),inverseBindMatrices:add(centers.flatMap(p=>new T.Matrix4().makeTranslation(-p.x,-p.y,-p.z).toArray()),'MAT4')})-1
 // The entire worn band deforms. Bind both trims to the same five cross
 // sections so the stitching follows the folds, even seen from behind.
 for(const name of ['Tied mask','Folded top','Hem']){
  const idx=ids[name],node=doc.nodes[idx],parent=doc.nodes[ids.Move_face]
  parent.children=parent.children.filter(j=>j!==idx)
  doc.scenes[doc.scene||0].nodes.push(idx);node.skin=skin
  rig.world.add(ns[name])
  for(const p of doc.meshes[node.mesh].primitives){
   const pos=rig.read(p.attributes.POSITION),joints=[],weights=[]
   for(let i=0;i<pos.length;i+=3){
    const u=N*clamp((pos[i]-seam.x)/.319),j=Math.floor(u),a=u-j
    joints.push(j,a?j+1:0,0,0);weights.push(1-a,a,0,0)
   }
   p.attributes.JOINTS_0=add(joints,'VEC4',5123,34962)
   p.attributes.WEIGHTS_0=add(weights,'VEC4',5126,34962)
  }
 }
 const tails=['Knot','Fold','Move_Long_tie','Move_Short_tie'].map(s=>ns[s])
 return function swing(wrist,t){
  const peel=ease(t,.161,.36,.668,.843)
  if(!peel)return
  const grip=face.worldToLocal(pinch(wrist))
  const q=face.getWorldQuaternion(Q()).invert()
  let p=grip.clone()
  for(let i=0;i<=N;i++){
   const u=i/N,delay=.079*u
   const lash=smooth(.372+delay,.514+delay*.66,t)
   const recover=smooth(.574+delay,.695+delay,t)
   const yaw=159-165*lash+33*recover
   const roll=-16+16*lash-39*recover+10*Math.sin(u*5-12*t)
   const turn=q.clone().multiply(rot(0,-yaw,roll)).multiply(rot(-17+39*u+22*lash))
   if(i>0)p.add(V(.119,0,0).applyQuaternion(turn))
   const pin=pins[i],fold=ease(t,.161+u*.043,.337+u*.043,.669-u*.023,.843-u*.043)
   const d=sub(grip,seam)
   pin.position.copy(centers[i]).add(d).lerp(p,fold)
   // Pull the band forward over the mandibles, then fold it onto itself.
   const clear=Math.sin(Math.PI*fold)
   const front=Math.min(1,4*u)
   pin.position.z+=clear*(.119+.155*u)*front
   pin.position.y+=clear*.085*front
   pin.position.x+=clear*.058*u
   pin.quaternion.slerp(turn,fold)
   pin.scale.set(1+.31*fold,1-(.72-.22*u)*fold,1-.92*smooth(0,.665,fold))
  }
  // The two real knotted tails continue past the folded edge. Their tips
  // lag the hand through contact and curl back on the recovery.
  const end=pins[N]
  for(const [j,o] of tails.entries()){
   const q=end.quaternion.clone()
   if(j>=2)q.multiply(rot((j===2?24:-18)*peel,peel*(j===2?4:-9),peel*13*Math.sin(21*t+j)))
   o.scale.set(1-.14*peel,1-.31*peel,1-.53*peel)
   o.quaternion.copy(q)
   o.position.copy(end.position).sub(centers[N].clone().multiply(o.scale).applyQuaternion(q))
  }
 }
}
