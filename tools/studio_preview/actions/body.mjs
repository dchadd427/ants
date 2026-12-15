import {turnHead,scoop as digPose,raidPose,backhand,plant as plantPose} from './p911/motion.mjs'
import {timing} from './drowning.mjs'
import {slapArm} from './sash.mjs'
import {grip} from './carry.mjs'
import {eyelids} from './eyes.mjs'
import {T,V,Q,rot,sub,sum,diff,clamp,aim,smooth,ease} from './glb.mjs'
const tau=2*Math.PI
const pos=o=>o.getWorldPosition(V()),rest=o=>V().setFromMatrixPosition(o.rest)
const lerp=(a,b,t)=>a+(b-a)*t
const turn=(q,amount)=>Q().slerp(q,Math.min(amount,1.55/Math.max(.00001,q.angleTo(Q()))))
function curve(t,keys){
 for(let i=1;i<keys.length;i++)if(keys[i][0]>=t)return lerp(keys[i-1][1],keys[i][1],smooth(keys[i-1][0],keys[i][0],t))
 return keys.at(-1)[1]
}
function legRig(rig,limb){
 const m=rig.ns,hip=m['Move_leg_'+limb],knee=m['Knee_'+limb],heel=m['Ankle_'+limb],toe=m['Move_leg_'+limb+'_pad']
 const [P,Q0,R,S]=[hip,knee,heel,toe].map(rest)
 const E0=rest(heel)
 // The end of the last link is the ankle pivot. Infer the lower bend
 // from the original shin, in bind space, as recorded by its skin.
 const skin=rig.doc.skins.find(s=>s.joints.includes(rig.ids[knee.name]))
 const bind=rig.read(skin.inverseBindMatrices),inv=j=>new T.Matrix4().fromArray(bind,16*j).invert()
 const legBase=hip.rest.clone().multiply(new T.Matrix4().fromArray(bind,16))
 const point=j=>V().setFromMatrixPosition(legBase.clone().multiply(inv(j)))
 const shin=rig.bounds('Body_Tarsus_'+limb)
 const idx=rig.ids['Body_Tarsus_'+limb]
 const vals=rig.doc.meshes[rig.doc.nodes[idx].mesh].primitives.map(p=>rig.read(p.attributes.POSITION))
 const J0=V()
 let n=0
 for(let a of vals)for(let j=0;j<a.length;j+=3)if(a[j+1]>shin.max.y-.019){J0.add(V().fromArray(a,j));n++}
 J0.divideScalar(n).applyMatrix4(legBase)
 const a=P.distanceTo(Q0),b=Q0.distanceTo(J0),c=J0.distanceTo(E0)
 const sign=limb.includes('left')?1:-1,mid=limb.startsWith('mid')
 return (t,water,flight)=>{
  const H=pos(hip),offset=sub(H,P)
  const swing=t*tau+(sign<0?Math.PI:0)+(mid?0:Math.PI)
  const kick=water*Math.cos(swing)*.105
  const move=V(sign*(.023*water+.026*flight),.045*flight+water*.038+kick*.5, kick-.045*water)
  const E=sum(E0,move)
  toe.position.copy(toe.base.p).add(move)
  if(water){
   const q=rot(-25*water+190*kick)
   toe.position.copy(E).add(sub(S,E0).applyQuaternion(q));toe.quaternion.copy(q).multiply(toe.base.q)
  }
  const K=Q0.clone().addScaledVector(offset,.77).addScaledVector(move,.23)
  const J=J0.clone().addScaledVector(offset,.26).addScaledVector(move,.74)
  const f=Math.max(1,H.distanceTo(E)/(a+b+c)*1.009)
  const set=(dst,src,len)=>dst.sub(src).setLength(len*f).add(src)
  for(let i=0;i<28;i++){set(J,E,c);set(K,J,b);set(K,H,a);set(J,K,b)}
  const q=aim(sub(Q0,P),sub(K,H))
  hip.quaternion.copy(diff(hip.parent.getWorldQuaternion(Q()),q))
  knee.position.copy(sub(K,H).applyQuaternion(q.clone().invert()))
  knee.quaternion.copy(diff(q,aim(sub(J0,Q0),sub(J,K))))
  heel.position.copy(E);heel.quaternion.copy(aim(sub(J0,E0),sub(J,E)))
 }
}
export function animator(k,rig,src,donor,fx){
 const m=rig.ns,n=src.ns
 const combat=k==='combat',swimmer=k==='swimmer',thief=k==='thief',bomber=k==='bomber'
 const body=m.Move_body,head=m['Neck pivot'],root=m['Articulated stance']
 const legs=Object.keys(m).filter(s=>s.startsWith('Knee_')).map(s=>legRig(rig,s.slice(5)))
 const faceRest=head.base.q.clone()
 if(thief||bomber){rig.clips.Walk.set(0);faceRest.copy(head.quaternion);rig.reset()}
 const waterTimes=timing(k)
 const grasp=grip(k,rig)
 const blinkLids=eyelids(k,rig)
 const eyes=[]
 for(const name of Object.keys(m)){
  if(!/^(Iris|Ivory|Pupil|Small highlight|Glint|glints|v2\.eyes|v2\.eyelid|Swimmer pupils)/i.test(name))continue
  const o=m[name],c=rig.bounds(name).getCenter(V())
  const match=Object.keys(m).find(key=>key.startsWith('Ivory')&&rig.bounds(key).getCenter(V()).x*c.x>0)
  eyes.push([o,match?rig.bounds(match).getCenter(V()):c])
 }
 const arms=['left','right'].map(side=>{
  const upper=m['Shoulder '+side],elbow=m['Elbow '+side],wrist=m['Wrist '+side]
  const sign=side==='left'?1:-1
  const S=rest(upper),E=rest(elbow),W=rest(wrist)
  const swivel=elbow.parent.base.p.clone().add(elbow.base.p)
  const lower=wrist.parent.base.p.clone().add(wrist.base.p)
  const length=swivel.length(),reach=lower.length()
  const digits=[0,1,2].map(j=>m['Knuckle '+side+' '+j])
  // Bend at each actual pin in shoulder space. Never translate a wrist
  // independently of the elbow, including when a carried prop swings.
  function solve(goal,pole,rotation){
   const inv=upper.parent.matrixWorld.clone().invert()
   const dir=goal.clone().applyMatrix4(inv).sub(upper.position)
   let d=clamp(dir.length(),Math.abs(length-reach)+.006,(length+reach)*.977)
   dir.normalize()
   const x=(d*d+length*length-reach*reach)/(2*d)
   const perp=pole.clone().transformDirection(inv)
   perp.addScaledVector(dir,-perp.dot(dir)).normalize()
   const a=dir.clone().multiplyScalar(x).addScaledVector(perp,Math.sqrt(Math.max(0,length*length-x*x)))
   upper.quaternion.copy(aim(swivel,a))
   const childQ=aim(lower,dir.multiplyScalar(d).sub(a))
   elbow.quaternion.copy(diff(upper.quaternion,childQ))
   if(rotation)wrist.quaternion.copy(diff(upper.parent.getWorldQuaternion(Q()).multiply(childQ),rotation))
   else wrist.quaternion.copy(wrist.base.q)
  }
  return {upper,elbow,wrist,side,sign,digits,S,E,W,solve}
 })
 return (clip,t)=>{
  const name=clip.name,phase=t*tau,wave=Math.sin(phase),pulse=Math.sin(Math.PI*t)
  const atk=name==='Attack',hit=name==='Hit',stun=name==='Stunned',pick=name==='Harvest',swim=name==='Swim',waterIdle=name==='IdleWater',dive=name==='Dive',surface=name==='Surface'
  const scoop=/^(Shovel|BridgeDemolish)/.test(name),wet=scoop&&name.endsWith('Water')
  const swimming=swim||waterIdle||wet||dive||surface
  const carry=name.startsWith('Carry'),walking=name==='CarryWalk',blink=name==='Blink',look=name==='IdleLookout'
  const die=name.startsWith('Death'),blast=name==='Death4',knock=name==='BlownBack',up=name==='BlownUp',drown=name==='Drown'
  const home=name==='Enter',hatch=name==='Hatch',raid=name==='Steal',refuse=name==='CantGo'
  const light=name==='StartFire',foam=name==='Extinguish',plant=name==='PlantBomb',defuse=name==='DefuseBomb'
  const u=die?Math.min(1,t/(blast?.45:.314)):t,srcName=name==='BridgeDemolishLand'?'Shovel':name==='BridgeDemolishWater'?'ShovelWater':name
  src.clips[srcName].set(u)
  donor.reset();donor.clips[srcName].set(u)
  const thrust=ease(t,.07,.45,.57,.95)
  const wind=ease(t,.015,.245,.26,.49),strikeBeat=ease(t,.25,.466,.532,.855),backstep=ease(t,.505,.686,.703,1)
  const side=k==='fire'?-1:1
  const grab=ease(t,.02,combat?.47:.38,.57,.99)
  const launch=smooth(.46,.61,t),plunge=smooth(.60,.82,t),recover=smooth(.88,.985,t)
  const flash=smooth(.12,.28,t)*(1-smooth(.78,.96,t))
  const stroke=scoop?digPose(t,wet):null
  const swipe=atk&&combat?backhand(t):null
  const divePose=raid?raidPose(t,curve):null
  const bucket=curve(t,[[0,0],[.19,.16],[.43,.92],[.57,1],[.80,.13],[1,0]])
  const water=wet||swim||waterIdle?1:dive?smooth(.25,.72,t):surface?1-smooth(.1,.86,t):0
  const fall=die||knock||up||home||hatch||drown
  const fly=knock||up
  const stilling=drown?smooth(.38,.69,t):0
  const native=n.Move_body.quaternion
  const relative=key=>diff(native,n[key].quaternion)
  const beats=1+Number(k==='bomber')
  const shift=V()
  let pitch=0,yaw=0,roll=0
  if(walking){rig.clips.Walk.set(t)}
  if(!walking){
   const pivot=V(0,combat?.3:.28,0)
   let gain=stun?.67:pick?.54:hit?.45:atk?.64:refuse?.9:.72
   if(fall||swimming||raid||scoop||swipe||light||plant||look)gain=0
   body.quaternion.copy(turn(native,gain)).multiply(body.base.q)
   const offset=pivot.clone().applyQuaternion(native).add(n.Move_body.position).sub(pivot).multiplyScalar(gain)
   offset.y=clamp(offset.y,-.044,.057)
   offset.z=clamp(offset.z,-.075,.105)
   if(atk){
    const hook=swimmer?0:thief?.51:combat?.74:1
    offset.z+=hook*(-.047*wind+.084*strikeBeat-.024*backstep)
    pitch+=hook*(-9*wind+10*strikeBeat-4*backstep)
    yaw+=hook*side*(-22*wind+27*strikeBeat-5*backstep)
    roll+=hook*(5*wind-4*strikeBeat)
    offset.y+=.015*wind+.018*strikeBeat
    // Keep Combat's head behind the striking hand, even at full extension.
    if(combat){
     const {cock,hit,follow}=swipe
     offset.z=-.061*cock+.034*hit+.014*follow
     offset.y=.025*cock-.021*hit+.012*follow
     yaw=-11*cock-38*hit-44*follow
     pitch=-6*cock+1*hit-2*follow
     roll=8*cock-5*follow
    }
   }
   if(scoop){
    const {power,open,high,pull}=stroke
    pitch=3+21*power+7*open-11*high
    yaw=6*pull+11*power-9*high
    offset.y=-.061*power+.018*high;offset.z=.083*power+.041*open
   }
   if(swim||waterIdle){pitch=(swim?12:5)+3*wave;roll=4*wave}
   if(raid){
    pitch=10*divePose.brace+9*divePose.coil-7*divePose.recoil
    yaw=divePose.look*9
    offset.y=-.026*divePose.brace-.016*divePose.coil
   }
   if(plant){const press=ease(t,.285,.584,.648,.936);pitch=8*press;offset.z=.051*press;offset.y=-.045*press}
   if(light){offset.z=.04*flash;yaw=8*flash}
   if(blink){pitch=2*wave;offset.y=.008*wave}
   if(stun){yaw=10*Math.sin(phase*2);roll=8*Math.sin(phase*3)}
   if(look)offset.x=-.028*wave
   if(light||foam)pitch+=6*flash
   if(defuse)pitch+=9*thrust
   if(hit)offset.z-=.05*pulse
   if(drown){yaw=(14-11*stilling)*Math.sin(phase*3);roll=(10-8*stilling)*Math.cos(phase*3)}
   if(carry)offset.y+=.009*wave
   body.quaternion.premultiply(rot(pitch,yaw,roll))
   body.position.copy(body.base.p).add(offset).add(pivot).sub(pivot.clone().applyQuaternion(body.quaternion))
   for(const f of legs)f((waterIdle?4:1)*t,water,up?1.76*pulse:fly?pulse:0)
  }
  // Head, jaw and antenna motion relative to their own attachment points.
  const scan=look?ease(t,0,.14,.342,.51)-ease(t,.5,.64,.842,1):raid?divePose.look:0
  if(!walking){
   let q=turn(relative('Move_face'),raid||look||light||swipe||plant||scoop?0:swimming?.19:die?.35:pick?.3:atk?.55:.78)
   head.quaternion.copy(q).multiply(faceRest)
   if(water||scoop)head.quaternion.premultiply(rot(-water*(swim?42:24)+(scoop?-11*stroke.power-8*stroke.open:bucket*5)))
   if(scan)head.quaternion.premultiply(rot(0,27*scan,2*scan))
   if(raid)head.quaternion.premultiply(rot(-13*divePose.launch-15*ease(t,.843,.913,.922,.967)))
   if(light)head.quaternion.premultiply(rot(4*flash,-yaw))
   if(plant)head.quaternion.premultiply(rot(-9*ease(t,.25,.58,.71,.914)))
   if(atk&&thief)head.quaternion.premultiply(rot(10*ease(t,.02,.14,.17,.33)+8*ease(t,.66,.828,.87,1),-yaw*.65,-roll*.42))
   else if(atk&&swimmer)head.quaternion.premultiply(rot(8*thrust))
   else if(swipe)head.quaternion.premultiply(rot(-pitch*.59,-yaw*.84,-roll*.5))
   else if(atk)head.quaternion.premultiply(rot(-8*strikeBeat,-yaw*.64,-roll*.5))
   if(pick)head.quaternion.premultiply(rot(10*grab))
   if(blink)head.quaternion.premultiply(rot(4*ease(t,.73,.825,.84,.92)))
   if(stun)head.quaternion.premultiply(rot(5*Math.cos(phase*3),0,6*Math.sin(phase*3)))
   if(up)head.quaternion.premultiply(rot(-12*pulse))
   m['Abdomen pivot'].quaternion.copy(turn(relative('Move_gaster'),.42)).multiply(m['Abdomen pivot'].base.q)
   for(const key of ['Move_feel_left','Move_feel_right','Move_Long_tie','Move_Short_tie','Move_jawR','Move_jawL']){
    const dst=m[key]
    if(!dst||!n[key]||(atk&&thief&&key.endsWith('_tie')))continue
    const r=diff(n.Move_face.quaternion,n[key].quaternion)
    const delta=sub(n[key].position,n.Move_face.position).applyQuaternion(n.Move_face.quaternion.clone().invert())
    dst.quaternion.copy(r);dst.position.copy(delta)
    if(key.includes('jaw')){
     const sign=key.endsWith('L')?1:-1,openness=atk?thrust:pick?grab*.61:up?pulse*.7:stun?.32*wave:0
     const p=rig.bounds('Mandible.'+key.at(-1)).getCenter(V())
     const q=rot(0,17*sign*openness)
     dst.position.add(sub(p,p.clone().applyQuaternion(q)).applyQuaternion(r));dst.quaternion.multiply(q)
    }
   }
  }
  for(const key of ['Move_lookL','Move_lookR','Move_lookS']){
   const o=m[key];if(!o||walking)continue
   if(thief&&(look||raid)&&key!=='Move_lookS'){turnHead(m,key.at(-1),scan);continue}
   o.position.x+=scan*.014+(up?(key.endsWith('L')?-.014:.014)*pulse:0)
   o.position.y+=up?pulse*(key.endsWith('L')?.013:-.011):pick?-.008*grab:0
  }
  const shut=blink?ease(t,.763,.815,.838,.898):drown?ease(t,.38,.45,.99,1.05):hit?.31*ease(t,.037,.117,.131,.242):0
  if(shut&&!hit)blinkLids(shut)
  if(shut)for(const [o,c]of eyes){
   o.scale.y=1-.997*shut
   o.position.y+=c.y*(1-o.scale.y)-(hit?.012*shut:0)
  }
  body.updateMatrixWorld(true)
  const arc=Math.sin(Math.PI*clamp((t-.04)/.89))
  const toss=smooth(.1,.56,t)
  const strike=ease(t,.29,.52,.59,.9)
  const waveBox=walking?-Math.cos(phase+.13):.11*wave
  for(const arm of arms){
   const {side,sign:s,upper,elbow,wrist,digits,solve}=arm
   const right=s<0,shovel=swimmer&&right
   if(walking&&right)continue
   const F=phase*(drown?4.6:stun?3:1)+(right?Math.PI:0)
   const lift=Math.cos(F)
   let close=.27+.06*Math.sin(F),pole=V(s,-.84,-.69),orient=null
   let target=V(s*(combat?.56:.214),combat?.18:.25,.1)
   const idle=pos(wrist),S=pos(upper)
   if(combat)target.y+=.044
   target.x+=s*.025*lift
   target.y+=.023*Math.sin(F)
   if(shovel){target.set(-.266,.27,.12);orient=rot(0,0,0)}
   if(carry&&!right){
    target.set(combat?.636:.305,(combat?.492:.396)+.046*waveBox*waveBox,.094+waveBox*(combat?.226:.177))
    if(walking&&!combat)target.x+=(k==='fire'?.085:.058)*(.60-.40*waveBox)
    orient=rot(-10*waveBox,0,2).multiply(grasp.desired);close=1
   }else if(pick&&!shovel){
    target.lerp(V(s*(combat?.21:.104),combat?.245:.138,combat?.54:.372),grab)
    close=.2-.19*grab+.82*ease(t,.44,.61,.88,1)
    orient=rot(15*grab,-s*9*grab,0)
   }else if(atk){
    if(shovel){
     // Counter the forward dip. The blade stays below the visor and
     // the loop behind the hand clears the knee on the recovery.
     target.set(-.391-.014*thrust,.236-.008*thrust,.184-.01*wind)
     orient=rot(19.1+1.5*thrust,-15.37+1.4*wind,11)
    }else if(swimmer){
     target.set(.245+.055*thrust,.287-.053*thrust,.119-.14*thrust)
     close=.38
    }else if(thief&&right){
     ;({orient,close,pole}=slapArm(m,t,target))
    }else if(thief){
     target.lerp(sum(S,V(.142,-.136,-.08)),ease(t,.17,.434,.55,.831))
     close=.31+.24*strikeBeat
    }else if(combat){
     const {cock,hit,follow}=swipe
     if(!right){
      const across=ease(t,.006,.246,.378,.547)
      const center=ease(t,.238,.34,.46,.607)
      const wide=ease(t,.351,.585,.69,.99)
      target.set(.603,.193,.162)
      target.lerp(V(-.139,.51,.533),across)
      target.lerp(V(-.102,.509,.668),center)
      target.lerp(V(.849,.645,.364),wide)
      pole=V(1,-.18,-.04)
      orient=rot(19-32*hit,-49*cock+61*follow,23*cock-69*hit-115*follow)
      close=.35+.45*cock+.24*hit
     }else{
      target.lerp(V(-.531,.367,.245),cock)
      target.lerp(V(-.674,.267,-.071),hit)
      target.lerp(V(-.756,.435,-.188),follow)
      close=.47+.23*hit
     }
    }else{
     const lead=right===(side>0)
     const shove=k==='worker'||thief
     const blow=lead||shove?strikeBeat:ease(t,.45,.64,.69,.89)
     const cock=lead||shove?wind:ease(t,.08,.33,.44,.62)
     target.lerp(V(s*.304,.447,-.043),cock)
     target.lerp(V(s*(shove?.122:.047),.417+.045*blow,.521),blow)
     pole=V(s,-.38-.46*blow,-.48)
     close=shove?.18+.12*wind:.96
    }
   }else if((light||foam)&&right){
    target.lerp(foam?V(-.245,.435,.252):V(-.136,.459,.447),flash)
    if(light)target.y+=.089*ease(t,.01,.09,.923,.98)
    orient=rot(0,0,0);close=.89
   }else if(plant){
    const {p}=plantPose(t),grip=ease(t,right?.004:.153,right?.135:.408,.631,.874)
    target.lerp(p.add(V(s*.104,.086,-.048)),grip)
    pole=V(s,-.57,-.32)
    orient=rot(8,-s*27,-s*22);close=.19+.41*grip
   }else if(defuse){
    const push=ease(t,.015,.41,.63,.99)
    target.lerp(V(s*.11,.182+.08*(1-push),.423),push)
    close=.25+.61*push
   }else if(stun||drown||fly||hit||die){
    const w=drown?1-.78*stilling:stun?.48:die?smooth(0,.34,u):hit?pulse:pulse
    const reach= combat?.79:.37
    target.lerp(V(s*reach,(combat?.61:.472)+.22*lift,.09+.16*Math.sin(F)),w)
    close=.08+.17*stilling
    if(shovel)orient=rot(-22*lift,-25,0)
   }else if(scoop){
    if(right){
     target.copy(stroke.wrist);orient=stroke.rotation
     pole=V(-.96,-.25,-.69)
    }else{
     target.lerp(V(.276,.34,-.147),stroke.power)
     target.lerp(V(.203,.396,.296),stroke.high)
    }
   }else if(swimming){
    target.set(s*(.27+.075*lift),.35+.16*Math.sin(F),.18+.16*lift)
    if(shovel)orient=rot(-12+13*lift,-32,0)
   }else if(raid){
    const {brace,recoil,coil,reach,out,land}=divePose
    target.lerp(V(s*.138,.205,.329),brace)
    target.lerp(V(s*.33,.45,.112),recoil)
    target.lerp(V(s*.277,.29,-.127),coil)
    target.lerp(V(s*.195,.768,.167),reach)
    close=.33+.4*brace-.31*reach
    if(right){
     target.lerp(V(-.276,.65,.218),out*(1-smooth(.917,.99,t)))
    }else if(out){
     target.lerp(V(.305,.396+.036*land,.094),out)
     orient=Q().slerp(rot(0,0,2).multiply(grasp.desired),out)
     close+=out*(1-close)
    }
   }else if(home||hatch){
    const push=home?smooth(.12,.56,t):hatch?1-smooth(.25,.87,t):launch*(1-recover)
    target.lerp(V(s*(combat?.42:.18),combat?.87:.624,.175),push)
   }else if(refuse||look){
    target.lerp(V(s*(combat?.74:.353),combat?.58:.44,.22),.5-.5*Math.cos(phase*2))
   }else if(blink||carry)target.lerp(idle,.15)
   if(combat&&target.y<.19)target.y=.19
   solve(target,pole,orient)
   if(!shovel){
    for(let j=0;j<3;j++){
     const joint=digits[j]
     const axis=V(1,0,0)
     if(!combat){
      const elbowDir=sub(elbow.base.p,wrist.base.p).normalize()
      axis.applyQuaternion(aim(V(0,0,-1),elbowDir))
     }else axis.applyQuaternion(rot(-22).multiply(rot(0,31*s)))
     joint.quaternion.setFromAxisAngle(axis,(8+49*close+4*j+2*Math.sin(F-.44*j))*Math.PI/180)
    }
   }
  }
  body.updateMatrixWorld(true)
  // Whole-rig movement uses a single parent. Both skinned legs and
  // attachments inherit the exact same trajectory.
  const pivot=V(0,combat?.49:.374,0)
  let r=Q(),scale=1
  if(knock){
   const v=smooth(.02,.86,t)
   r=rot(-90*Math.sin(v*Math.PI),0,-13*Math.sin(v*tau))
   shift.set(0,.485*Math.sin(v*Math.PI)+.085*ease(t,.8,.88,.9,1),-.83*v)
  }else if(up){
   shift.set(.062*wave,.89*arc,-.085*arc)
   r=rot(-86*arc+6*wave*arc,0,12*wave*arc)
  }else if(die){
   if(blast){scale=1-smooth(.054,.126,t);shift.y=.07*smooth(0,.18,t)}
   else{r.copy(native);shift.y=.13*Math.sin(u*Math.PI)-.052*smooth(.25,.85,u);shift.x=(!name.endsWith('2')?.04:-.18)*smooth(0,.85,u);scale=1-smooth(.233,.27,t)}
  }else if(home||hatch){
   const exit=home?smooth(.06,.88,t):1-smooth(.02,.86,t)
   shift.set(0,-.47*exit+.068*Math.sin(exit*Math.PI),.15*exit)
   r=rot(91*exit);scale=1-smooth(.48,1,exit)
  }else if(raid){
   r=divePose.r;shift.copy(divePose.shift)
  }else if(drown){
   const h=clamp(t*waterTimes.duration/waterTimes.sinkEnd)
   // The first impact leaves a clear head above the spray. Let the two
   // alternating reaches break the surface before the final descent.
   const kick=ease(h,.08,.28,.34,.48)+.83*ease(h,.48,.62,.68,.78)
   const entry=smooth(.01,.18,h),ms=t*waterTimes.duration
   // Let the last reach lead into a slow roll under the surface. The
   // bubbles have their own parent so they keep rising as the body sinks.
   const sink=smooth(760,1450,ms),drift=smooth(1120,waterTimes.vanish,ms)
   const depth=(combat?1.012:.850)+.092*drift
   const height=-.012-(combat?.315:.276)*entry+.119*kick
   shift.y=lerp(height,-depth,sink)
   const lean=-6-15*entry+10*kick
   r=rot(lerp(lean,-56-11*drift,sink),14*drift,13*Math.sin(h*Math.PI*4.6)*(1-sink)-10*drift)
   scale=ms>=waterTimes.vanish-.001?0:1-.08*entry-.064*sink
  }else if(swimming){
   const air=dive?Math.sin(Math.PI*smooth(.02,.7,t)):0
   shift.set(0,.16*air+.036*wave+.05*water+(wet?.061*stroke.high:0),0)
   r=rot((wet?13:waterIdle?32:61)*water+air*28)
  }
  root.position.copy(pivot).add(shift).sub(pivot.clone().applyQuaternion(r).multiplyScalar(scale))
  root.scale.setScalar(scale);root.quaternion.copy(r)
  fx({name,t,u,arms,m,grasp,phase,wave,thrust,pulse,shift,flash,water,bucket,scale,waveBox,launch,plunge,recover})
 }
}
