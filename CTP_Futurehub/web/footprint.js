import {DrawingController,setTick} from './drawing-controller.js';
import {normalizeBar} from './market-data.js';
import {VisibleProfile,ImbalanceExtensions,profileWidth} from './profile-plugin.js';
import {FootprintSeries,grouped,findImbalances} from './footprint-plugin.js';
const $=s=>document.querySelector(s),bars=new Map();
let ws,retry=0,reconnectTimer;
const chart=LightweightCharts.createChart($('#chart'),{autoSize:true,layout:{background:{color:'#101b29'},textColor:'#9aadc3',fontSize:11,attributionLogo:true},grid:{vertLines:{color:'#1d2d40'},horzLines:{color:'#1d2d40'}},rightPriceScale:{scaleMargins:{top:.1,bottom:.1}},timeScale:{timeVisible:true,secondsVisible:false,barSpacing:120,rightOffset:1,minBarSpacing:6,shiftVisibleRangeOnNewBar:false,tickMarkFormatter:t=>new Date(t*1000).toLocaleTimeString('zh-CN',{timeZone:'UTC',hour:'2-digit',minute:'2-digit',hour12:false})},localization:{timeFormatter:t=>new Date(t*1000).toLocaleString('zh-CN',{timeZone:'UTC',hour12:false})}});
const series=chart.addCustomSeries(new FootprintSeries());
series.priceScale().applyOptions({scaleMargins:{top:.08,bottom:.08}});
const volumeSeries=chart.addSeries(LightweightCharts.HistogramSeries,{priceFormat:{type:'volume'},priceLineVisible:false,lastValueVisible:false},1);
chart.panes()[0].setStretchFactor(85);chart.panes()[1].setStretchFactor(15);
const profile=new VisibleProfile(chart,series,()=>sorted());series.attachPrimitive(profile);
const imbalanceOptions=()=>({showImbalance:$('#imbalance').checked,imbalanceRatio:Number($('#imbalance-ratio').value),stackedLevels:Number($('#stack-levels').value)});
const extensionOptions=()=>({...imbalanceOptions(),rowsPerLevel:Number($('#group').value),showExtensions:$('#extensions').checked && $('#bubble-mode').value!=='only',extensionMode:$('#extension-mode').value});
const extensions=new ImbalanceExtensions(chart,series,()=>sorted(),extensionOptions);series.attachPrimitive(extensions);
let volumeTimes='';
function syncVolume(force=false){const rows=sorted(),key=rows.map(b=>b.time).join(',');const data=b=>({time:b.time,value:b.totalVolume,color:b.close>=b.open?'#58d3b580':'#f58c9b80'});if(force||key!==volumeTimes){volumeSeries.setData(rows.map(data));volumeTimes=key;}else if(rows.length)volumeSeries.update(data(rows.at(-1)));profile.refresh();extensions.refresh();}
chart.timeScale().subscribeVisibleLogicalRangeChange(()=>profile.refresh());

