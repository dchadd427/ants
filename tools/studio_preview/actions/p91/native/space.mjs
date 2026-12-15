import {T,root,meshes,nodes,actions,mixer,update,source} from './checkrig.mjs'
const role=source.includes('ant_')?source.split('_').at(-2):source.split('/').at(-1).split('.')[0]
const body=meshes.filter(m=>m.name==='Body_body')
const legs=meshes.filter(m=>/^Body_(Leg_|Tarsus_|Foot_|leg_)/.test(m.name))
const gear=meshes.filter(m=>m.kit&&!/^(Mandible|leg|foot)/.test(m.kit)||m.name==='Lunchbox')
const all=[...new Set([...body,...legs,...gear])]
for(const m of all){m.geometry.computeBoundingBox();m.box=new T.Box3()}
const transform=new T.Matrix4()
function hit(a,b){return a.box.intersectsBox(b.box)&&a.geometry.boundsTree.intersectsGeometry(b.geometry,transform.copy(a.matrixWorld).invert().multiply(b.matrixWorld))}
for(const c of actions.filter(clip=>['CarryIdle','CarryWalk'].includes(clip.name))){
 mixer.stopAllAction();mixer.clipAction(c).play()
 const problems={}
 const count=issue=>problems[issue]=(problems[issue]||0)+1
 for(let f=0;f<100;++f){
  mixer.setTime(c.duration*f/100);update()
  for(const m of all)m.box.copy(m.geometry.boundingBox).applyMatrix4(m.matrixWorld)
  for(const id of ['mid_right','mid_left','rear_right','rear_left']){
   const up=legs.filter(m=>m.name==='Body_Leg_'+id)
   const shin=legs.filter(m=>m.name==='Body_Tarsus_'+id)
   const feet=legs.filter(m=>m.name===(role==='swimmer'?'Body_leg_':'Body_Foot_')+id)
   for(let [a,b,label] of [[body,up,'Hip'],[up,shin,'Knee'],[shin,feet,'Ankle']])if(!a.some(l=>b.some(r=>hit(l,r))))count(label+' gap '+id)
   for(const g of gear){
    if(body.includes(g)||legs.includes(g)||Math.abs(g.matrixWorld.determinant())<1e-9)continue
    if([...up,...shin,...feet].some(l=>hit(l,g)))count(g.name+' '+id)
   }
  }
 }
 console.log(role,c.name,JSON.stringify(problems))
}
