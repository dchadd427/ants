import {V,smooth} from './glb.mjs'
// The head retains the painted occlusion of the bandana even when the
// fabric is in the hand. Restore shell albedo and let the cloth cast its own shadow.
export function exposedHead(rig){
 const {doc,read,ids}=rig
 const shell=doc.meshes[doc.nodes[ids['Worker shell']].mesh].primitives[0]
 const vertices=read(shell.attributes.POSITION)
 const ao=read(shell.attributes.COLOR_0)
 const eyes=['Ivory.L','Ivory.R'].map(key=>rig.bounds(key).getCenter(V()))
 for(let i=0;i<vertices.length/3;i++){
  const pt=V().fromArray(vertices,i*3)
  const mix=smooth(.552,.592,pt.y)
  if(!mix)continue
  const gap=Math.min(...eyes.map(p=>pt.distanceTo(p)))
  const shape=1-.42*(1-smooth(.072,.103,gap))
  const light=shape*(238+10*smooth(.59,.78,pt.y))
  for(let c=0;c<3;c++){
   const channel=i*4+c
   ao[channel]=Math.round(Math.max(ao[channel],ao[channel]*(1-mix)+light*mix))
  }
 }
}