const drawingTool=new DrawingController(chart,series,volumeSeries,sorted);
function sorted(){return [...bars.values()].sort((a,b)=>a.time-b.time);}
function merge(rows){for(const raw of rows){const bar=normalizeBar(raw);const old=bars.get(bar.time);if(!old||bar.revision>=old.revision)bars.set(bar.time,bar);}}
function summary(){syncVolume();const last=sorted().at(-1);if(!last)return;$('#last').textContent=last.close.toFixed(2);$('#volume').textContent=last.totalVolume;$('#delta').textContent=(last.delta>0?'+':'')+last.delta;$('#delta').style.color=last.delta>=0?'#58d3b5':'#f58c9b';$('#revision').textContent=last.revision;$('#count').textContent=bars.size;$('#updated').textContent=`行情 ${new Date(last.lastEvent||last.time*1000).toISOString().slice(5,19).replace('T',' ')} · ${last.closed?'已结束':'当前柱'}`;}
function latest(){
  const width=chart.timeScale().width();
  if(!width || !bars.size)return;
  const reserved=$('#range-volume').checked ? profileWidth(width)+6 : 6;
  const footprintWidth=$('#bar-volume').checked || $('#bar-delta').checked ? Number($("#bar-width").value) : 76;
  const mode=$('#bubble-mode').value;
  const targetWidth=mode==='overlay' ? footprintWidth+76 : mode==='only' ? 110 : footprintWidth;
  const visible=Math.max(1,Math.round((width-reserved)/targetWidth));
  const spacing=(width-reserved)/visible;
  chart.timeScale().setVisibleLogicalRange({
    from:bars.size-visible-.5,
    to:bars.size-.5+reserved/spacing
  });
}
function resetData(rows){const range=chart.timeScale().getVisibleRange();merge(rows);series.setData(sorted());syncVolume(true);if(range&&!$('#follow').checked)chart.timeScale().setVisibleRange(range);summary();}
$('#group').onchange=()=>{series.applyOptions({rowsPerLevel:Number($('#group').value)});extensions.refresh();};
for(const id of ['imbalance','imbalance-ratio','stack-levels'])$('#'+id).onchange=()=>{series.applyOptions(imbalanceOptions());extensions.refresh();};
for(const id of ['extensions','extension-mode'])$('#'+id).onchange=()=>extensions.refresh();
function updateBarProfiles(){
  series.applyOptions({
    showBarVolume:$('#bar-volume').checked,
    showBarDelta:$('#bar-delta').checked
  });
  if($('#follow').checked)latest();
}
$('#bar-volume').onchange=updateBarProfiles;
$('#bar-delta').onchange=updateBarProfiles;
$('#range-volume').onchange=()=>{
  if($('#range-volume').checked && !profile.requestUpdate)series.attachPrimitive(profile);
  else if(!$('#range-volume').checked && profile.requestUpdate)series.detachPrimitive(profile);
  if($('#follow').checked)latest();
};
const bubbleMode=$('#bubble-mode');
const bubbleToggle=$('#bubble-toggle');
let previousBubbleMode='overlay';
bubbleToggle.onclick=()=>{
  bubbleMode.value=bubbleMode.value==='off' ? previousBubbleMode : 'off';
  bubbleMode.dispatchEvent(new Event('change',{bubbles:true}));
};
function updateBubbles(){
  const hidden=bubbleMode.value==='off';
  if(!hidden)previousBubbleMode=bubbleMode.value;
  bubbleToggle.textContent=hidden?'开启气泡':'关闭气泡';
  series.applyOptions({
    bubbleMode:$('#bubble-mode').value,
    bubbleMin:Math.max(1,$('#bubble-min').valueAsNumber || 1),
    bubbleScale:Number($('#bubble-size').value)/100,
    bubbleOpacity:1-Number($('#bubble-opacity').value)/100
  });
}
for(const id of ['bubble-min','bubble-size','bubble-opacity']){
  $('#'+id).oninput=updateBubbles;
}
$('#bubble-mode').onchange=()=>{
  updateBubbles();
  extensions.refresh();
  if($('#follow').checked)latest();
};
updateBubbles();
$('#numbers').onchange=()=>series.applyOptions({showNumbers:$('#numbers').checked});
const controls=[...document.querySelectorAll('aside input,aside select,#group')];
const preferencesKey='footprint:settings:v1:'+new URLSearchParams(location.search).get('symbol');
const defaults=Object.fromEntries(controls.map(el=>[el.id,el.type==='checkbox'?el.checked:el.value]));
if(matchMedia('(max-width: 600px)').matches)defaults['range-volume']=false;
function applySettings(values){
  for(const el of controls){
    if(!(el.id in values))continue;
    if(el.type==='checkbox')el.checked=values[el.id];
    else el.value=values[el.id];
  }
  for(const el of controls){
    if(el.id!=='bubbles' && el.id!=='bubble-mode')el.onchange?.();
  }
  bubbleMode.onchange();
  renderSettings();
}
function renderSettings(){
  drawingTool.redraw();
  for(const output of document.querySelectorAll('output')){
    output.value=document.getElementById(output.getAttribute('for')).value;
  }
  series.applyOptions({
    fontLimit:Number($('#font-limit').value),
    profilePower:Number($('#contrast').value),
    highlight:Number($('#highlight').value)/100,
    showPoc:$('#poc').checked,
    showStacked:$('#stacked').checked
  });
  const visible=$('#grid').checked;
  chart.applyOptions({grid:{vertLines:{visible},horzLines:{visible}}});
  const histogram=$('#histogram').checked;
  volumeSeries.applyOptions({visible:histogram});
  if(chart.panes().length>1){
    chart.panes()[1].setStretchFactor(histogram?15:0.01);
  }
  $('#bubbles').checked=bubbleMode.value!=='off';
  $('.ticker .gold').hidden=!$('#poc').checked;
  const settings=Object.fromEntries(controls.map(el=>[el.id,el.type==='checkbox'?el.checked:el.value]));
  try{localStorage.setItem(preferencesKey,JSON.stringify(settings));}
  catch{$('#message').textContent='设置仅本次生效';}
}
$('#bubbles').onchange=()=>bubbleToggle.click();
for(const el of controls){
  el.addEventListener('change',renderSettings);
  if(el.type==='range')el.addEventListener('input',()=>{
    renderSettings();
    if(el.id==='bar-width')latest();
  });
}
$('#defaults').onclick=()=>applySettings(defaults);
try{applySettings({...defaults,...JSON.parse(localStorage.getItem(preferencesKey))});}
catch{applySettings(defaults);}
function panel(name){
  for(const id of ['layers','settings','help']){
    $('#'+id).hidden=id!==name;
    $('#show-'+id).setAttribute('aria-expanded',String(id===name));
  }
}
for(const id of ['layers','settings','help']){
  $('#show-'+id).onclick=()=>panel($('#'+id).hidden?id:null);
}
document.querySelectorAll('[data-close]').forEach(button=>button.onclick=()=>panel(null));
document.addEventListener('pointerdown',e=>{
  if(!e.target.closest('aside,#show-layers,#show-settings,#show-help'))panel(null);
});
document.addEventListener('keydown',e=>{if(e.key==='Escape')panel(null);});
$('#fullscreen').onclick=async()=>{
  try{
    if(document.fullscreenElement)await document.exitFullscreen();
    else await document.documentElement.requestFullscreen();
  }catch{$('#message').textContent='当前浏览器限制全屏，请用 F11';}
};
document.addEventListener('fullscreenchange',()=>{
  const label=document.fullscreenElement?'退出全屏':'全屏';
  $('#fullscreen').title=label;
  $('#fullscreen').setAttribute('aria-label',label);
});
chart.timeScale().subscribeSizeChange(()=>{
  if($('#follow').checked)requestAnimationFrame(latest);
});
let messageTimer;
new MutationObserver(()=>{
  clearTimeout(messageTimer);
  if($('#message').textContent)messageTimer=setTimeout(()=>$('#message').textContent='',3500);
}).observe($('#message'),{childList:true});


