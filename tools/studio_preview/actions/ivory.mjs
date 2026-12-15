import {V,rot,smooth} from './glb.mjs'
import {sculpture,mix,tau} from './sculpture.mjs'
const gauss=x=>Math.exp(-x*x)
const cream=0xfff1d0,shadow=0x512e22,ink=0x241a21
const enamel=n=>mix(0x79452b,0xfff2d6,.32+.25*n.y+.56*n.z)
const hinge=n=>mix(0x865039,0xffdf9f,.42+.56*n.z+.17*n.y)
const ivory=t=>mix(shadow,cream,.096+.664*Math.sin(t*Math.PI)**.55)
const signs=[-1,1]
export function carve(rig,id,big){
 const {sweep,orb,finish}=sculpture(rig)
 const k=big?1.105:1
 function knob(p,r){orb(p,r,enamel,9,6)}
 function shaft(a,b,r,bend=V()){
  const mid=a.clone().lerp(b,.5).add(bend)
  sweep([a,mid,b],(t,ang)=>r*(.76+.48*gauss((t-.12)/.13)+.55*gauss((t-.88)/.105)+.08*Math.cos(3*ang)),(t,a)=>mix(0x49271d,0xffeac2,.164+.442*Math.sin(Math.PI*t)**.59+.28*Math.cos(a*2)),9,13)
  for(const p of [a,b])knob(p,r*1.33)
 }
 if(id===0){
  // Hollow sockets set into a broad insect brow. The bridge and two
  // shell plates are part of the skull, separate from the moving jaw.
  const vec=(x,y,z)=>V(x*k,y,z)
  const dome=(n,v)=>{
   const e=Math.hypot((Math.abs(n.x)-.423)/.36,(n.y-.015)/.423)
   const shade=.69+.21*n.y+.12*n.z+.047*Math.cos(13*n.x+7*n.y)*Math.sin(11*n.z)
   const rim=gauss((e-.96)/.22)*smooth(.19,.58,n.z)
   const fleck=.026*Math.sin(v.x*477+v.y*728)*Math.sin(v.z*291-v.y*185)
   return mix(0x643b28,0xfff0ce,shade-.61*rim+fleck)
  }
  orb(vec(0,.011,0),vec(.214,.17,.158),dome,56,40,(p,n)=>{
   const a=Math.abs(n.x)
   const d=Math.hypot((a-.423)/.36,(n.y-.015)/.423)
   p.z-=.33*gauss(d*d/.88)*smooth(.25,.62,n.z)
   p.x*=1-.23*smooth(.14,.84,-n.y)
   p.y+=.065*gauss((a-.46)/.43)*smooth(.32,.83,n.z)*gauss((n.y-.41)/.24)
   p.z+=.025*Math.cos(n.x*14)*smooth(.18,.84,n.y)
  })
  const surface=(x,y)=>.158*Math.sqrt(Math.max(0,1-(x/.214)**2-((y-.011)/.17)**2))
  for(const s of signs){
   const P=(x,y,z)=>vec(s*x,y,z)
   // Deep amber rim, inset dark bed, raised orbital arch.
   orb(P(.09,.01,.106),vec(.072,.071,.029),n=>mix(0x130f17,0x452623,.2-.42*n.y),26,17,null,rot(0,s*27))
   const ring=Array.from({length:25},(_,i)=>{
    const a=tau*i/24,x=.091+.066*Math.cos(a),y=.011+.069*Math.sin(a)+.012*Math.cos(a)
    return P(x,y,surface(x,y)+.001)
   })
   sweep(ring,(t,a)=>.0115+.0027*Math.sin(t*tau),(_,a,v)=>mix(0x593427,0xf2cd90,.18+.38*(v.y+.075)/.148+.21*Math.cos(a)),9,36)
   sweep([P(.014,.059,.153),P(.067,.091,.142),P(.112,.094,.121),P(.169,.067,.079),P(.182,.027,.062)],t=>.006+.013*Math.sin(t*Math.PI),ivory,12,18)
   sweep([P(.17,.016,.074),P(.177,-.031,.084),P(.135,-.073,.114),P(.081,-.081,.136)],t=>.005+.013*Math.sin(t*Math.PI),ivory,9,13)
   orb(P(.013,-.048,.151),vec(.012,.025,.014),ink,11,9,null,rot(0,0,15*s))
   // Hooked upper mandibles and smaller interlocking teeth.
   sweep([P(.105,-.073,.112),P(.103,-.107,.143),P(.083,-.14,.177),P(.056,-.151,.182)],t=>.028*(1-t)**.65+.002,ivory,12,15)
   for(let j=0;j<2;j++){
    const x=.015+j*.031
    sweep([P(x,-.081,.143),P(x,-.103,.157),P(x*.91,-.128+.005*j,.152)],t=>.016*(1-.50*t),ivory,9,9)
   }
   // Raised sutures, broken seams and two curling feelers.
   const line=[[.021,.066],[.028,.11],[.066,.135],[.072,.154]]
   sweep(line.map(([x,y])=>P(x,y,surface(x,y)+.002)),.0036,shadow,6,13)
   sweep([P(.096,.134,.037),P(.126,.197,.054),P(.179,.252,.066),P(.217,.212,.123)],t=>.009+.007*t,ivory,9,16)
   orb(P(.097,.141,.04),vec(.029,.026,.027),hinge)
   orb(P(.214,.215,.12),vec(.021,.032,.021),enamel,12,10,null,rot(18,0,-25*s))
   for(let j=0;j<3;j++)orb(P(.144+.013*j,.103-j*.013,surface(.144+.013*j,.103-j*.013)+.002),.004,shadow,7,5)
  }
  orb(vec(0,-.108,.108),vec(.094,.051,.037),ink,22,13)
  sweep([vec(0,-.017,.154),vec(0,.028,.166),vec(0,.075,.15),vec(0,.142,.103)],t=>.005+.01*Math.sin(Math.PI*t),ivory,11,18)
 }else if(id===1){
  for(const s of signs){
   const p=(x,y,z)=>V(s*k*x,y,z)
   shaft(p(.106,-.004,0),p(.082,-.067,.078),.014)
   sweep([p(.098,-.044,.046),p(.091,-.086,.098),p(.045,-.098,.119),p(0,-.101,.124)],t=>.014+.011*Math.sin(Math.PI*t),ivory)
   for(let j=0;j<2;j++)sweep([p(.016+.034*j,-.102,.117),p(.017+.034*j,-.081,.123),p(.019+.034*j,-.063,.126)],t=>.014-.005*t,ivory)
  }
 }else if(id===2){
  const pt=(x,y,z)=>V(x*(big?1.95:1),y*(big?1.57:1),z*(big?1.47:1))
  const r=big?1.45:1
  for(let j=0;j<8;j++){
   const y=.155-.041*j
   orb(pt(0,y,-.042),pt(.035,.024,.04),hinge)
   orb(pt(0,y+.005,-.042),pt(.044,.012,.046),enamel)
  }
  shaft(pt(0,-.082,.062),pt(0,.137,.044),.017*r)
  for(const s of signs){
   const p=(x,y,z)=>pt(x*s,y,z)
   for(let j=0;j<5;j++){
    const y=.136-.042*j,w=[.084,.119,.138,.124,.106][j]
    sweep([p(.006,y,-.047),p(w*.75,y-.003,-.066),p(w,y-.032,0),p(w*.78,y-.047,.052),p(.009,y-.035,.069)],(t,a)=>r*(.009+.004*Math.sin(Math.PI*t)),(t,a,v)=>mix(0x693922,0xffebc7,.28+.39*v.z/.072+.18*Math.cos(a)),10,17)
   }
   shaft(p(.013,.117,.052),p(big?.126:.108,.083,.022),.015*r,p(.006,.016,.004))
   sweep([p(.007,-.065,-.018),p(.093,-.083,.003),p(.075,-.133,.023),p(.018,-.145,.029),p(0,-.14,-.018)],.021*r,ivory)
   orb(p(.07,-.11,.012),pt(.045,.029,.039),hinge)
  }
 }else if(id===3){
  const q=big?1.15:1
  const at=(x,y,z)=>V(x*q,y*q,z*q)
  for(let j=0;j<5;j++){
   const r=[.068,.101,.109,.091,.053][j],p=at(0,-.023*j,-.055*j-.025)
   orb(p,at(.032,.031,.036),hinge)
   for(const s of signs){
    const pt=a=>p.clone().add(at(s*r*Math.sin(a),r*.82*Math.cos(a),-.34*r*Math.cos(a)))
    sweep(Array.from({length:11},(_,i)=>pt(i*Math.PI*.1)),t=>q*(.011+.005*Math.sin(Math.PI*t)),ivory,9,14)
   }
  }
  shaft(at(0,0,.011),at(0,-.102,-.261),.015*q)
 }else{
  const j=id>=10?id-6:id,s=j%2?-1:1,arm=j<6,back=j>=8,heavy=big&&arm
  const pt=(x,y,z)=>V(s*x,y,z)
  const joint=heavy?pt(.187,-.14,.066):arm?pt(.119,-.065,.004):back?pt(.14,-.045,-.084):pt(.13,-.05,.083)
  const end=heavy?pt(.16,-.34,.16):arm?pt(.10,-.11,.124):back?pt(.128,-.211,-.12):pt(.117,-.22,.042)
  const r=heavy?.032:big?.021:arm?.0148:.0178
  if(id<10){
   shaft(V(),joint,r,pt(0,r*.65,r*.35))
   orb(V(),r*1.62,hinge)
   orb(joint,r*1.28,hinge)
   for(const h of signs)knob(joint.clone().add(pt(.002,h*r*.63,0)),.95*r)
  }else{
   for(const h of signs){
    const f=joint.clone().lerp(end,.04).add(pt(h*r*.5,0,0))
    shaft(f,end,r*.68,pt(h*r*.73,0,.003))
   }
   const palm=end.clone().add(heavy?pt(-.029,-.057,.065):arm?pt(-.027,-.025,.046):pt(.026,-.042,.079))
   shaft(end,palm,.81*r)
   orb(palm,V(r*1.59,r*.91,r*1.1),enamel)
   for(let f=-1;f<=1;f++){
    const tip=palm.clone().add(pt(f*r*1.14,-r*.65,1.86*r))
    sweep([palm.clone().add(pt(f*r*.67,0,0)),tip.clone().add(pt(0,r*.22,-.4*r)),tip.clone().add(pt(0,-r*.59,.39*r))],t=>r*(.58-.31*t),ivory,8,7)
   }
  }
 }
 return finish(rig.mat(0xffffff,0,.54))
}
