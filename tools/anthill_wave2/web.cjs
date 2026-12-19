const path=require('path'),fs=require('fs'),url=require('url');
const mods=path.resolve(process.argv[2]);
const pp=require(mods+'/puppeteer-core');
(async()=>{
let browser=await pp.launch({executablePath:process.argv[3],headless:true,args:['--allow-file-access-from-files','--enable-unsafe-swiftshader']});
try{
let page=await browser.newPage();
await page.setViewport({width:650,height:550});
page.on('pageerror',e=>console.log(e));page.on('console',m=>console.log(m.text()));
let root=url.pathToFileURL(mods+'/three').href;
fs.writeFileSync('web.html',`<body style="margin:0"><script type="importmap">{"imports":{"three":"${root}/build/three.module.js"}}</script><script type="module">
import * as T from 'three';import {GLTFLoader} from '${root}/examples/jsm/loaders/GLTFLoader.js';
let gl=new T.WebGLRenderer({antialias:true,preserveDrawingBuffer:true});gl.setSize(650,550);document.body.append(gl.domElement);
let g=await new GLTFLoader().loadAsync('./out/hyper_hill_'+location.search.slice(1)+'.glb');g.scene.traverse(o=>{if(o.name.startsWith('Steal_Lock_Cover'))o.visible=false});
let scene=new T.Scene();scene.add(g.scene,new T.HemisphereLight(0xfffafa,0x998877,2.0));
let l=new T.DirectionalLight(0xffeedc,3);l.position.set(-3,4,3);scene.add(l);
let mixer=new T.AnimationMixer(g.scene);mixer.clipAction(g.animations[0]).play();
let cam=new T.OrthographicCamera(-.318,.318,.269,-.269,.01,10);
window.shot=(a,h,w,y,z,t)=>{mixer.setTime(t);cam.zoom=.636/w;cam.updateProjectionMatrix();cam.position.set(Math.sin(a),h+y,Math.cos(a)+z);cam.lookAt(0,y,z);gl.render(scene,cam)};
window.cast=(top,z)=>{
let meshes=[]; g.scene.traverseVisible(o=>{if(o.isMesh&&!o.name.startsWith('Worker'))meshes.push(o)});
let hits=[];
for(let x of [-.012,0,.012])for(let y of [-.012,0,.012]){
let ray=new T.Raycaster(new T.Vector3(x,top?.6:.09+y,top?z+y:.53),new T.Vector3(0,top?-1:0,top?0:-1));
let h=ray.intersectObjects(meshes,false)[0];hits.push([h.object.name,top?h.point.y:h.point.z])}
return hits};
window.ready=true;</script>`);
for(let [i,name] of 'sodacan tennisball masonjar igloo pumpkin sandcastle'.split(' ').entries()){
await page.goto(url.pathToFileURL(path.resolve('web.html')).href+'?'+name);
await page.waitForFunction('window.ready');
for(let [j,k] of [[-.16,.16,.31,.111,.21,3],[.18,3.3,.35,.38,0,7]].entries()){
await page.evaluate(args=>window.shot(...args),k);
await page.screenshot({path:'web'+i+j+'.png'});
let hits=await page.evaluate(([j,z])=>window.cast(j,z),[j,i==5?-.027:0]);
console.log(name,j,JSON.stringify(hits));if(hits.some(h=>h[0]!=(j?"Steal_Opening":"Main_Entry_Tunnel")||h[1]>(j?.35:.135)))process.exitCode=1;
}
}
}finally{await browser.close()}
})();