$('#note form').addEventListener('submit',event=>{
  if(event.submitter?.value==='ok' && !$('#note-value').value.trim())event.preventDefault();
});
$('#follow').onchange=()=>{if($('#follow').checked)latest();};
$('#reset').onclick=()=>{$('#follow').checked=true;latest();};
$('#older').onclick=async()=>{const button=$('#older');button.disabled=true;try{const before=sorted()[0].time;const response=await fetch(`/api/footprint?symbol=${symbol}&before=${before}&limit=30`);if(!response.ok)throw new Error('历史请求失败');const msg=await response.json();resetData(msg.bars);$('#message').textContent=`已补齐 ${msg.bars.length} 根历史柱`;button.disabled=!msg.hasMore;}catch(e){$('#message').textContent=e.message;button.disabled=false;}};
chart.subscribeCrosshairMove(param=>{const tooltip=$('#tooltip'),bar=param.seriesData.get(series);if(!bar||!param.point||param.paneIndex>0||drawingTool.mode!=='browse'||drawingTool.drag||drawingTool.selected>=0){tooltip.hidden=true;return;}const price=series.coordinateToPrice(param.point.y),step=bar.priceTick*Number($('#group').value),base=Math.floor((price+bar.priceTick/2)/step)*step;const rows=bar.levels.filter(r=>r.price>=base-1e-6&&r.price<base+step-1e-6),buy=rows.reduce((s,r)=>s+r.buyVolume,0),sell=rows.reduce((s,r)=>s+r.sellVolume,0);tooltip.replaceChildren();for(const text of [`${new Date(bar.time*1000).toLocaleTimeString("zh-CN",{timeZone:"UTC",hour12:false})} · 北京时间`,`价格档 ${base.toFixed(2)} · 卖 ${sell} / 买 ${buy}`,`本档成交量 ${sell+buy} · Delta ${buy-sell>0?"+":""}${buy-sell}`,`整柱成交量 ${bar.totalVolume} · Delta ${bar.delta}`]){const line=document.createElement('div');line.textContent=text;tooltip.append(line);}const analysis=findImbalances(grouped(bar,Number($('#group').value)),Number($('#group').value),imbalanceOptions());const row=analysis.rows.find(r=>Math.abs(r.level*bar.priceTick-base)<1e-6);if($('#imbalance').checked&&row){const line=document.createElement('div');line.textContent=`对角失衡：${row.buyImbalance?'买方 ':''}${row.sellImbalance?'卖方':''}${!row.buyImbalance&&!row.sellImbalance?'无':''}`;tooltip.append(line);}for(const zone of extensions.zones){
  if(bar.time<zone.startTime || (zone.endTime!==null && bar.time>zone.endTime))continue;
  if(price<zone.low || price>zone.high)continue;
  const line=document.createElement('div');
  const status=zone.status==='active'?'延伸中':zone.status==='touched'?'已触碰':'已突破';
  line.textContent=`${zone.side==='buy'?'买':'卖'}失衡区 ×${zone.count} · ${status}`;
  tooltip.append(line);
}
if($('#bubble-mode').value!=='off'){
  const minimum=Number($('#bubble-min').value);
  const matches=(bar.trades||[]).filter(t=>t.volume>=minimum && t.price>=base-1e-6 && t.price<base+step-1e-6);
  for(const trade of matches.slice(-4)){
    const line=document.createElement('div');
    line.className=trade.side;
    const time=new Date(trade.timeMs).toLocaleTimeString('zh-CN',{hour12:false,timeZone:'UTC'});
    line.textContent=`${time} 估算${trade.side==='buy'?'买':'卖'} ${trade.volume} 手 @ ${trade.price.toFixed(2)}`;
    tooltip.append(line);
  }
}
tooltip.style.left=param.point.x<chart.timeScale().width()/2?'auto':'10px';
tooltip.style.right=param.point.x<chart.timeScale().width()/2?'60px':'auto';
tooltip.hidden=false;});
// Dragging/zooming explicitly leaves follow mode; incoming bars then preserve the view.
$('#chart').addEventListener('wheel',()=>{$('#follow').checked=false;},{passive:true});
$('#chart').addEventListener('pointerdown',()=>{$('#follow').checked=false;});
window.addEventListener('pagehide',()=>{clearTimeout(reconnectTimer);if(ws){ws.onclose=null;ws.close();}drawingTool.remove();chart.remove();});

