import * as T from 'three'
import clock from './linger.json'
// Stretch only the cosmetic end of a death. The first derivative is
// continuous at both ends of the deceleration into the drift.
export function displayTime(u,d,{start,cruise,extra}){
 const v=Math.max(0,u-start),w=cruise-start
 return u*d+extra*(v<w?v*v/(2*w):v-w*.5)/(1-start-w*.5)
}
export function linger(g){
 clearWater(g)
 const clips=g.animations.filter(a=>/^Death[1-4]$/.test(a.name))
 if(!clips.length)return
 const flecks=[]
 g.scene.traverse(o=>{
  if(!o.isMesh||! /^(Powder|smoke roll|dust roll)/.test(o.name.replaceAll('_',' ')))return
  const mat=o.material=o.material.clone()
  mat.transparent=true
  mat.depthWrite=false
  mat.side=T.FrontSide
  mat.needsUpdate=true
  flecks.push(o)
 })
 for(const a of clips){
  const d=a.duration,blast=a.name==='Death4',cfg=blast?clock.smoke:clock.fall
  const phase=Array.from(a.tracks[0].times,t=>Math.min(1,t/d))
  const time=Float32Array.from(phase,u=>displayTime(u,d,cfg))
  for(const track of a.tracks)track.times=time
  for(const o of flecks){
   const base=o.material.opacity
   const values=phase.map(u=>base*(1-T.MathUtils.smoothstep(u,cfg.fade,1)))
   a.tracks.push(new T.NumberKeyframeTrack(o.uuid+'.material.opacity',time,values))
  }
  a.resetDuration()
 }
}

// Only the submerged character loses contrast. Surface foam and bubbles
// remain clear, and the mixer restores the material when the action ends.
function clearWater(g){
 const action=g.animations.find(a=>a.name==='Drown')
 if(!action)return
 const clock={value:0}
 g.scene.diveTime=0
 action.tracks.push(new T.NumberKeyframeTrack(g.scene.uuid+'.diveTime',[0,action.duration],[0,action.duration]))
 g.scene.traverse(o=>{
  if(!o.isMesh)return
  for(let p=o;p;p=p.parent){
   // Eyelids and goggle reflections are helpers but move with the face.
   if(p.userData.effect&&! /^(Closing_lid|Reflection)/.test(p.name))return
  }
  const mat=o.material
  if(!mat.isMeshStandardMaterial)return
  mat.onBeforeCompile=shader=>{
   shader.uniforms.uSinkTime=clock
   shader.fragmentShader='uniform float uSinkTime;\n'+shader.fragmentShader.replace('#include <opaque_fragment>',`
    if(uSinkTime>0.0){
      float waterDepth=0.065-cameraPosition.y+dot(viewMatrix[1].xyz,vViewPosition);
      float fog= smoothstep(0.0,0.95,waterDepth);
      outgoingLight=mix(outgoingLight,outgoingLight*vec3(.47,.86,1.0)+vec3(.008,.086,.137),fog*.88);
      float coverage=smoothstep(1.68,2.22,uSinkTime);
      float grain=fract(52.9829189*fract(dot(gl_FragCoord.xy,vec2(.06711056,.00583715))));
      if(grain<coverage)discard;
    }
    #include <opaque_fragment>`)
  }
  o.onBeforeRender=()=>{clock.value=g.scene.diveTime}
 })
}
