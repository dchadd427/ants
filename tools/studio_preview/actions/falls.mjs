import {carve} from './ivory.mjs'
import fs from 'node:fs'
import {T,V,Q,smooth,path,rot,clamp} from './glb.mjs'
export function skeleton(rig,big,fx){
 const b=JSON.parse(fs.readFileSync(path+'bones143-'+(big?'big':'small')+'.json'))
 const pieces=Array.from({length:16},(_,id)=>{
  const joint=id>=10?id-6:id
  const {prim,points}=carve(rig,id,big)
  const mesh=rig.make('Remains '+id,[prim])
  const pts=[]
  for(let j=0;j<points.length;j+=3)pts.push(V().fromArray(points,j))
  const extent=new T.Box3().setFromPoints(pts)
  const poses={}
  for(const key of ['death1','death2','death3']){
   const [start,length]=b.clips[key]
   poses[key]=Array.from({length:Math.ceil(length*.4)},(_,i)=>{
    const a=(b.nodes*(start+i)+joint)*12
    const m=new T.Matrix4().set(...b.pose.slice(a,a+12),0,0,0,1),p=V(),q=Q(),s=V()
    m.decompose(p,q,s)
    return {p,q,s}
   })
  }
  return {mesh,poses,pts,c:extent.getCenter(V())}
 })
 // The first impact buckles the skeleton inward. The second, smaller
 // bounce frees the jaw and the ends of the limbs. Targets are in floor space.
 const layout=[
  [-.041,-.128], [.156,-.047],[-.033,.092],[.084,.262],
  [.223,-.212],[-.246,-.171],[.229,.018],[-.174,.097],[.213,.205],[-.116,.27],
  [.335,-.297],[-.389,-.255],[.425,.029],[-.359,.067],[.288,.342],[-.264,.317]
 ]
 const endAngles=[[-55,12,-28],[-94,96,4],[-83,29,5],[-13,-30,2],
   [-64,87,-60],[-65,-80,54],[-90,134,0],[-83,12,0],[-86,-45,0],[-88,-142,0],
   [-40,92,-70],[-32,-103,73],[-96,15,-16],[-87,-55,8],[-90,82,-4],[-82,-76,-6]]
 return function collapse(name,t){
  const side=name==='Death2',burst=name==='Death3',sz=big?1.31:1
  const frame=clamp((t-.244)/.151),u=V()
  fx.flash(t)
  const sources=[]
  const axis=rot(0,side?69:burst?-17:0)
  const speed=burst?.69:.762
  pieces.forEach(({mesh,poses,pts,c},i)=>{
   const seq=poses[name.toLowerCase()],at=(seq.length-1)*frame,lo=seq[Math.floor(at)],hi=seq[Math.ceil(at)]
   const chip=i>=10,limb=i>=4,skull=i===0
   const lag=[.054,.031,.009,0,.023,.015,.009,.012,.004,0][chip?i-6:i]
   const start=(burst?.377:.437)+lag*.76+(side?.016:0)
   const life=(t-start)/speed
   const drop=clamp(life/(skull?.203:limb?.147:.162)),land=drop*drop
   const fold=smooth(0,.151,life),roll=smooth(.04,skull?.31:.253,life)
   const recoil=clamp((life-(skull?.203:limb?.147:.162))/(chip?.163:.122))
   const bounce=4*recoil*(1-recoil),jitter=Math.sin(i*8.39)
   // Let the collapse finish before the last bones disintegrate. The
   // wind takes the small fragments first, then the ribs and the skull.
   const release=(burst?.573:side?.627:.625)+(skull?.082:i<4?.052:.011*(i%4))
   const erode=smooth(release,release+.102,t)
   const visibility=smooth(.242,.307,t)*(1-erode)
   mesh.position.copy(lo.p).lerp(hi.p,at%1)
   mesh.quaternion.copy(lo.q).slerp(hi.q,at%1)
   mesh.scale.copy(lo.s).lerp(hi.s,at%1)
   const center=c.clone().multiply(mesh.scale).applyQuaternion(mesh.quaternion).add(mesh.position)
   const [x,z]=layout[i],target=V(x,0,z).multiplyScalar(sz).applyQuaternion(axis)
   const rollTo=axis.clone().multiply(rot(...endAngles[i]))
   if(skull){
    const settle=smooth(.18,.373,life)
    if(side)rollTo.premultiply(rot(-14,-22,20+49*settle))
    else rollTo.premultiply(rot(4,-49*settle,11*settle))
    target.x+=(side?.072:-.048)*sz*settle
    target.z+=.054*sz*settle
   }
   if(burst)rollTo.premultiply(rot(0,115*jitter,skull?54:18))
   const slide=smooth(chip?.088:.114,chip?.29:.241,life)
   const spread=burst?(chip?1.57:1.25):1
   const reach=(chip?.39:limb?.56:.64)+(spread-(chip?.39:limb?.56:.64))*slide
   center.x+=(target.x*reach-center.x)*fold
   center.z+=(target.z*reach-center.z)*fold
   mesh.quaternion.slerp(rollTo,roll)
   if(chip)mesh.quaternion.premultiply(rot(0,(i%2?1:-1)*164*slide,23*bounce))
   const size=1-(burst?(limb?.09:.35):skull?.17:limb?0:.19)*slide
   mesh.scale.multiplyScalar(size*visibility)
   if(visibility>0){
    let bottom=Infinity
    for(const v of pts)bottom=Math.min(bottom,u.copy(v).sub(c).multiply(mesh.scale).applyQuaternion(mesh.quaternion).y)
    const floor=.009-bottom
    center.y=Math.max(floor,center.y+(floor-center.y)*land)
      +sz*bounce*(chip?.081+.031*jitter:skull?.046:.025)*(burst?1.65:1)
   }
   sources.push({center:V().copy(center).setY(.088*sz),birth:release-.018})
   mesh.position.copy(center).sub(c.clone().multiply(mesh.scale).applyQuaternion(mesh.quaternion))
  })
  fx.scatter(name,t,sources)
 }
}
export function dizzy(rig,big){
 const {mat,make,part}=rig
 const glow=mat(0xffce05,.15,.32,1,.35),warm=mat(0xff8400,.17,.34,1,.26)
 const shape=new T.Shape()
 for(let i=0;i<10;i++){
  const theta=i*Math.PI/5,r=i%2?.029:.063
  shape[i?'lineTo':'moveTo'](r*Math.sin(theta),r*Math.cos(theta))
 }
 shape.closePath()
 const geo=new T.ExtrudeGeometry(shape,{depth:.014,bevelSegments:3,bevelSize:.005,bevelThickness:.005}).translate(0,0,-.007)
 const stars=Array.from({length:5},(_,i)=>make('Dizzy star '+i,[part(geo,i%2?glow:warm)]))
 const rings=[0,1].map(i=>make('Golden orbit '+i,[part(new T.TorusGeometry(.28,.003,7,70,4.7).rotateX(-Math.PI/2),mat(0xffdf64,.13,.32,.72,.35))]))
 return (pt,t)=>{
  const a=t*Math.PI*5.999999,sz=big?1.26:1
  for(let i=0;i<5;i++){
   const b=a+i*Math.PI*.4
   const o=stars[i]
   o.position.copy(pt).add(V(.315*Math.cos(b),.035*Math.cos(b)+.031*Math.sin(2*b),.26*Math.sin(b)).multiplyScalar(sz))
   o.quaternion.copy(rot(-31+14*Math.sin(b),18*Math.cos(b),-20+24*Math.sin(2*b)))
   o.scale.setScalar(sz*(.97+.14*Math.cos(b*2)))
  }
  for(let i=0;i<2;i++){
   const o=rings[i];o.position.copy(pt);o.position.y+=i*.02
   o.quaternion.copy(rot(0,0,6)).multiply(rot(0,t*1080+i*180))
   o.scale.setScalar((1-i*.112)*sz)
  }
 }
}
