import {V,rot} from './glb.mjs'
// Raise the head from in front of the chest to a more upright socket over
// the shoulders. Keep the jaw, eyes and head turns together under one pin.
export function upright(r){
 const head=r.ns['Neck pivot'],body=r.ns.Move_body
 const pin=r.make('Combat neck seat',null,body.name)
 const d=r.doc.nodes[r.ids[pin.name]],b=r.doc.nodes[r.ids[body.name]]
 const q=rot(-5.5),p=head.base.p.clone().add(V(0,.110,-.183)).sub(head.base.p.clone().applyQuaternion(q))
 d.translation=p.toArray();d.rotation=q.toArray();delete d.scale;delete d.extras
 pin.position.copy(p);pin.base.p.copy(p);pin.quaternion.copy(q);pin.base.q.copy(q)
 pin.base.s.setScalar(1);pin.scale.setScalar(1)
 b.children=b.children.filter(n=>n!==r.ids[head.name])
 d.children=[r.ids[head.name]]
 pin.add(head)
}
