'use strict';
const $ = id => document.getElementById(id);
if (location.protocol !== 'file:' && !location.pathname.includes('/EP2/docs/')) {
  $('overview').href = 'https://yingwujun.github.io/Arena_game/';
}
const {roster,table,maps,games,front,clocks} = ARENA;
const keys = table.map(t => t.seat);
const label = k => roster[k]?.name || ({strong:'强档',hydrogen:'Hydrogen'}[k] ?? k);
const money = n => n == null ? '—' : '¥' + n.toFixed(2);
const rate = n => (n * 100).toFixed(2) + '%';
const seatButton = k => '<button data-seat="'+k+'">'+label(k)+'</button>';
function grid(id, heads, items) {
  $(id).innerHTML = '<thead><tr>'+heads.map(h=>'<th>'+h+'</th>').join('')+'</tr></thead><tbody>'+
    items.map(row=>'<tr>'+row.map(c=>'<td>'+c+'</td>').join('')+'</tr>').join('')+'</tbody>';
}
function ranking() {
  const by = $('sort').value;
  const value = t => by === 'ffa' ? t.ffa[0] : ['api','sub'].includes(by) ? -(t[by] ?? Infinity) : t[by];
  const ordered = [...table].sort((a,b) => value(b)-value(a));
  grid('rank',['综合名次','参赛模型','综合分','单挑分','单挑胜/平/负','对强档','混战冠军','夺冠率','API 等价','订阅折算'],
    ordered.map(t => {
      const p = roster[t.seat];
      return [keys.indexOf(t.seat)+1,seatButton(t.seat)+'<small>'+p.model+' · '+p.effort+'</small>',
        '<strong>'+t.score.toFixed(2)+'</strong>',t.points.toFixed(2),t.duel.join('/'),t.strong.join('/'),
        t.ffa[0],rate(t.ffa[0]/660),money(t.api),money(t.sub)];
    }));
}
$('sort').onchange = ranking;
ranking();
for (const [m,title] of Object.entries(maps)) {
  $('terrain').add(new Option(title,m));
  if (m !== 'four_winds') $('battlefield').add(new Option(title,m));
}
for (const k of [...keys,'strong','hydrogen']) {
  for (const id of ['seat','other']) $(id).add(new Option(label(k),k));
}
function matrix() {
  const m = $('battlefield').value;
  const wins = Object.fromEntries(keys.map(k=>[k,Object.fromEntries(keys.map(j=>[j,0]))]));
  for (const [,map,,players,w] of games.main) {
    if (players.length !== 2 || (m && map !== m) || w < 0) continue;
    wins[players[w]][players[1-w]]++;
  }
  grid('matrix',['胜率',...keys.map(label)],keys.map(a=>[label(a),...keys.map(b=>{
    if (a === b) return '—';
    const n = m ? 10 : 60, v = wins[a][b]/n;
    const color = (v >= .5 ? '49,155,128,' : '191,82,77,') + (.16+Math.abs(v-.5)*1.3);
    return '<button data-seat="'+a+'" data-other="'+b+'" style="background:rgba('+color+')" title="'+
        label(a)+' 对 '+label(b)+' · '+wins[a][b]+' 胜 / '+n+' 局">'+(100*v).toFixed(1)+'%</button>';
  })]));
}
$('battlefield').onchange=matrix;
matrix();
grid('styles',['选手','打法','首个兵种','R90 采集场均值','首城回合','距主城','首次控地回合','常规图胜场','双城胜场'],
  table.map(t=>{
    const s=t.strategy;
    return [seatButton(t.seat),s[1],s[7],s[6],s[9]||'—',s[10]||'—',s[12]||'—',s[4],s[5]];
  }));
grid('timeline',['选手','时间轴 · 白线标记第 60 分钟','弱档','强档','混战','有效练习','交卷'],
  keys.map(k=>{
    const t=clocks[k];
    const bars=t.blocks.map(([a,b,c])=>'<i class="'+c+'" style="width:'+((b-a)/45)+'%"></i>').join('');
    const played=Object.values(t.tally).flat().reduce((a,b)=>a+b,0);
    return [seatButton(k),'<div class="track">'+bars+'</div>',...['weak','strong','ffa'].map(m=>t.tally[m].join('/')),played,t.clock];
  }));