const symbol=new URLSearchParams(location.search).get('symbol');
let bubbleTimer,firstLoad=true,sequence=0;
const spans=new Map(),liveTrades=new Map();
async function get(path){
 const r=await fetch('/api/'+path,{signal:AbortSignal.timeout(16000)});
 if(!r.ok)throw Error('数据暂不可用');
 return r.json();
}
function schedule(){
 clearTimeout(bubbleTimer);
 bubbleTimer=setTimeout(loadTrades,250);
}
async function loadTrades(){
 if(bubbleMode.value==='off')return;
 const range=chart.timeScale().getVisibleRange();
 if(!range)return;
 const min=Math.max(1,Number($('#bubble-min').value)||1);
 const blocks=new Set(sorted().filter(b=>b.time>=range.from&&b.time<=range.to).map(b=>Math.floor(b.time/1800)*1800));
 let redraw=false;
 for(const from of blocks){
  const old=spans.get(from);
  if(old?.pending||old?.min<=min)continue;
  if(bubbleMode.value==='off')break;
  spans.set(from,{pending:true});
  try{
   const {trades}=await get('bubbles?symbol='+symbol+'&from='+from+'&to='+(from+1800)+'&min='+min);
   spans.set(from,{min});
   if(Number($('#bubble-min').value)<min)schedule();
   for(const b of bars.values())if(b.time>=from&&b.time<from+1800){
    b.trades=trades.filter(x=>Math.floor(x.timeMs/60000)*60===b.time&&!liveTrades.has(x.timeMs));
    for(const [t,rows] of liveTrades)if(Math.floor(t/60000)*60===b.time)b.trades.push(...rows);
   }
   redraw=true;
  }catch{spans.delete(from);$('#message').textContent='气泡数据待恢复';}
 }
 if(redraw){series.setData(sorted());if($('#follow').checked)latest();}
}
chart.timeScale().subscribeVisibleLogicalRangeChange(schedule);
for(const k of ['bubble-mode','bubble-min','bubbles'])$('#'+k).addEventListener('change',schedule);
function update(msg){
 if(msg.type==='status'){
  const label={idle:'休市',disconnected:'订阅中断',stale:'等待行情',live:'更新中'};
  $('#status').textContent=(label[msg.data]||msg.data)+(msg.gap?' · 缺口待核对':'')+(!msg.database?' · 历史不可用':'');
  if(msg.gapFrom)$('#status').textContent+=' '+[msg.gapFrom,msg.gapTo].map(t=>new Date(t).toISOString().slice(11,19)).join('–');
  $('#status').classList.toggle('warn',msg.gap||msg.data!=='live');
  return;
 }
 if(msg.type==='depth_snapshot'){
  $('#depth').innerHTML='<tr><th>买价</th><th>买量</th><th>卖价</th><th>卖量</th></tr>'+msg.rows.map(row=>'<tr>'+row.map((x,i)=>'<td>'+(x==null?'—':i%2?x:x.toFixed(2))+'</td>').join('')+'</tr>').join('');
  return;
 }
 if(msg.type==='bar_remove'){bars.delete(msg.time);series.setData(sorted());summary();return;}
 if(msg.type==='bubble_update'){
  const b=bars.get(Math.floor(msg.timeMs/60000)*60);
  if(!b)return;
  liveTrades.set(msg.timeMs,msg.trades);
  if(liveTrades.size>1500)liveTrades.delete(liveTrades.keys().next().value);
  b.trades=[...(b.trades||[]).filter(x=>x.timeMs!==msg.timeMs),...msg.trades];
  if(bubbleMode.value!=='off'){
   if(b.time===sorted().at(-1).time)series.update(b);else series.setData(sorted());
  }
  return;
 }
 if(!msg.bar)return;
 const b=normalizeBar(msg.bar),prev=bars.get(b.time);
 if(prev&&prev.revision>=b.revision)return;
 if(msg.type==='bar_patch'){
  if(!prev||prev.revision!==msg.base){ws.close();return;}
  const levels=new Map(prev.levels.map(x=>[x.level,x]));
  for(const k of b.removed)levels.delete(k);
  for(const row of b.levels)levels.set(row.level,row);
  b.levels=[...levels.values()].sort((a,b)=>a.level-b.level);
 }
 b.trades=prev?.trades||[];
 bars.set(b.time,b);
 if(b.time===sorted().at(-1).time)series.update(b);
 else {series.setData(sorted());syncVolume(true);}
 summary();
 if(!prev&&$('#follow').checked)latest();
 if(msg.type==='bar_replace'&&!msg.received){spans.delete(Math.floor(b.time/1800)*1800);schedule();}
 if(msg.received)requestAnimationFrame(()=>requestAnimationFrame(()=>window.dispatchEvent(new CustomEvent('gateway-draw',{detail:Date.now()-msg.received}))));
}
function connect(){
 const id=++sequence,pending=[];
 let ready=false;
 ws=new WebSocket('ws://'+location.host+'/ws?symbol='+symbol);
 ws.onmessage=e=>{const msg=JSON.parse(e.data);if(ready)update(msg);else pending.push(msg);};
 ws.onopen=async()=>{
  try{
   const data=await get('footprint?symbol='+symbol+'&limit=500');
   if(sequence!==id||ws.readyState!==1)return;
   const tick=data.bars.at(-1)?.priceTick||.01;
   setTick(tick);
   series.applyOptions({priceFormat:{type:'price',precision:String(tick).split('.')[1]?.length||0,minMove:tick}});
   const prior=!firstLoad&&!$('#follow').checked?chart.timeScale().getVisibleLogicalRange():null;
   for(const b of bars.values())b.revision=-1;
   resetData(data.bars);
   ready=true;retry=0;spans.clear();liveTrades.clear();
   for(const msg of pending)update(msg);
   pending.length=0;
   if(prior)chart.timeScale().setVisibleLogicalRange(prior);
   if(firstLoad||$('#follow').checked){$('#follow').checked=true;latest();}
   firstLoad=false;schedule();
  }catch(err){console.warn(err);ws.close();}
 };
 ws.onclose=()=>{
  $('#status').textContent='连接中断 · 保留画面，正在重连';
  reconnectTimer=setTimeout(connect,Math.min(10000,500*2**retry++));
 };
}
async function boot(){
 try{
  const list=await get('contracts');
  if(!list.symbols.includes(symbol)){location.replace('/?symbol='+list.symbols[0]);return;}
  const select=$('#contract');
  for(const s of list.symbols)select.add(new Option(s,s,s===symbol,s===symbol));
  select.onchange=()=>location.assign('/?symbol='+select.value);
  $('#source').textContent=list.replay?'历史回放':'DolphinDB';
  connect();
 }catch{$('#status').textContent='等待服务';setTimeout(boot,2000);}
}
boot();
