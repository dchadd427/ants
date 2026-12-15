import {T,V,rot,smooth,clamp,ease} from './glb.mjs'
import {rng,mix,pigment,sculpture,tau} from './sculpture.mjs'
const {sin,cos,PI}=Math
const range=(n,f)=>Array.from({length:n},(_,i)=>f(i))
const wave=age=>4*age*(1-age)
function ash(rig,i){
 // A separate family of splinters for each piece. Large enamel chips give
 // way to much finer grit. Several bright faces keep it readable on dirt.
 const random=rng(i+325)
 const geo=sculpture(rig)
 for(let j=0;j<33;j++){
  const a=j*2.399+i,b=random()*2-1,r=.18+.82*random()
  const size=j<4?.023-.002*j:j<15?.009+random()*.006:.004+.005*random()
  const x=r*cos(a),z=r*sin(a)
  const shade=[0xd6a570,0xfffbd6,0x744228,0xffdf9c,0x3f291e][(j+i)%5]
  const scl=1+.56*random()
  geo.orb(V(x*.128,.109*b,z*.123),V(size*scl,size*.72,size*.97),n=>mix(0x37221d,shade,.78+.47*n.y+.27*n.z),j<5?6:4,j<5?4:2,(p,n)=>p.multiplyScalar(.92+.17*sin(4*n.z+2*n.x+j)),rot(j*33,53*i+j,94*j))
 }
 return rig.make('Powder '+i,[geo.finish(rig.mat(0xffffff,0,.84,.968)).prim])
}
function plume(rig,i,kind){
 // Each lobe is a continuous, irregular surface. Shade the folds and let
 // the rim catch light so the cloud still reads when viewed from above.
 const random=rng(801+i*79)
 const fire=kind==='fire',dust=kind==='dust'
 const petals=range(17,j=>{
  const angle=j*2.399+i,h=(j+.5)/17*2-1
  return [V(Math.sqrt(1-h*h)*sin(angle),h,Math.sqrt(1-h*h)*cos(angle)),.26+.24*random(),.40+.29*random()]
 })
 const geo=sculpture(rig)
 const deform=(v,n)=>{
  let r=.68
  for(const [a,s,h] of petals){
   const k=n.dot(a)
   if(k<.45)continue
   const d=h*h*(k*k-1)+s*s
   if(d<=0)continue
   const y=h*k+Math.sqrt(d)
   r=Math.max(y,r)+Math.max(0,.08-Math.abs(y-r))**2/.32
  }
  const noise=sin(n.x*12+i+sin(n.y*7))*cos(n.z*11+sin(n.x*9))*sin(n.y*12+i)+.3*sin(n.z*21+n.y*17+n.x*24)
  v.multiplyScalar(r*(1+.064*noise))
 }
 function color(n,v){
  const top=clamp(.48+.52*n.y)
  const relief=clamp((v.length()-.68)/.42)
  const value=.44*top+.56*relief
  if(fire){
   const heat=clamp(.22*top+.65*relief+.25*n.y+.1)
   if(i===0)return heat<.5?mix(0xce1a02,0xff9202,heat*heat*4):mix(0xff9202,0xfffea6,smooth(.5,.884,heat))
   return mix(0x8e0d06,0xff7c02,heat*heat)
  }
  if(dust)return mix(0x73503d,0xebc48e,.2+.8*value)
  const shade=mix(0x241e2b,i%2?0xc4babe:0xe1d5c5,value**1.98)
  return shade.lerp(pigment(0xfa6427),.22*smooth(.18,1,-n.y))
 }
 geo.orb(V(),1,color,dust?22:40,dust?14:30,deform)
 for(let j=0;j<(dust?5:9);j++){
  const [n,s,h]=petals[2*j],p=n.clone().multiplyScalar(h+s+.028)
  const c=color(n,p)
  geo.orb(p,(.025+.082*random()),a=>mix(c,fire?0xffd561:0xf5dfc8,.21*(a.y+1)),9,6)
 }
 const mat=fire?rig.mat(0xffffff,0,.801+i*.001):dust?rig.mat(0xfff2d8,0,.98,.164):rig.mat(0xffffff,0,.97,.823)
 if(fire)rig.doc.materials[mat].emissiveFactor=i===0?[.36,.105,.001]:[.127,.012,0]
 return rig.make(kind+' roll '+i,[geo.finish(mat).prim])
}
function tongues(rig,i){
 const geo=sculpture(rig),random=rng(i+67)
 for(let j=0;j<6;j++){
  const a=tau*j/6+i,r=j===0?0:.056+.045*random(),s=j===0?1:.27+.46*random()
  const base=V(r*sin(a),0,r*cos(a))
  const pts=[base,V(r*sin(a)*1.38,.12*s,r*cos(a)*1.4),V(.056*s+r*sin(a)*1.5,.235*s,r*cos(a)*1.3),V(-.04*s+r*sin(a)*1.7,.366*s,r*cos(a)+.031)]
  geo.sweep(pts,(t,angle)=>s*.112*(1-t)**1.07*(.26+sin(PI*Math.pow(t,.63)))*(1+.10*cos(3*angle+t*5)),(t,a)=>mix(0xfffb5e,0xf33100,smooth(.19,.75,t+.22*cos(a))),11,14)
 }
 const hot=rig.mat(0xfffffb,0,.789)
 rig.doc.materials[hot].emissiveFactor=[.34,.063,.001]
 return rig.make('Fire tongue '+i,[geo.finish(hot).prim])
}
function sparks(rig,i){
 const geo=sculpture(rig),random=rng(i+2026)
 for(let j=0;j<16;j++){
  const a=j*2.4+i*PI/2,dx=cos(a),dz=sin(a),r=.28+.60*random(),lift=(random()-.31)*.94
  const dir=V(dx*r,lift,dz*r)
  const len=.03+random()*.21
  geo.sweep([dir.clone().multiplyScalar(1-len),dir.clone().multiplyScalar(1-.32*len),dir],t=>.012+.01*t,t=>mix(0xe12800,0xfff298,t),5,4)
 }
 return rig.make('Embers '+i,[geo.finish(rig.mat(0xffd342,0,.47,1,.55)).prim])
}
export function embers(rig,big){
 const sz=big?1.2:1
 // Reuse the same render palette across all four endings.
 const powder=range(16,i=>ash(rig,i)),haze=range(4,i=>plume(rig,i,'dust'))
 const vapor=range(8,i=>plume(rig,i,'smoke')),heat=range(2,i=>plume(rig,i,'fire'))
 const flame=range(5,i=>tongues(rig,i)),flare=range(2,i=>sparks(rig,i))
 function show(o,x,y,z,sx,sy,sz2,q){
  o.position.set(x*sz,y*sz,z*sz)
  o.scale.set(sx*sz,sy*sz,sz2*sz)
  o.quaternion.copy(q)
 }
 function scatter(name,t,sources){
  const fast=name==='Death3',side=name==='Death2'
  const start=fast?.591:side?.662:.633
  for(let i=0;i<16;i++){
   const {center,birth}=sources[i]
   const n=clamp((t-birth)/(.991-.009*(i%4)-birth))
   const age=1-(1-n)**2
   const a=i*2.3999
   const wind=(.714+.146*sin(1.3*i)+.22*n)*n
   const y=.068+.15*age+(.145+.082*sin(a*3))*wave(n)+.056*sin(a+6*n)*age
   const r=(.158+.068*sin(2*i))*age*(fast?1.37:1)
   const f=ease(n,0,.152,.61,1)**.33*(i===0?1.43:i<4?1.12:.88)
   const x=center.x/sz*cos(n*1.32)+r*cos(a)+wind
   const z=center.z/sz*(1-.52*n)+r*sin(a)+.066*sin(9*n+a)*age+(side?.124:-.116)*wave(n)
   show(powder[i],x,y+.38*center.y/sz*(1-age),z,(.66+1.54*n)*f,.89*f,(.79+.48*n)*f,rot(23*sin(a+4*n),(i*32+46*n)*(1-age),63*n*sin(a)*(1-n)))
  }
  for(let i=0;i<4;i++){
   const n=clamp((t-start-.016*i)/(.957-start-.016*i))
   const a=i*2.4+.32, r=.14+.14*n
   const f=ease(n,0,.235,.71,1)**.61
   show(haze[i],r*cos(a)+.68*n,.151+.227*n,r*sin(a)+(side?.054:-.052)*wave(n),(.19+.40*n)*f,.125*f,.177*f,rot(i*8,15*i-30*n,16*sin(i+n*3)))
  }
 }
 function flash(t){
  const f=ease(t,.219,.251,.269,.313)
  // A brief collar of smoke masks the swap from the ant to the skull.
  for(let j=0;j<5;j++){
   const a=tau*j/5,age=clamp((t-.152-.006*j)/.201)
   const k=ease(age,0,.36,.55,1)
   const r=.054+.32*age
   show(vapor[j],r*cos(a),.29+.21*age,r*sin(a)-.081,.272*k,.265*k,.36*k,rot(-54*age,53*j,0))
  }
  if(f>0){
   show(heat[0],0,.353,-.115,.317*f,.324*f,.362*f,rot(17,83,26))
   show(flare[1],0,.369,-.085,.72*f,.47*f,.67*f,rot(0,90*t,0))
  }
 }
 function burst(t){
  for(let i=0;i<2;i++){
   const age=clamp((t-.034-i*.023)/(.72-.002*i))
   const size=ease(age,0,.14,.49,1)**.72
   const r=(.481+.254*i+.056*sin(age*PI))*size
   show(heat[i],-.04+.083*i,.386-.206*i+.34*age,.019,r*(i?1.08:1.09),r*(i?.30:.784),r*(i?.9:1),rot(i?6+3*age:28*age,160*i+61*age,4*i))
   const a=clamp((t-.07-i*.09)/(.55+.06*i)),s=ease(a,0,.23,.54,1)
   const spread=(.844+.40*a)*s
   show(flare[i],.13*a,.391+.31*wave(a),0,spread,.72*spread,spread,rot(0,i*60+15*a,0))
  }
  for(let i=0;i<5;i++){
   const a=i*tau/5+.69,age=clamp((t-.06-.015*(i%3))/(.565+.081*cos(i*4.9)))
   const size=ease(age,0,.21,.51,1)**.65
   const r=.259+.30*Math.sqrt(age)
   const h=(1.89+.45*sin(i*7.13+age*4))*size
   show(flame[i],r*cos(a),.062+.133*age,r*sin(a),1.68*size,h,1.68*size,rot(44-58*age,90-a*57,12*sin(age*7+i)))
  }
  for(let i=0;i<8;i++){
   const cap=i>=5,angle=i*tau/5+.5,begin=cap?.302+.073*(i-5):.173+.042*(i%3)
   const age=clamp((t-begin)/((cap?1:.955+.031*sin(i))-begin))
   // Rising lobes spread while their opacity falls. Only pinch out the
   // last wisps once nearly transparent, without reversing their climb.
   const life=smooth(0,.29,age)**.54*(1+.18*age)*(1-smooth(cap?.977:.819,1,age))
   const drift=smooth(.48,1,age)
   const r=(cap?.15:.465)*(.45+.55*Math.sqrt(age))
   const x=cos(angle)*r+.298*age**2+.087*sin(age*5+i)+.145*drift
   const y=(cap?.455:.186)+(cap?1.085:.878)*age+.074*wave(age)+.17*drift+.074*sin(3*i)
   const z=r*sin(angle)+.069*sin(i*9+age*5)
   const f=(cap?.408:.342)*life*(.94+.087*sin(i*21))
   show(vapor[i],x,y,z,f*(1.04+.24*age),f*(.88+age*.27),f,rot(-16-110*age,11*i-angle*57,23*cos(i+age*5)))
  }
 }
 return {scatter,flash,burst}
}
