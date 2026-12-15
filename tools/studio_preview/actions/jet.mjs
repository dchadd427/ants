import {T,V,rot,aim,sub,clamp,smooth} from './glb.mjs'
// The attack is fired through the snorkel. Keep the stream on its lip while
// pressurized, then advance the trailing edge in the last firing direction.
export function snorkelSpray(rig){
 const tube=rig.ns['v2.snorkel.001'], up=V(0,1,0), tip=V(.310,.927,.204)
 const {part,make,mat}=rig
 const water=mat(0x169ded,.035,.16,.93,.14),aqua=mat(0x4fd6ff,.03,.2,.92,.16),white=mat(0xd5fbff,.02,.17,1,.25)
 const sphere=new T.SphereGeometry(1,14,10)
 const ball=(key,m)=>make(key,[part(sphere,m)])
 const span=Array.from({length:6},(_,i)=>ball('Jet '+i,i%3===1?aqua:water))
 const foam=Array.from({length:4},(_,i)=>ball('Crest '+i,i%2?white:aqua))
 const drops=Array.from({length:17},(_,i)=>ball('Spindrift '+i,[aqua,white,water][i%3]))
 let release
 return t=>{
  if(t<=.6)release={p:tube.localToWorld(tip.clone()),d:V(0,1,0).transformDirection(tube.matrixWorld)}
  const {p,d}=release
  const head=smooth(.302,.597,t),tail=smooth(.59,.843,t)
  const strength=smooth(.302,.375,t)*(1-smooth(.63,.827,t))
  const ray=d.clone().normalize()
  function path(z){
   const a=p.clone().addScaledVector(ray,z*.71)
   a.x-=.18*z*z
   a.y-=.35*z*z+.13*z*tail
   a.z+=.13*z*z
   return a
  }
  span.forEach((n,i)=>{
   const w=i/6
   const z=tail+(head-tail)*w
   const len=(head-tail)/6, a=path(z), b=path(z+len),axis=sub(b,a)
   const r=(.037+.014*w+.005*Math.sin(39*t-2*i))*strength
   n.position.copy(a).lerp(b,.5)
   if(axis.length()>.00001)n.quaternion.copy(aim(up,axis.clone().normalize()))
   n.scale.set(r,axis.length()*(i===0?.5:.72),r)
  })
  foam.forEach((n,i)=>{
   const dx=[.026,-.029,.012,-.015][i]
   n.position.copy(path(tail+(head-tail)*(.98-.12*i))).add(V(dx,.031*(i%2),.013*Math.sin(i*2)))
   const r=[.075,.054,.039,.021][i]*strength
   n.scale.set(r,r*.91,r*1.4);n.quaternion.copy(aim(up,ray))
  })
  drops.forEach((n,i)=>{
   const a=i*2.399
   // The head of the stream fans out as the last water separates.
   if(i>=7){
    const age=clamp((t-.602-.014*(i%5))/(.293+.019*(i%3)))
    const split=Math.sin(age*Math.PI*.5),origin=path(.91)
    const f=.71+.35*Math.cos(3.75*i)
    const fade=i%4===0?1-smooth(.90,.998,t):1-smooth(.53,1,age)
    const radius=(.039+.006*(i%3))*smooth(0,.19,age)*fade
    n.position.copy(origin).add(V(.37*Math.cos(a)*split*f-.095*age,.13*Math.sin(age*Math.PI)-.235*age*age,.257*Math.sin(a)*split*f+.06*age))
    n.scale.set(radius,radius*(1.74-.52*age),radius)
    n.quaternion.copy(rot(79+76*age,a*57.296))
    return
   }
   const birth=.337+(i%5)*.06, end=.802+.041*(i%5)
   const age=clamp((t-birth)/(end-birth)), fan=.18+.12*Math.cos(i*1.75)
   const size=(.014+.007*(i%4))*Math.sqrt(Math.sin(Math.PI*age))*smooth(0,.18,age)*(1-smooth(.81,1,age))
   const f=.51+.36*(.5+.5*Math.cos(i*7.5))
   n.position.copy(path(age*f+.07)).add(V(Math.cos(a)*fan*age,(.09+Math.sin(a)*.18)*Math.sin(age*Math.PI)-.34*age*age,age*.07*Math.cos(i*3)))
   n.scale.set(size,size*(1.85-.76*age),size);n.quaternion.copy(rot(72+88*age,20*Math.cos(a),25*Math.sin(a)))
  })
 }
}
