import {plant} from './p911/motion.mjs'
import {bubbles,timing} from './drowning.mjs'
import {embers} from './embers.mjs'
import {snorkelSpray} from './jet.mjs'
import {skeleton,dizzy} from './falls.mjs'
import {sash} from './sash.mjs'
import {T,V,Q,rot,sub,sum,diff,clamp,smooth,ease,aim,open,path} from './glb.mjs'
const pi=Math.PI,tau=2*pi,unit=V(1,1,1),zaxis=V(0,0,1)
const lunch=open(path+'lunchbox.glb')
export function effects(k,rig,donor){
 const {ns,part,mat,make}=rig
 const big=k==='combat'
 const amber=mat(0xffb824,.27,.36),honey=mat(0xffce2b,.04,.44),light=mat(0xffe696,.0,.35,1,.49)
 const navy=mat(0x432920),foam=mat(0xf2feff,.08,.21,.92),blue=mat(0x4fccf6,.1,.26,.74),mud=mat(0x915333),bone=mat(0xffe8b4,.04,.57)
 const ball=new T.SphereGeometry(1,14,10),torus=new T.TorusGeometry(1,.039,8,44).rotateX(pi/2)
 const orb=(name,m)=>make(name,[part(ball,m)])
 const ring=(name,m)=>make(name,[part(torus,m)])
 const show=(o,point,size=1,r=Q())=>{
  o.position.copy(point);o.quaternion.copy(r)
  if(typeof size==='number')o.scale.setScalar(Math.max(0,size))
  else o.scale.copy(size)
 }
 const pop=(o,point,size,r)=>show(o,point,size,r)
 const range=(n,fn)=>Array.from({length:n},(_,i)=>fn(i))
 function prop(which,name,file=donor){
  const mesh=file.doc.meshes[file.doc.nodes[file.ids[which]].mesh]
  const primitives=mesh.primitives.map(p=>{
   const geo=new T.BufferGeometry()
   geo.setAttribute('position',new T.BufferAttribute(file.read(p.attributes.POSITION),3))
   if(which==='fire_mag_glass'){
    const a=geo.attributes.position
    for(let i=0;i<a.count;i++)if(a.getZ(i)<0)a.setZ(i,.11*a.getZ(i))
   }
   if(which==='drown_splash'&&k!=='swimmer'){
    const a=geo.attributes.position
    for(let i=0;i<a.count;i++){
     const z=a.getZ(i)
     a.setY(i,a.getY(i)*(1-.78*smooth(-.14,.16,z)))
    }
   }
   if(file===lunch&&file.doc.materials[p.material].name==='item_rubber_dark'){
    const pos=geo.attributes.position
    for(let i=0;i<pos.count;i++){
     const y=pos.getY(i)
     const f=big?1.36:1.12
     pos.setXYZ(i,pos.getX(i)*f,.698+(y-.698)*(big?1.23:1),pos.getZ(i)*f)
    }
   }
   if(p.attributes.NORMAL!==undefined)geo.setAttribute('normal',new T.BufferAttribute(file.read(p.attributes.NORMAL),3))
   if(p.indices!==undefined)geo.setIndex(new T.BufferAttribute(file.read(p.indices),1))
   const m=file.doc.materials[p.material],f=m.pbrMetallicRoughness||{},c=f.baseColorFactor||[1,1,1,1]
   const color=m.name==='gear_gold'?0xfdbd26:m.name==='item_candy_white'?0xffdd88:new T.Color(...c).getHex()
   if((file===lunch||which==='bomb_root')&&p.attributes.COLOR_0!==undefined){
    const dst=part(geo,mat(new T.Color(...c).getHex(),f.metallicFactor??0,f.roughnessFactor??.42,c[3]))
    const attr=rig.add(file.read(p.attributes.COLOR_0),'VEC4',5121,34962)
    rig.doc.accessors[attr].normalized=true
    dst.attributes.COLOR_0=attr
    return dst
   }
   return part(geo,mat(color,f.metallicFactor??0,f.roughnessFactor??.42,c[3]))
  })
  return make(name,primitives)
 }
 const waterTimes=timing(k),air=waterTimes&&bubbles(k,rig,blue,foam)
 const jet=k==='swimmer'?snorkelSpray(rig):null
 const box=prop('lunchbox','Lunchbox',lunch)
 const stars=dizzy(rig,big)
 const hole=orb('Entrance shadow',mat(0x271b16))
 const rim=make('Entrance rim',[part(new T.TorusGeometry(1,.125,10,50).rotateX(pi/2),mud)])
 const water=make('Water surface',[part(new T.CircleGeometry(1,64).rotateX(-pi/2),mat(0x219fc9,.08,.29,.28))])
 const rings=range(3,i=>ring('Ripples '+i,blue))
 const droplets=range(13,i=>orb('Droplet '+i,i%3?blue:foam))
 const splash=prop('drown_splash','Splash crown',k==='swimmer'?open(path+'ant_worker_lod0.glb'):donor)
 const specks=range(8,i=>orb('Clod '+i,mud))
 const clouds=k==='bomber'&&range(15,i=>orb('Puff '+i,mat([0x97918b,0xe1dcd3,0x6d645e][i%3],0,.94)))
 const spikes=k==='bomber'&&range(8,i=>make('Flare '+i,[part(new T.ConeGeometry(.065,.28,6).translate(0,.14,0),i%2?light:mat(0xff7625,0,.28,1,.48))]))
 const flashCore=k==='bomber'&&orb('Flash core',light)
 const endings=embers(rig,big)
 const collapse=skeleton(rig,big,endings)
 let lens,can,ray,star,smoke,held,cloth
 if(k==='fire'){
  lens=prop('fire_mag_glass','Hand lens');can=prop('fire_extinguisher','Hand tank')
  ray=make('Sunlight',[part(new T.CylinderGeometry(.117,.008,1,28).translate(0,.5,0),mat(0xffdd53,.01,.15,.43,.44))])
  star=prop('fire_spark','Sun glint')
  smoke=range(15,i=>orb('Foam '+i,foam))
 }
 if(k==='bomber')held=prop('bomb_root','Carried charge',open('actions/p911/game/greenbomb.glb'))
 if(k==='thief'){
  cloth=sash(rig)
 }
 function burst(t,p,size){
  const start=smooth(0,.09,t),end=1-smooth(.12,.48,t)
  pop(flashCore,p,size*.189*start*end)
  spikes.forEach((o,i)=>{
   const d=V(Math.cos(tau*i/8),.48+Math.sin(i*4)*.39,Math.sin(tau*i/8)).normalize()
   show(o,p,size*start*end*(1.1+.35*Math.sin(i*7)),aim(V(0,1,0),d))
  })
  clouds.forEach((o,i)=>{
   const a=i*2.399,age=clamp((t-.042-.046*(i%4))/1.01)
   show(o,sum(p,V(.37*Math.sin(a)*Math.sqrt(age),(.42+.23*Math.cos(i*5))*age+.075*Math.sin(i*2),.31*Math.cos(a)*Math.sqrt(age)).multiplyScalar(size)),size*(.133+.035*Math.cos(i))*ease(age,0,.24,.4,1))
  })
 }
 function spray(items,age,at,strength=1,angle=0,spread=.325){
  items.forEach((o,i)=>{
   const b=angle+i*2.4,z=clamp(age-.035*(i%6))
   const arc=Math.sin(Math.PI*z)
   const p=sum(at,V(Math.cos(b)*(.045+spread*z),(.18+.158*Math.sin(i*3.4))*arc,Math.sin(b)*(.045+spread*z)))
   show(o,p,V(1,1.56,1).multiplyScalar(strength*(.014+.009*(i%3))*Math.sqrt(arc)),rot(0,b*57,31*arc))
  })
 }
 return ({name,t,u,arms,m,grasp,phase,wave,thrust,pulse,shift,flash,water:w,bucket,scale,waveBox,launch,plunge,recover})=>{
  const [left,right]=arms.map(({wrist})=>wrist.getWorldPosition(V()))
  const carry=name.startsWith('Carry'),wet=name==='ShovelWater'||name==='BridgeDemolishWater'
  if(jet && name==='Attack')jet(t)
  if(carry)grasp.hold(phase,name==='CarryWalk',box)
  if(name==='Stunned'){
   const point=m['Neck pivot'].getWorldPosition(V())
   point.y+=big?.70:k==='fire'?.637:.568
   stars(point,t)
  }
  if(name==='Enter'||name==='Hatch'||name==='Steal'){
   const z=name==='Steal'?.653:.15,x=name==='Steal'?.454:big?.45:.32
   const size=name==='Steal'?smooth(.425,.527,t):1
   show(hole,V(0,.004,z),V(x,.016,x*.73).multiplyScalar(size))
   show(rim,V(0,.012,z),V(x,.14,x*.73).multiplyScalar(size))
  }
  const drowning=name==='Drown'
  if(w||drowning||name==='Dive'||name==='Surface'){
   const level=drowning?.065:.51
   if(drowning)air(t,level)
   const pitch=rot(0,drowning?0:t*125)
   const surf=drowning?1-smooth(.89,1,t):1
   show(water,V(0,level,0),surf*(big?.746:.641),pitch)
   rings.forEach((o,i)=>{
    const time=(t*2+i/3)%1,r=surf*(.19+(big?.51:.409)*time)*(drowning?1-.55*smooth(.16,.36,t):1)
    show(o,V(0,level+.002,0),V(r,r,r*.91).multiplyScalar(Math.sin(Math.PI*time)**.36),pitch)
   })
   const age=name==='Dive'?3*(t-.48):name==='Surface'?2*t:drowning?t*waterTimes.duration/waterTimes.splash:((t*2)%1)*1.24
   const intensity=drowning?1.25:name==='IdleWater'?.36:name==='Swim'?.54:.95
   if(!wet&&(!drowning||age<1)){
    const here=V(0,level,drowning?0:-.13)
    if(drowning){
     const fall=Math.sin(pi*clamp(age))
     const size=(.89+.66*smooth(0,.42,age))*(1-smooth(.68,1,age))*(big?1.15:1)
     show(splash,here,V(size,fall*1.17,size),pitch)
     for(let i=0;i<droplets.length;i++){
      const angle=i*2.4,front=Math.max(0,Math.sin(angle))
      const a=clamp((age-.016*(i%4))/.92),h=4*a*(1-a)
      const radius=(.285+.365*a)*(big?1.1:1)
      const pos=V(radius*Math.cos(angle),level+(.31+.11*Math.sin(i*7))*(1-.77*front)*h,radius*Math.sin(angle))
      show(droplets[i],pos,V(1,1.54,1).multiplyScalar((.013+.006*(i%3))*Math.sqrt(h)))
     }
    }else{
     spray(droplets,age,here,intensity)
     show(splash,here,Math.sin(pi*clamp(age))*intensity,pitch)
    }
   }
  }
  if(name==='Death4')endings.burst(t)
  else if(name.startsWith('Death'))collapse(name,t)
  if(name==='StartFire'){
   const size=ease(t,.075,.198,.816,.935)
   m.Move_fire_belt_mag_glass.scale.setScalar(1-size)
   m.Move_fire_belt_mag_glass.position.copy(rig.bounds('Body_fire_belt_mag_glass').getCenter(V())).multiplyScalar(size)
   // Fit the actual slightly tilted glass. Keep the handle in the palm,
   // yaw toward the centerline, then focus along the optical axis.
   const center=V(-.03811,-.01616,.40990),up=V(0,1,0)
   const flat=aim(V(.39127,.91282,.11694).normalize(),up)
   const offset=center.clone().add(V(0,0,.032)).applyQuaternion(flat)
   const yaw=Math.asin(clamp(-right.x/Math.hypot(offset.x,offset.z),-.93,.93))-Math.atan2(offset.x,offset.z)
   const angle=Q().setFromAxisAngle(up,yaw).multiply(flat)
   show(lens,right.clone().addScaledVector(V(0,0,1).applyQuaternion(angle),.032*size),size,angle)
   const glass=lens.localToWorld(center)
   const foot=V(glass.x,.022,glass.z)
   const strength=ease(t,.231,.335,.741,.812)
   // Stop just short of the underside. Brighten by opening the cone
   // radially, so there is never a detached beam growing from the ground.
   const top=glass.y-.018*size
   show(ray,foot,V(strength,Math.max(0,top-foot.y),strength))
   const s=strength
   show(star,foot,s*(.97+.22*Math.cos(phase*7)),rot(0,t*667))
  }
  if(name==='Extinguish'){
   const angle=rot(25,21,0),size=ease(t,.065,.18,.82,.94)
   show(can,right,size,angle)
   const at=sum(right,V(0,0,.34*size).applyQuaternion(angle))
   smoke.forEach((o,i)=>{
    const age=(3.2*t+.43*i)%1
    const pt=sum(at,V((.25+Math.sin(i)*.14)*age,-.29*age**2-.068*age,.42*age))
    pt.y=Math.max(pt.y,.028+.06*Math.sin(Math.PI*age)**.45)
    show(o,pt,(.03+.045*age)*Math.sin(Math.PI*age)**.45*ease(t,.19,.28,.69,.829))
   })
  }
  if(name==='PlantBomb'){
   const {p,size,release}=plant(t)
   const fingertip=key=>m[key].localToWorld(rig.bounds(key).getCenter(V()))
   const a=fingertip('Body_Grip_right0'),b=fingertip('Body_Grip_left0')
   const clench=smooth(.25,.43,t)
   const contact=a.clone().add(V(.073,-.096,.08))
   contact.lerp(a.add(b).multiplyScalar(.5).add(V(0,-.116,.046)),clench)
   contact.lerp(p,release)
   show(held,contact,size)
   const stow=smooth(.02,.163,t)
   m.Move_pack_bomb_center.scale.setScalar(1-stow)
   m.Move_pack_bomb_center.position.copy(rig.bounds('Body_pack_bomb_center').getCenter(V())).multiplyScalar(stow)
  }else if(name==='DefuseBomb'){
   show(held,V(0,.004,.463),.8*(1-smooth(.49,.57,t)))
   burst((t-.46)*2.9,V(0,.145,.464),.71)
  }
  if(name==='Attack'&&cloth){
   cloth(m['Wrist right'],t)
  }
  if(name==='Steal'&&t>.806)grasp.hold(phase,false,box,m['Articulated stance'].quaternion)
  if(name.startsWith('Shovel')||name.startsWith('BridgeDemolish')){
   const blade=m.Body_shovel.localToWorld(V(-.257,.323,.451))
   const start=wet?.371:.596,end=wet?.869:.992
   const age=clamp((t-start)/(end-start))
   const loose=wet?droplets:specks
   loose.forEach((o,i)=>{
    const v=clamp((age-.024*(i%5))/.86)
    const fan=i*2.4,arc=4*v*(1-v)
    const origin=V(-.11,wet?.51:.04,.689)
    origin.lerp(blade,1-smooth(.04,.51,age))
    origin.y=Math.max(origin.y,wet?.51:.01)
    origin.add(V((.03+.175*v)*Math.cos(fan),arc*((wet?.137:.093)+.038*(i%4)),v*(.14+.041*(i%4))+.066*Math.sin(fan)))
    const radius=(wet?.018:.032)*(1+.25*(i%3))*Math.sqrt(arc)
    show(o,origin,V(radius,radius*(wet?1.66:.82),radius*.94),rot(fan*25+250*v,i*54,53*v))
   })
  }
 }
}
