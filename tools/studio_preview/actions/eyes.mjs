import {T,V,Q,rot,smooth} from './glb.mjs'
export function eyelids(k,rig){
 const {ns,doc,mat,part,make}=rig
 if(k==='bomber'){
  // His opaque goggles completely hide his eyelids. A reflected glint
  // crosses the lenses in the same beat as the head movement.
  const glare=mat(0xc9ecff,.27,.11,.79,.46)
  const lights=[-1,1].map(side=>[side,make('Reflection '+side,[part(new T.SphereGeometry(1,16,10),glare)],'Move_face')])
  return shut=>{
   for(const [side,node] of lights){
    const x=shut*.07-.035
    node.scale.set(.016*shut,.005*shut,.003*shut)
    node.position.set(.02642+.096*side+x,.685+.011*shut,.289-.129*x*side-.009*shut)
    node.quaternion.copy(rot(-14,11*side,-30))
   }
  }
 }
 const ivory=Object.keys(ns).filter(s=>s.startsWith('Ivory'))
 const eyes=ivory.map(s=>rig.bounds(s))
 const jade=doc.materials.findIndex(m=>m.name==='Jade chitin')
 const dark=mat(0x093728,.02,.56)
 const lids=eyes.map((box,i)=>{
  const center=box.getCenter(V()),extent=box.getSize(V()).multiplyScalar(.5)
  const crease=new T.CatmullRomCurve3(Array.from({length:11},(_,j)=>{
   const x=(j-5)*.165
   return V(x*extent.x,(.17*x*x-.04)*extent.y,Math.sqrt(1-x*x)*extent.z+.001)
  }))
  const o=make('Closing lid '+i,[
   part(new T.SphereGeometry(1,24,16).scale(...extent.toArray()),jade<0?mat(0x085338):jade),
   part(new T.TubeGeometry(crease,24,.0031,6),dark)
  ],'Move_face')
  return [o,center]
 })
 return shut=>{
  const v=smooth(.1,.86,shut)
  for(const [o,center] of lids){
   o.position.copy(center)
   o.scale.setScalar(v*1.025)
   o.position.z-=.019*(1-v)
  }
 }
}