function scatter() {
  const by=$('basis').value;
  const pts=table.filter(t=>t[by]!=null);
  const lo=Math.floor(Math.log10(Math.min(...pts.map(p=>p[by]))));
  const hi=Math.ceil(Math.log10(Math.max(...pts.map(p=>p[by]))));
  const x=v=>55+870*(Math.log10(v)-lo)/(hi-lo), y=v=>325-2.85*v;
  const txt=(a,b,s,align='start')=>'<text x="'+a+'" y="'+b+'" fill="#cbd7e4" text-anchor="'+align+'" font-size="14">'+s+'</text>';
  let html='';
  for(let i=0;i<=100;i+=20) {
    html+='<path d="M55 '+y(i)+'h870" stroke="#314354"/>'+txt(42,y(i)+5,i,'end');
  }
  for(let i=lo;i<=hi;i++) html+=txt(x(10**i),352,'¥'+10**i,'middle');
  const path=front[by].map(k=>pts.find(t=>t.seat===k)).map(t=>[x(t[by]),y(t.score)].join(',')).join(' ');
  html+='<polyline points="'+path+'" fill="none" stroke="#f1cf84" stroke-width="2"/>';
  const used=[];
  for(const p of pts) {
    const a=x(p[by]),b=y(p.score),name=label(p.seat);
    let d=b-10;
    while(used.some(([u,v])=>Math.abs(u-a)<76 && Math.abs(v-d)<17)) d+=18;
    used.push([a,d]);
    html+='<circle cx="'+a+'" cy="'+b+'" r="5" fill="'+(front[by].includes(p.seat)?'#f1cf84':'#81cafa')+'"><title>'+
      name+' · '+money(p[by])+' · '+p.score.toFixed(2)+' 分</title></circle>'+txt(a+8,d,name);
  }
  $('plot').innerHTML=html;
  $('front').textContent='帕累托前沿　'+front[by].map(k=>label(k)+' '+money(pts.find(p=>p.seat===k)[by])).join('　→　');
}
$('basis').onchange=scatter;
scatter();

const filters=['series','league','seat','other','terrain','decision','query'];
let results=[], page=0, selected='';
const pageSize=24;
function choose(id) {
  selected=id;
  const series=$('series').value;
  $('cmd').value=id?'python scripts/reproduce.py '+(series==='main'?'':'--series '+series+' ')+'--game '+id+' --html':'';
  $('copy').disabled=!id;
  $('copy').textContent='复制命令';
  for(const tr of $('games').querySelectorAll('tbody tr')) tr.classList.toggle('selected',tr.querySelector('button').dataset.id===id);
}
function render() {
  const list=results.slice(page*pageSize,(page+1)*pageSize);
  grid('games',['场次号 · 查看复现命令','地图与种子','按出生点排列','胜者','回合','胜因','硬超时'],
    list.map(([id,m,seed,players,w,last,reason,failed,missed])=>[
      '<button data-id="'+id+'">'+id+'</button>',maps[m]+'<small>'+seed+'</small>',
      players.map(label).join(' / ')+(failed.length?'<small>判负 · '+failed.map(i=>label(players[i])).join(' / ')+'</small>':''),
      '<span class="win">'+(w<0?'平局':label(players[w]))+'</span>',last,
      {base:'最后存活',hp:'基地血差',assets:'资产裁决'}[reason],missed]));
  $('count').textContent='共 '+results.length.toLocaleString()+' 局';
  $('prev').disabled=page===0;
  $('next').disabled=(page+1)*pageSize>=results.length;
  $('page').textContent=(results.length?page+1:0)+' / '+Math.ceil(results.length/pageSize);
  choose(list[0]?.[0]||'');
}
function search() {
  const [series,count,a,b,map,decision,query]=filters.map(id=>$(id).value.trim().toLowerCase());
  results=games[series].filter(([id,m,seed,ps,w,last,r,failed,missed])=>
    (!count||ps.length===+count)&&(!a||ps.includes(a))&&(!b||ps.includes(b))&&
    (!map||map===m)&&(!decision||decision===r||(decision==='forfeit'&&failed.length)||(decision==='timeout'&&missed))&&
    (!query||id.includes(query)||seed.includes(query)));
  page=0;render();
}
function clear() {
  for (const f of filters) $(f).value=f==='series'?'main':'';
}
$('clear').onclick=()=>{clear();search()};
for (const f of filters) $(f).oninput=search;
$('prev').onclick=()=>{page--;render()};
$('next').onclick=()=>{page++;render()};
$('games').onclick=e=>{if(e.target.dataset.id) choose(e.target.dataset.id)};
$('copy').onclick=async()=>{
  try {
    await navigator.clipboard.writeText($('cmd').value);
    $('copy').textContent='已复制';
  } catch {
    $('cmd').select();
    $('copy').textContent='请按 Ctrl+C';
  }
};
document.addEventListener('click',e=>{
  const {seat,other}=e.target.dataset;
  if(!seat) return;
  clear();
  $('seat').value=seat;
  if(other) {
    $('league').value='2';$('other').value=other;$('terrain').value=$('battlefield').value;
  }
  search();
  $('archive').scrollIntoView();
});
search();
