import moves from './moves.json'
export const groups=[
 ['Specialties',[['IdleLookout','Lookout'],['Steal','Raid base'],['StartFire','Start fire'],['Extinguish','Extinguish'],['PlantBomb','Plant bomb'],['DefuseBomb','Defuse bomb']]],
 ['Water and bridges',[['IdleWater','Idle in water'],['Swim','Swim'],['Dive','Dive'],['Surface','Surface'],['Shovel','Build bridge · land'],['ShovelWater','Build bridge · water'],['BridgeDemolishLand','Remove bridge · land'],['BridgeDemolishWater','Remove bridge · water']]],
 ['Base and food',[['Enter','Enter base'],['Hatch','Hatch'],['Harvest','Harvest'],['CarryWalk','Carry lunchbox · walk'],['CarryIdle','Carry lunchbox · idle']]],
 ['Movement and combat',[['Attack','Attack'],['Hit','Take a hit'],['CantGo','Path blocked'],['Blink','Blink · 3D only'],['Stunned','Stunned'],['BlownBack','Knocked back'],['BlownUp','Thrown upward'],['Drown','Drown']]],
 ['Defeat',[['Death1','Fall 1'],['Death2','Fall 2'],['Death3','Fall 3'],['Death4','Burst into smoke']]]
]
export const names=Object.fromEntries(groups.flatMap(([_,entries])=>entries.map(([id])=>[id.toLowerCase(),id])))
export function available(k,clip){return ['Still','Idle','Walk'].includes(clip)||!!moves.bounds[k]?.[clip]}
export function actionList(el,callback){
 const field=el('moreMoves')
 if(!field)return ()=>{}
 function step(offset){
  const last=field.options.length-1
  if(!last)return
  field.selectedIndex=1+((field.selectedIndex||(offset===1?last:1))-1+offset+last)%last
  callback(field.value)
 }
 el('prevMove').onclick=()=>step(-1)
 el('nextMove').onclick=()=>step(1)
 field.oninput=()=>{ if(field.value)callback(field.value) }
 return (k,clip,checking)=>{
  const supported=moves.bounds[k]
  el('actMenu').hidden=!supported
  if(!supported)return
  const id=k+checking
  if(field.dataset.key!==id){
   field.dataset.key=id
   field.replaceChildren(new Option('More animations',''))
   field.options[0].disabled=true
   for(const [title,rows] of groups){
    const group=document.createElement('optgroup')
    group.label=title
    for(const [action,label]of rows){
     if(!supported[action]||checking&&action==='Blink')continue
     group.append(new Option(label,action))
    }
    if(group.children.length)field.append(group)
   }
  }
  field.value=supported[clip]?clip:''
  field.classList.toggle('featured',!!field.value)
 }
}
