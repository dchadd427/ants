const fs = require('node:fs');
const path = require('node:path');
const validator = require('gltf-validator');
const names = ['bearhed','bearbod','elvished','lunchbox','hairbrush_worn','hairbrush_broken'];
function bounds(data) {
  const end = 20 + data.readUInt32LE(12);
  const json = JSON.parse(data.toString('utf8',20,end));
  const low = [Infinity,Infinity,Infinity], high = low.map(x => -x);
  for (const node of json.nodes) {
    if (node.matrix || node.translation || node.rotation || node.scale) throw Error('Expected baked coordinates');
    for (const p of json.meshes[node.mesh].primitives) {
      const a = json.accessors[p.attributes.POSITION], v = json.bufferViews[a.bufferView];
      if (a.componentType !== 5126 || a.sparse) throw Error('Expected dense float positions');
      const base = end + 8 + (v.byteOffset || 0) + (a.byteOffset || 0);
      for (let i=0; i<a.count; i++) for (let k=0; k<3; k++) {
        const x = data.readFloatLE(base + i*(v.byteStride || 12) + 4*k);
        low[k] = Math.min(low[k],x);
        high[k] = Math.max(high[k],x);
      }
    }
  }
  return [...low,...high];
}
(async () => {
  for (const name of names) {
    const uri = 'hyper_'+name+'.glb';
    const data = fs.readFileSync(path.join(process.env.OUT,uri));
    const {numErrors,numWarnings,messages} = (await validator.validateBytes(new Uint8Array(data),{uri})).issues;
    const box = bounds(data);
    console.log(uri, numErrors, numWarnings, box.map(x=>x.toFixed(6)).join(' '));
    if (numErrors || numWarnings || box[1] !== 0) {
      console.error(messages.filter(m=>m.severity<2).slice(0,3));
      process.exitCode = 1;
    }
    if (!name.startsWith('hairbrush')) {
      const orig = bounds(fs.readFileSync(path.join(process.env.ORIG,uri)));
      if (name==='lunchbox') orig[4]*=.78;
      if (orig.some((x,i)=>Math.abs(x-box[i])>1e-7)) throw Error(uri+' bounds changed');
    }
  }
})().catch(e => {console.error(e); process.exitCode=1;});
