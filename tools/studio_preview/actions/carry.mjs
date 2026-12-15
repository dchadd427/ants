import {T,Q,V,rot,aim,sub} from './glb.mjs'
// Build a wrap around the game handle in wrist space. Thumb and palm
// stay on the hand, with the contact curl replacing just three free fingers.
export function grip(k,rig){
 const m=rig.ns,big=k==='combat',w=m['Wrist left'],pivot=m.Move_wrist_left
 const size=({fire:.47,thief:.415,bomber:.43,swimmer:.448,combat:1})[k]||.44
 const local=V().setFromMatrixPosition(m['Elbow left'].rest).applyMatrix4(w.rest.clone().invert()).normalize()
 const basis=big?rot(-22).multiply(rot(0,31)):aim(V(0,0,-1),local).multiply(rot(-90))
 const desired=rot(0,90).multiply(basis.clone().invert())
 const center=big?V(.41875,.4134,.2318).add(pivot.base.p):V()
 const along=big?.060:.033
 const middle=center.clone().add(V(.002,-along,0).applyQuaternion(basis))
 const jade=rig.doc.materials.findIndex(m=>m.name==='Jade chitin')
 const curls=[0,1,2].map(j=>{
  const name='Knuckle left '+j
  const x=[49,-1,-50][j]*size/1000
  const root=m[name].base.p.clone().add(pivot.base.p)
  const gap=(big?.0115:.0101)+size*.018
  const pts=[root]
  for(let i=0;i<=9;i++){
   const a=-.77+i*.426
   const point=V(-x*(.92+.04*Math.cos(a)),Math.sin(a)*-gap,Math.cos(a)*gap)
   pts.push(point.applyQuaternion(basis).add(middle))
  }
  const tube=new T.TubeGeometry(new T.CatmullRomCurve3(pts),32,size*.019,14,false)
  const tip=new T.SphereGeometry(.0189*size,14,10).translate(...pts.at(-1).toArray())
  return rig.make('Carry curl '+j,[rig.part(tube,jade),rig.part(tip,jade)],'Wrist left')
 })
 return {desired,hold(phase,walking,box,attitude){
  for(let i=0;i<3;i++){
   m['Knuckle left '+i].scale.setScalar(0)
   curls[i].scale.setScalar(1)
  }
  const handle=w.localToWorld(middle.clone())
  const swing=walking?-Math.cos(phase-.32):.15*Math.sin(phase-.5)
  const angle=rot(-31*swing,0,walking?(big?6:k==='swimmer'?18:13)+2*Math.cos(phase*2):3.5).multiply(rot(0,114))
  if(attitude)angle.premultiply(attitude)
  const scale=big?.505:.427
  box.quaternion.copy(angle);box.scale.setScalar(scale)
  box.position.copy(handle).sub(V(0,.698*scale,0).applyQuaternion(angle))
 }}
}
