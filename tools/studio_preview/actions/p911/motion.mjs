import {V,Q,rot,smooth,ease,clamp} from '../glb.mjs'
// A shared timeline for the hands, torso and world-space tools.
export function turnHead(nodes,side,amount){
 const eye=nodes['Move_look'+side]
 const cx=side==='L'?.068:-.125, cy=.631, cz=side==='L'?.154:.165
 const pivot=V(cx,cy,cz),center=side==='L'?V(.070,.642,.189):V(-.126,.647,.193)
 // Rotate the iris and glint as a unit on the cornea. Remove the offset
 // baked into the portrait, which used to bury the outside pupil.
 const ref=V(cx,cy+.005,cz+(side==='L'?.0386:.0324))
 const rotation=rot(0,amount*16)
 eye.position.copy(ref.sub(pivot).sub(center).applyQuaternion(rotation).add(pivot))
 eye.quaternion.copy(rotation)
}
export function scoop(t,wet){
 // Wind the blade back, cut into the bank and roll it face-up on the lift.
 const drive=smooth(.095,.41,t),power=ease(t,.14,.425,.56,.927)
 const open=ease(t,.39,.65,.692,.965),high=ease(t,.6,.844,.85,1)
 const pull=ease(t,.028,.141,.15,.332)
 const wrist=V(-.299+.056*power-.101*high-.097*open,.245-.11*power+.055*high,.133+.185*power+.161*open+.052*high-.041*pull)
 const pitch=12+10*pull+22*power-31*open-29*high
 if(wet){
  wrist.y+=.178-.053*power+.05*open
  wrist.x-=.066
  wrist.z+=.057
 }
 const rotation=rot(pitch-(wet?24-13*high:0),-9+17*power-10*open-4*pull-(wet?27:14)*high,-10-5*power+12*open)
 return {wrist,rotation,drive,power,open,high,pull}
}
export function raidPose(t,curve){
 const sample=points=>curve(t,points)
 const brace=ease(t,.314,.41,.445,.49),recoil=ease(t,.45,.511,.531,.612)
 const coil=ease(t,.53,.602,.61,.662),reach=ease(t,.57,.65,.768,.834)
 const out=smooth(.806,.884,t),land=ease(t,.916,.974,.978,1)
 const launch=ease(t,.601,.67,.682,.773),spin=smooth(.753,.876,t)
 const scan=ease(t,.025,.082,.13,.214)-ease(t,.165,.236,.274,.341)
 const look=scan*1.06
 const yaw=180*spin
 // Full-size dive. Use the turn below the lip to face the exit.
 const pitch=sample([[0,0],[.458,0],[.529,-9],[.599,7],[.674,69],[.74,159],[.792,191],[.87,350],[.93,397],[.982,356],[1,360]])
 const shift=V(0,-.057*coil+.044*recoil-.04*land,0)
 shift.y+=.19*launch-1.17*smooth(.677,.80,t)+1.17*smooth(.84,.921,t)+.16*ease(t,.875,.932,.934,.98)
 shift.z=-.165*recoil+.653*smooth(.62,.743,t)-.653*smooth(.897,.987,t)
 return {shift,look,brace,recoil,coil,reach,out,land,launch,r:rot(pitch,yaw,9*launch-16*ease(t,.865,.908,.91,.97))}
}
export function backhand(t){
 // The hit cue falls on the third original pose (180–240 ms).
 const cock=ease(t,0,.227,.247,.395)
 const hit=ease(t,.243,.379,.403,.573),follow=ease(t,.397,.604,.72,.985)
 return {cock,hit,follow}
}
export function plant(t){
 const raise=smooth(.046,.253,t),reach=smooth(.233,.585,t)
 const release=smooth(.589,.811,t)
 const forward=smooth(.07,.32,t),center=smooth(.254,.56,t)
 const p=V(-.298+.012*forward+.286*center,.201+.055*raise-.185*reach,.216+.183*forward+.096*center)
 p.z+=(1/1.379-.495)*release;p.y-=.071*release
 return {p,reach,release,size:(.388+.186*release)*smooth(.035,.118,t)}
}
