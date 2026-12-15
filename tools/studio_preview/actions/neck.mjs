import {V,smooth} from './glb.mjs'
// Combat's collar is part of his upper-body mesh. Broaden the existing
// neck laterally. Preserve the edges under both strap runs and the jaw.
export function neck(rig){
 const node=rig.doc.nodes[rig.ids.Body_body]
 const a=rig.doc.meshes[node.mesh].primitives[0].attributes
 const pos=rig.read(a.POSITION),normal=rig.read(a.NORMAL),tan=rig.read(a.TANGENT)
 function sculpt(x,y,z){
  const dx=x-.013
  const weight=smooth(.52,.645,y)*smooth(-.04,.075,z)*(1-smooth(.205,.249,z))*(1-smooth(.099,.19,Math.abs(dx)))
  return V(x+dx*weight*.46,y+.049*weight*smooth(.614,.72,y),z+.006*weight)
 }
 const basis=[V(1,0,0),V(0,1,0),V(0,0,1)]
 for(let i=0;i<pos.length/3;i++){
  const v=V().fromArray(pos,i*3),p=sculpt(...v.toArray())
  if(v.distanceTo(p)<1e-7)continue
  const [x,y,z]=basis.map(b=>sculpt(...v.clone().addScaledVector(b,.0001).toArray()).sub(p))
  function apply(a,b,c,m,s){const [i0,i1,i2]=m.slice(s,s+3);V().addScaledVector(a,i0).addScaledVector(b,i1).addScaledVector(c,i2).normalize().toArray(m,s)}
  apply(y.clone().cross(z),z.clone().cross(x),x.clone().cross(y),normal,3*i)
  apply(x,y,z,tan,4*i)
  p.toArray(pos,3*i)
 }

 const attr=rig.doc.accessors[a.POSITION]
 for(let j=0;j<3;j++){
  const values=pos.filter((_,i)=>i%3===j)
  attr.min[j]=Math.min(...values);attr.max[j]=Math.max(...values)
 }
}
