import {open,T,V} from '../glb.mjs'
import fs from 'node:fs'
fs.mkdirSync('actions/p911/game',{recursive:true})
for(const team of ['green','black','red','blue']){
 const file=team+'bomb.glb',g=open('actions/p911/'+file)
 const body=g.doc.meshes[0],parts=body.primitives
 const mat=name=>g.doc.materials.findIndex(m=>m.name==='item_'+name)
 const trim=mat('gear_brass'),dark=mat('steel_dark'),shell=mat('bomb_shell_'+team)
 if(shell<0)throw Error(team)
 function section(profile,id){
  const geo=new T.LatheGeometry(profile.map(([r,y])=>new T.Vector2(r,y)),48)
  geo.computeVertexNormals()
  return g.part(geo,id)
 }
 // Compact enamel token with a team-color face and rolled edges.
 const side=section([[.001,.016],[.219,.016],[.245,.024],[.262,.041],[.265,.057],[.265,.449],[.263,.47],[.242,.5],[.207,.51],[.18,.51]],shell)
 const shoe=section([[.001,0],[.235,0],[.258,.006],[.274,.02],[.28,.042],[.28,.065],[.276,.074],[.258,.08]],dark)
 const top=section([[.257,.422],[.278,.427],[.284,.441],[.284,.468],[.276,.488],[.256,.5],[.208,.515],[.186,.513],[.184,.495]],dark)
 const detail=(r,y,s,id)=>g.part(new T.TorusGeometry(r,s,8,48).rotateX(Math.PI/2).translate(0,y,0),id)
 const edges=[detail(.275,.069,.009,trim),detail(.276,.441,.009,trim),detail(.221,.511,.011,trim)]
 const logo=new T.Shape()
 for(let i=0;i<=10;i++){
  const radius=i%2?.052:.097,phi=i*Math.PI/5
  logo[i?'lineTo':'moveTo'](radius*Math.sin(phi),radius*Math.cos(phi))
 }
 const badge=new T.ExtrudeGeometry(logo,{depth:.006,bevelSegments:2,bevelSize:.005,bevelThickness:.004})
 const verts=badge.attributes.position
 for(let i=0;i<verts.count;i++)verts.setXYZ(i,verts.getX(i),verts.getY(i)+.256,Math.sqrt(.267**2-verts.getX(i)**2)+verts.getZ(i))
 badge.setIndex(Array.from({length:verts.count},(_,i)=>i));badge.computeVertexNormals()
 const decals=[0,1,2,3].map(i=>g.part(badge.clone().rotateY(i*Math.PI/2),trim))
 body.primitives=[side,shoe,top,...edges,...decals,...parts.filter(p=>/magenta|brass|fuse|ember|flame/.test(g.doc.materials[p.material].name))]
 for(const part of body.primitives){
  const a=part.attributes
  if(!g.doc.materials[part.material].normalTexture||a.TANGENT!==undefined)continue
  const geo=new T.BufferGeometry()
  for(const [id,semantic,size] of [['position','POSITION',3],['uv','TEXCOORD_0',2],['normal','NORMAL',3]]){
   geo.setAttribute(id,new T.BufferAttribute(g.read(a[semantic]),size))
  }
  geo.setIndex(new T.BufferAttribute(g.read(part.indices),1))
  geo.computeTangents()
  const tan=geo.attributes.tangent
  for(let i=0;i<tan.count;i++){
   const axis=V().fromBufferAttribute(tan,i)
   if(axis.lengthSq()<.01){
    const n=V().fromBufferAttribute(geo.attributes.normal,i)
    axis.crossVectors(n,Math.abs(n.x)<.8?V(1,0,0):V(0,1,0)).normalize()
    tan.setXYZW(i,...axis.toArray(),1)
   }
  }
  a.TANGENT=g.add(tan.array,'VEC4',5126,34962)
 }
 g.write('actions/p911/game/'+file)
}
