import {orderFlow} from './profile-plugin.js';
const flowNames={rangeVP:'固定区间 VP',rangeDelta:'固定区间 Delta',avwap:'锚定 VWAP',flowStats:'区间订单流统计'};
const flowColors={rangeVP:'#87bbff',rangeDelta:'#68dfc8',avwap:'#ffce70',flowStats:'#b8a3ff'};
const $ = selector => document.querySelector(selector);
const storageKey = 'footprint:drawings:' + new URLSearchParams(location.search).get('symbol') + ':1m:v1';
const isBox=type=>type==='long'||type==='short';
const roundPrice=p=>Number((Math.round(p/tick)*tick).toFixed(8));
const names = {long:'多头盈亏',short:'空头盈亏',...flowNames,browse:'浏览',horizontal:'水平线',vertical:'垂直线',ray:'水平射线',
  trend:'趋势线',rectangle:'矩形',text:'文字',measure:'测量尺'};
const twoPoints = new Set(['rectangle','trend','measure','rangeVP','rangeDelta','flowStats']);
let tick = .01; export function setTick(x){ tick=x; }
const distance = (a,b) => Math.hypot(a.x-b.x,a.y-b.y);

function segmentDistance(p,a,b){
  const dx=b.x-a.x, dy=b.y-a.y;
  const t=Math.max(0,Math.min(1,((p.x-a.x)*dx+(p.y-a.y)*dy)/(dx*dx+dy*dy || 1)));
  return distance(p,{x:a.x+t*dx,y:a.y+t*dy});
}

class DrawingLayer {
  constructor(controller,volume){
    this.controller=controller;
    this.volume=volume;
  }
  attached({requestUpdate}){this.redraw=requestUpdate;}
  detached(){this.redraw=null;}
  updateAllViews(){}
  paneViews(){return [this];}
  zOrder(){return 'top';}
  renderer(){return this;}
  draw(target){
    target.useMediaCoordinateSpace(({context,mediaSize})=>{
      this.controller.paint(context,mediaSize,this.volume);
    });
  }
}

export class DrawingController {
  constructor(chart,series,volumeSeries,getBars){
    Object.assign(this,{chart,series,volumeSeries,getBars});
    this.element=$('#chart');
    this.scale=chart.timeScale();
    this.mode='browse';
    this.items=[];
    this.flowHits=new Map();
    this.undo=[];
    this.redo=[];
    this.selected=-1;
    this.locked=false;
    this.visible=true;
    this.events=new AbortController();
    try{
      const saved=JSON.parse(localStorage.getItem(storageKey));
      if(Array.isArray(saved))this.items=saved.filter(item=>item?.a && item.type in names);
    }catch{this.warnStorage();}
    this.main=new DrawingLayer(this,false);
    this.volume=new DrawingLayer(this,true);
    series.attachPrimitive(this.main);
    volumeSeries.attachPrimitive(this.volume);
    this.bind();
    this.refresh();
  }
  warnStorage(){ $('#message').textContent='浏览器存储不可用，标注仅本次有效'; }
  save(){
    try{localStorage.setItem(storageKey,JSON.stringify(this.items));}
    catch{this.warnStorage();}
  }
  redraw(){
    this.main.redraw?.();
    this.volume.redraw?.();
  }
  refresh(){
    document.querySelectorAll('[data-tool]').forEach(button=>{
      button.setAttribute('aria-pressed',button.dataset.tool==='position'?isBox(this.mode):button.dataset.tool===this.mode);
    });
    const item=this.items[this.selected];
    const hintBox=$('#flow-hint');
    hintBox.hidden=!flowNames[this.mode];
    hintBox.textContent=this.mode==='avwap'?'单击起始柱，向后计算锚定 VWAP':this.mode==='flowStats'?'拖动框选时间与价格范围':'拖动选择起止分钟，包含两端整柱';
    if(!flowNames[item?.type] || !this.visible)$('#flow-summary').hidden=true;
    $('#editor').hidden=!item && this.mode==='browse';
    if(isBox(this.mode)){
      hintBox.hidden=false;
      hintBox.textContent=names[this.mode]+' · 单击入场或横拖定宽，拖动上下边调整止盈止损';
    }
    const direction=isBox(item?.type)?item.type:this.mode;
    const flip=$('#rr-flip');
    flip.hidden=!isBox(direction);
    flip.textContent=direction==='long'?'多头 ⇄':'空头 ⇄';
    flip.style.color=direction==='long'?'#55dabb':'#ff8294';
    $('#rr-fields').hidden=!isBox(item?.type);
    if(isBox(item?.type)){
      for(const key of ['entry','target','stop','lots']){
        const field=$('#rr-'+key);
        field.step=key==='lots'?1:tick;
        field.value=key==='entry'?item.a.price:item[key];
      }
    }
    $('#edit-text').hidden=item?.type!=='text';
    $('#delete-one').hidden=!item;
    $('#undo-drawing').disabled=!this.undo.length || this.locked;
    $('#redo-drawing').disabled=!this.redo.length || this.locked;
    $('#clear-drawings').disabled=!this.items.length || this.locked || !this.visible;
    $('#visibility').setAttribute('aria-pressed',!this.visible);
    $('#drawings').checked=this.visible;
    for(const button of document.querySelectorAll('[data-tool]:not([data-tool="browse"])'))button.disabled=this.locked;
    $('#lock').setAttribute('aria-pressed',this.locked);
    $('#magnet').setAttribute('aria-pressed',$('#snap-mode').value!=='off');
    const hint=this.locked?'已锁定':!this.visible?'已隐藏':this.preview?'选择终点':names[item?.type || this.mode];
    $('#drawing-status').textContent=hint+' · '+this.items.length+' 个标注';
    this.element.classList.toggle('drawing',this.mode!=='browse');
    this.redraw();
  }
  cancel(){
    if(this.drag)this.items=this.drag.before;
    this.drag=this.preview=this.anchor=this.down=null;
    this.selected=-1;
    this.mode='browse';
    this.refresh();
  }
  commit(next,selection=-1){
    this.undo.push(this.items);
    if(this.undo.length>100)this.undo.shift();
    this.redo=[];
    this.items=next;
    this.save();
    this.cancel();
    this.select(selection);
  }
  history(from,to){
    if(this.locked || !from.length)return;
    this.cancel();
    to.push(this.items);
    this.items=from.pop();
    this.save();
    this.refresh();
  }
  select(index){
    this.selected=index;
    const item=this.items[index];
    if(item){
      $('#tooltip').hidden=true;
      $('#drawing-color').value=item.color;
      $('#drawing-width').value=item.width;
      $('#drawing-style').value=item.style;
    }
    this.refresh();
  }
  change(patch){
    if(this.selected<0 || this.locked)return;
    const next=this.items.slice();
    next[this.selected]={...next[this.selected],...patch};
    this.commit(next,this.selected);
  }
  deleteSelected(){
    if(this.selected>=0 && !this.locked)this.commit(this.items.filter((_,i)=>i!==this.selected));
  }
  activate(mode){
    this.cancel();
    if(mode!=='browse'){
      if(this.locked)return;
      this.visible=true;
      if(flowNames[mode]){
        $('#flow-visible').checked=true;
        $('#drawing-color').value=flowColors[mode];
      }
      $('#follow').checked=false;
      $('#tooltip').hidden=true;
    }
    this.mode=mode;
    this.refresh();
  }
  textDialog(point){
    const field=$('#note-value'), dialog=$('#note');
    field.value=point?'':this.items[this.selected].text;
    dialog.returnValue='';
    dialog.onclose=()=>{
      const text=field.value.trim();
      if(dialog.returnValue!=='ok' || !text){if(point)this.cancel();return;}
      if(point)this.add({type:'text',a:point,text});
      else this.change({text});
    };
    dialog.showModal();
    field.select();
  }
  add(data){
    const item={...data,color:$('#drawing-color').value,width:Number($('#drawing-width').value),style:$('#drawing-style').value};
    this.commit([...this.items,item],this.items.length);
  }
  // Keep the real candle timestamp and a fractional offset in chart columns.
  // Lunch, overnight and missing minutes occupy no extra screen columns.
  anchorAt(bars,logical,price){
    const index=Math.max(0,Math.min(bars.length-1,Math.round(logical)));
    return {time:bars[index].time,offset:logical-index,price};
  }
  logicalAt(point,bars=this.frameBars){
    let lo=0,hi=bars.length;
    while(lo<hi){
      const mid=(lo+hi)>>>1;
      if(bars[mid].time<point.time)lo=mid+1;
      else hi=mid;
    }
    let index=lo;
    if(!lo)index=(point.time-bars[0].time)/60;
    else if(lo===bars.length)index=lo-1+(point.time-bars.at(-1).time)/60;
    else if(bars[lo].time!==point.time){
      const start=bars[lo-1].time;
      index=lo-1+(point.time-start)/(bars[lo].time-start);
    }
    return index+(point.offset??0);
  }
  spacing(){
    return this.scale.options().barSpacing;
  }
  point(p,magnet=true){
    const bars=this.getBars();
    const spacing=this.spacing();
    if(!spacing)return null;
    const logical=(p.x-this.scale.logicalToCoordinate(0))/spacing;
    let price=this.series.coordinateToPrice(p.y);
    if(!bars.length || logical===null || price===null)return null;
    const index=Math.round(logical);
    const bar=bars[index];
    let column=logical;
    const mode=$('#snap-mode').value;
    if(magnet && mode!=='off'){
      const strong=mode==='strong';
      if(bar && (strong || Math.abs(this.scale.logicalToCoordinate(index)-p.x)<9))column=index;
      const candidates=bar?[bar.high,bar.low,bar.open,bar.close,...bar.levels.map(row=>row.price)]:[];
      const near=candidates.sort((a,b)=>Math.abs(price-a)-Math.abs(price-b))[0];
      if(near!==undefined && Math.abs(this.series.priceToCoordinate(near)-p.y)<=9)price=near;
      else if(strong)price=Math.round(price/tick)*tick;
    }
    const type=this.drag?this.items[this.drag.index].type:this.mode;
    if(magnet && flowNames[type]){
      const clamped=Math.min(bars.length-1,Math.max(0,index));
      column=clamped;
      if(type==='flowStats')price=Math.round(price/tick)*tick;
    }
    return this.anchorAt(bars,column,price);
  }
  pixel(point){
    return {x:this.scale.logicalToCoordinate(0)+this.logicalAt(point)*this.spacing(),
      y:this.series.priceToCoordinate(point.price)};
  }
  positionBox(type,start,end){
    const {width,height}=this.bounds, side=type==='long'?1:-1;
    const a=this.point(start), price=roundPrice(a.price);
    const unit=Math.abs(this.series.priceToCoordinate(price+tick)-this.series.priceToCoordinate(price));
    const y=this.series.priceToCoordinate(price);
    const space=Math.min(side>0?y:height-y,2*(side>0?height-y:y));
    const risk=Math.max(1,Math.round(Math.min(65,space*.35)/unit));
    let x=end.x;
    if(Math.abs(x-start.x)<25)x=start.x+(start.x<width*.6?1:-1)*Math.min(280,width*.45);
    const b=this.point({x:Math.max(0,Math.min(width,x)),y:start.y},false);
    return {type,a:{...a,price},b:{...b,price},lots:1,
      target:roundPrice(price+side*2*risk*tick),stop:roundPrice(price-side*risk*tick)};
  }
  boxGeometry(item){
    const a=this.pixel(item.a),b=this.pixel(item.b);
    return {left:Math.min(a.x,b.x),right:Math.max(a.x,b.x),entry:a.y,
      target:this.series.priceToCoordinate(item.target),stop:this.series.priceToCoordinate(item.stop)};
  }
  boxHit(item,p){
    const g=this.boxGeometry(item);
    if(p.x<g.left-8||p.x>g.right+8)return null;
    if(Math.abs(p.y-g.entry)<9){
      if(Math.abs(p.x-g.right)<10)return 'right';
      if(Math.abs(p.x-g.left)<10)return 'left';
    }
    const key=['target','stop','entry'].sort((a,b)=>Math.abs(g[a]-p.y)-Math.abs(g[b]-p.y))[0];
    if(Math.abs(g[key]-p.y)<7)return key;
    if(p.y>Math.min(g.target,g.stop)&&p.y<Math.max(g.target,g.stop))return 'body';
    return null;
  }
  moveBox(item,p,handle){
    const side=item.type==='long'?1:-1,entry=item.a.price;
    const price=roundPrice(this.point(p,false).price);
    const g=this.boxGeometry(item);
    if(handle==='left'||handle==='right'){
      const left=handle==='left',x=left?Math.min(p.x,g.right-25):Math.max(p.x,g.left+25);
      const key=(this.pixel(item.a).x<this.pixel(item.b).x)===left?'a':'b';
      item[key]={...this.point({x,y:p.y},false),price:entry};
    }else if(handle==='body'){
      const delta=roundPrice(this.series.coordinateToPrice(g.entry+p.y-this.drag.pointer.y)-entry);
      for(const key of ['a','b']){
        const x=this.pixel(item[key]).x+p.x-this.drag.pointer.x;
        item[key]={...this.point({x,y:p.y},false),price:roundPrice(entry+delta)};
      }
      for(const k of ['target','stop'])item[k]=roundPrice(item[k]+delta);
    }else if(handle==='entry'){
      const low=Math.min(item.target,item.stop)+tick,high=Math.max(item.target,item.stop)-tick;
      const value=roundPrice(Math.min(high,Math.max(low,price)));
      for(const k of ['a','b'])item[k]={...item[k],price:value};
    }else{
      if(handle==='stop' && (price-entry)*side>0){
        item.type=side===1?'short':'long';
        item.target=roundPrice(2*entry-item.target);
        item.stop=price;
        return item;
      }
      const sign=side*(handle==='target'?1:-1);
      item[handle]=roundPrice(entry+sign*Math.max(tick,sign*(price-entry)));
    }
    return item;
  }
  paintBox(ctx,item,selected){
    const {left,right,entry,target,stop}=this.boxGeometry(item),width=this.bounds.width;
    if(right<0||left>width)return;
    const green='#48d8b5',red='#ff778b',side=item.type==='long'?1:-1;
    const price=item.a.price, profit=Math.abs(item.target-price),risk=Math.abs(item.stop-price);
    const cx=(Math.max(0,left)+Math.min(width,right))/2;
    ctx.save();
    const line=(y,color)=>{
      ctx.strokeStyle=color;ctx.beginPath();ctx.moveTo(left,y);ctx.lineTo(right,y);ctx.stroke();
    };
    for(const [y,color] of [[target,green],[stop,red]]){
      ctx.fillStyle=color+(selected?'3d':'28');ctx.fillRect(left,entry,right-left,y-entry);
      line(y,color);
    }
    ctx.lineWidth=item.width||1;
    ctx.setLineDash(item.style==='dash'?[7,4]:item.style==='dot'?[2,4]:[]);
    line(entry,item.color||'#e4ecf6');ctx.setLineDash([]);ctx.lineWidth=1;
    const tag=(text,y,bg)=>{
      ctx.font='600 12px system-ui,sans-serif';ctx.textBaseline='middle';ctx.textAlign='center';
      const w=Math.min(width-8,ctx.measureText(text).width+18);
      const x=Math.max(4,Math.min(width-w-4,cx-w/2));
      ctx.fillStyle=bg;ctx.beginPath();ctx.roundRect(x,y-11,w,22,5);ctx.fill();
      ctx.fillStyle='#fff';ctx.fillText(text,x+w/2,y,w-10);
    };
    const detail=(name,value,diff,sign)=>{
      const amount=/^TL\d+$/.test(new URLSearchParams(location.search).get('symbol'))?
        '  '+sign+'¥'+Math.round(diff*10000*item.lots).toLocaleString('en-US'):'';
      return name+' '+value.toFixed(2)+'   '+Math.round(diff/tick)+' Tick  ('+(100*diff/price).toFixed(2)+'%)'+amount;
    };
    if(selected||right-left>125){
      const middle=entry+(Math.abs(target-entry)>Math.abs(stop-entry)?-side:side)*14;
      tag((side>0?'多头':'空头')+'  '+price.toFixed(2)+'  ·  '+item.lots+' 手  ·  盈亏比 '+(profit/risk).toFixed(2),middle,'#214863');
      tag(detail('止盈',item.target,profit,'+'),target-side*Math.max(15,37-side*(middle-target)),'#086e61');
      tag(detail('止损',item.stop,risk,'−'),stop+side*Math.max(15,37-side*(stop-middle)),'#a3394b');
    }
    if(selected){
      for(const [x,y] of [[left,entry],[right,entry],[left,target],[left,stop],[(left+right)/2,entry]]){
        ctx.beginPath();ctx.arc(x,y,4.5,0,Math.PI*2);ctx.fillStyle='#e4f3ff';ctx.fill();
        ctx.strokeStyle='#3677be';ctx.lineWidth=1.5;ctx.stroke();
      }
    }
    ctx.restore();
  }
  geometry(item,width,height){
    const a=this.pixel(item.a), b=item.b?this.pixel(item.b):{...a};
    if(item.type==='horizontal'){a.x=0;b.x=width;}
    if(item.type==='vertical'){a.y=0;b.y=height;}
    if(item.type==='ray')b.x=width;
    return {a,b};
  }
  flowOptions(){
    return {
      rowsPerLevel:Number($('#group').value),
      imbalanceRatio:Number($('#imbalance-ratio').value),
      valueArea:Number($('#value-area').value)/100,
      band:Number($('#vwap-band').value)
    };
  }
  showResult(item,flow){
    const panel=$('#flow-summary');
    panel.hidden=false;
    $('#flow-title').textContent=names[item.type];
    const details=$('#flow-details');
    const time=t=>new Date(t*1000).toLocaleTimeString('zh-CN',{hour12:false,timeZone:'UTC',hour:'2-digit',minute:'2-digit'});
    const signed=n=>(n>0?'+':'')+n.toLocaleString('en-US');
    const rows=[];
    if(!flow){
      rows.push(['区间超出已载入历史','请加载历史']);
    }else{
      rows.push([time(flow.start)+' – '+time(flow.end),flow.bars+' 根']);
      if(item.type==='flowStats')rows.push(['价格范围',flow.lower.toFixed(2)+' – '+flow.upper.toFixed(2)]);
      rows.push(['总成交量',flow.volume.toLocaleString('en-US')+' 手']);
      if(flow.volume){
        rows.push(['主动买入',flow.buy.toLocaleString('en-US'),'positive'],
          ['主动卖出',flow.sell.toLocaleString('en-US'),'negative'],
          ['Delta',signed(flow.delta)+' · '+(100*flow.delta/flow.volume).toFixed(2)+'%',flow.delta<0?'negative':'positive']);
        if(item.type==='avwap'){
          const latest=flow.curve.at(-1);
          rows.push(['锚定 VWAP',latest.price.toFixed(3),'peak'],['标准差',latest.sigma.toFixed(3)]);
        }else{
          rows.push(['POC',flow.poc.price.toFixed(2)+' · '+flow.poc.volume+' 手','peak'],
            ['VAH / VAL',flow.vah.toFixed(2)+' / '+flow.val.toFixed(2)]);
          if(item.type==='flowStats')rows.push(['买 / 卖失衡',flow.buyImbalance+' / '+flow.sellImbalance]);
          if(item.type==='rangeDelta')rows.push(['最大绝对 Δ',signed(flow.maxDelta.delta)+' @ '+flow.maxDelta.price.toFixed(2)]);
        }
      }
    }
    const signature=JSON.stringify(rows);
    if(details.dataset.result===signature)return;
    details.dataset.result=signature;
    details.replaceChildren();
    for(const [label,value,tone] of rows){
      const row=document.createElement('div');
      const number=document.createElement('b');
      number.className=tone || '';
      number.textContent=value;
      row.append(label,number);
      details.append(row);
    }
  }
  paintFlow(ctx,item,index,selected){
    const options=this.flowOptions();
    const flow=orderFlow(this.frameBars,item,options);
    if(selected)this.showResult(item,flow);
    if(!flow)return;
    const {width,height}=this.bounds;
    const priceY=price=>this.series.priceToCoordinate(price);
    const hits={segments:[],handles:[],boxes:[]};
    this.flowHits.set(index,hits);
    ctx.save();
    ctx.textBaseline='middle';
    ctx.textAlign='left';
    ctx.font='bold 11px system-ui';
    ctx.strokeStyle=item.color;
    ctx.lineWidth=item.width;
    const dash=item.style==='dash'?[7,4]:item.style==='dot'?[2,3]:[];
    const stroke=(a,b,pattern=dash)=>{
      ctx.setLineDash(pattern);
      ctx.beginPath();
      ctx.moveTo(a.x,a.y);
      ctx.lineTo(b.x,b.y);
      ctx.stroke();
      hits.segments.push([a,b]);
    };
    const tag=(text,x,y,color)=>{
      const w=ctx.measureText(text).width+12;
      const left=Math.min(width-w,Math.max(0,x));
      const top=Math.min(height-20,Math.max(0,y-10));
      ctx.fillStyle='#0b192af5';
      ctx.fillRect(left,top,w,20);
      ctx.fillStyle=color;
      ctx.fillText(text,left+6,top+10);
      hits.boxes.push({left,right:left+w,top,bottom:top+20});
    };
    if(item.type==='avwap'){
      const points=flow.curve.map(row=>this.pixel(row));
      if(!points.length){ctx.restore();return;}
      if(options.band){
        ctx.save();
        ctx.globalAlpha=.65;
        ctx.lineWidth=1;
        ctx.setLineDash([5,4]);
        for(const sign of [-1,1]){
          ctx.beginPath();
          flow.curve.forEach((row,i)=>{
            const y=priceY(row.price+row.sigma*options.band*sign);
            if(i===0)ctx.moveTo(points[i].x,y);
            else ctx.lineTo(points[i].x,y);
          });
          ctx.stroke();
        }
        ctx.restore();
      }
      for(let i=1;i<points.length;i++)stroke(points[i-1],points[i]);
      const last=points.at(-1);
      hits.handles.push(points[0]);
      if(last.x>=0 && last.x<width)tag('VWAP '+flow.curve.at(-1).price.toFixed(2),last.x+7,last.y,item.color);
    }else{
      const a=this.pixel(item.a),b=this.pixel(item.b);
      const box=item.type==='flowStats';
      const spacing=this.spacing();
      const left=Math.min(a.x,b.x)-spacing/2;
      const right=Math.max(a.x,b.x)+spacing/2;
      if(right<0 || left>width){ctx.restore();return;}
      const top=box || !flow.volume?Math.min(a.y,b.y):priceY(flow.rows.at(-1).price+tick/2);
      const bottom=box || !flow.volume?Math.max(a.y,b.y):priceY(flow.rows[0].price-tick/2);
      const edges=[{x:left,y:top},{x:right,y:top},{x:right,y:bottom},{x:left,y:bottom}];
      ctx.fillStyle=item.color+'0d';
      ctx.fillRect(left,top,right-left,bottom-top);
      ctx.save();
      ctx.globalAlpha=selected ? .9 : .55;
      for(let i=0;i<4;i++)stroke(edges[i],edges[(i+1)%4]);
      ctx.restore();
      const forward=a.x<=b.x;
      hits.handles.push({x:forward?left:right,y:box?a.y:top},{x:forward?right:left,y:box?b.y:bottom});
      const isDelta=item.type==='rangeDelta';
      if(box || !flow.volume){
        const label='区间 '+flow.volume.toLocaleString('en-US')+' 手   Δ '+(flow.delta>0?'+':'')+flow.delta;
        tag(label,left+6,top<24?bottom+12:top-12,item.color);
      }else{
        // Place the histogram outside the selection whenever the viewport permits.
        const margin=isDelta?width-right:left;
        const outside=margin>=48;
        const span=outside ? Math.min(104,margin-8) : Math.min(88,(right-left)*.30);
        const origin=isDelta ? right+(outside?span+3:0) : left-(outside?span+3:0);
        const panelLeft=isDelta?origin-span:origin;
        ctx.fillStyle='#0b1726ef';
        ctx.fillRect(panelLeft,top,span,bottom-top);
        const maximum=isDelta?Math.abs(flow.maxDelta.delta):flow.poc.volume;
        const rowHeight=Math.max(1,Math.abs(priceY(tick+flow.poc.price)-priceY(flow.poc.price))-1);
        for(const row of flow.rows){
          const amount=isDelta?row.delta:row.volume;
          if(!amount)continue;
          const length=span*Math.abs(amount)/maximum;
          const y=priceY(row.price);
          const x=isDelta?origin-length:origin;
          const inArea=row.price>=flow.val && row.price<=flow.vah;
          ctx.fillStyle=isDelta?(amount>0?'#3ee4ae':'#ff7b8c'):row===flow.poc?'#ffca6b':item.color;
          ctx.globalAlpha=(isDelta || inArea) ? .9 : .45;
          ctx.fillRect(x,y-rowHeight/2,length,rowHeight);
          ctx.globalAlpha=1;
          const label=(isDelta && amount>0?'+':'')+amount;
          const tw=ctx.measureText(label).width;
          if(rowHeight>=12 && length>tw+6){
            ctx.fillStyle='#0a1826';
            ctx.fillText(label,x+(length-tw)/2,y);
          }
        }
        hits.boxes.push({left:panelLeft,right:panelLeft+span,top,bottom});
        if(!isDelta){
          ctx.save();
          ctx.lineWidth=1;
          for(const price of new Set([flow.vah,flow.val,flow.poc.price])){
            ctx.strokeStyle=price===flow.poc.price?'#ffca6b':item.color;
            ctx.globalAlpha=.75;
            const y=priceY(price);
            stroke({x:outside?left:left+span,y},{x:right,y},[5,4]);
          }
          ctx.restore();
        }
        const label=isDelta?'Δ '+(flow.delta>0?'+':'')+flow.delta:'VP '+flow.volume.toLocaleString('en-US');
        tag(label,panelLeft,top<26?bottom+13:top-13,item.color);
      }
    }
    ctx.setLineDash([]);
    for(const handle of hits.handles){
      if(!selected && item.type!=='avwap')continue;
      ctx.beginPath();
      ctx.arc(handle.x,handle.y,4,0,Math.PI*2);
      ctx.fillStyle='#101c2b';
      ctx.fill();
      ctx.stroke();
    }
    ctx.restore();
  }
  paint(ctx,{width,height},volume){
    if(!volume)this.bounds={width,height};
    this.frameBars=this.getBars();
    if(!volume){
      this.flowHits.clear();
      if(!$('#flow-visible').checked || !this.visible)$('#flow-summary').hidden=true;
    }
    const first=this.frameBars?.[0];
    if(!first || !this.visible)return;

    const list=this.preview?[...this.items,this.preview]:this.items;
    list.forEach((item,index)=>{
      if(isBox(item.type)){
        if(!volume)this.paintBox(ctx,item,index===this.selected||item===this.preview);
        return;
      }
      if(volume && item.type!=='vertical')return;
      if(flowNames[item.type]){
        if($('#flow-visible').checked)this.paintFlow(ctx,item,index,index===this.selected || item===this.preview);
        return;
      }
      const {a,b}=this.geometry(item,width,height);
      if(item.type==='ray' && a.x>width)return;
      const dx=b.x-a.x,dy=b.y-a.y;
      ctx.save();
      ctx.strokeStyle=item.color;
      ctx.lineWidth=item.width;
      ctx.setLineDash(item.style==='dash'?[8,4]:item.style==='dot'?[2,4]:[]);
      ctx.font='bold '+(12+item.width)+'px system-ui';
      ctx.textBaseline='middle';
      if(item.type==='text'){
        ctx.fillStyle=item.color;
        ctx.fillText(item.text,a.x,a.y);
      }else{
        if(item.type==='rectangle' || item.type==='measure'){
          ctx.fillStyle=item.color+'22';
          ctx.fillRect(a.x,a.y,dx,dy);
          ctx.strokeRect(a.x,a.y,dx,dy);
        }
        if(item.type!=='rectangle'){
          ctx.beginPath();ctx.moveTo(a.x,a.y);ctx.lineTo(b.x,b.y);ctx.stroke();
        }
        let label='';
        if(item.type==='measure'){
          const diff=item.b.price-item.a.price;
          label=diff.toFixed(2)+'  /  '+Number((diff/tick).toFixed(2))+' Tick  /  '+
            Number((Math.abs(item.b.time-item.a.time)/60).toFixed(2))+' 分钟';
        }
        if(item.type==='horizontal' || item.type==='ray')label=item.a.price.toFixed(2);
        if(label){
          ctx.font='12px system-ui';
          const w=ctx.measureText(label).width+12;
          const left=item.type==='measure'?Math.max(0,Math.min(width-w,(a.x+b.x-w)/2)):width-w;
          const top=Math.max(0,Math.min(height-21,Math.min(a.y,b.y)-22));
          ctx.fillStyle='#0b1627';ctx.fillRect(left,top,w,20);
          ctx.fillStyle=item.color;ctx.fillText(label,left+6,top+10);
        }
      }
      if(!volume && (index===this.selected || item===this.preview)){
        ctx.setLineDash([]);
        ctx.fillStyle='#101c2b';
        ctx.lineWidth=2;
        for(const point of item.b?[a,b]:[this.pixel(item.a)]){
          ctx.beginPath();ctx.arc(point.x,point.y,4,0,Math.PI*2);ctx.fill();ctx.stroke();
        }
      }
      ctx.restore();
    });
  }
  hit(p){
    if(!this.visible || this.locked || !this.frameBars?.length)return null;
    for(let i=this.items.length-1;i>=0;i--){
      const item=this.items[i];
      if(isBox(item.type)){
        const handle=this.boxHit(item,p);
        if(handle)return {index:i,handle};
        continue;
      }
      if(flowNames[item.type]){
        const hits=this.flowHits.get(i);
        if(!hits)continue;
        const handle=hits.handles.findIndex(h=>distance(h,p)<9);
        if(handle>=0)return {index:i,handle:handle===0?'a':'b'};
        if(hits.boxes.some(r=>p.x>=r.left && p.x<=r.right && p.y>=r.top && p.y<=r.bottom) ||
           hits.segments.some(([a,b])=>segmentDistance(p,a,b)<5))return {index:i};
        continue;
      }
      const {a,b}=this.geometry(item,this.bounds.width,this.bounds.height);
      if(item.b && distance(p,a)<9)return {index:i,handle:'a'};
      if(item.b && distance(p,b)<9)return {index:i,handle:'b'};
      let hit=segmentDistance(p,a,b)<6;
      if(item.type==='rectangle' || item.type==='measure'){
        hit=p.x>=Math.min(a.x,b.x)-4 && p.x<=Math.max(a.x,b.x)+4 &&
            p.y>=Math.min(a.y,b.y)-4 && p.y<=Math.max(a.y,b.y)+4;
      }
      if(item.type==='text'){
        const context=this.textContext ??= document.createElement('canvas').getContext('2d');
        context.font='bold '+(12+item.width)+'px system-ui';
        hit=Math.abs(a.y-p.y)<12 && p.x>=a.x-5 && p.x<=a.x+context.measureText(item.text).width+5;
      }
      if(hit)return {index:i};
    }
    return null;
  }
  position(event){
    const rect=this.element.getBoundingClientRect();
    return {x:event.clientX-rect.left,y:event.clientY-rect.top};
  }
  press(event){
    if(event.button!==0 || !this.bounds || !event.isPrimary)return;
    const p=this.position(event);
    if(p.x>this.bounds.width || p.y>this.bounds.height)return;
    if(event.shiftKey && this.mode==='browse')this.activate('measure');
    const point=this.point(p);
    if(!point)return;
    if(this.mode==='browse'){
      const hit=this.hit(p);
      this.select(hit?.index ?? -1);
      if(!hit)return;
      this.drag={...hit,before:this.items,pointer:p};
    }
    event.preventDefault();
    event.stopPropagation();
    this.element.setPointerCapture(event.pointerId);
    $('#follow').checked=false;
    $('#tooltip').hidden=true;
    this.down={p,point,id:event.pointerId};
  }
  move(event){
    const p=this.position(event);
    if(!this.down && !this.anchor)return;
    const point=this.point(p);
    if(!point)return;
    if(this.drag){
      const {index,before,handle}=this.drag;
      const item={...before[index]};
      if(isBox(item.type))this.moveBox(item,p,handle);
      else if(handle && flowNames[item.type]){
        const original=before[index][handle];
        const center=this.pixel(original);
        item[handle]=this.point({x:center.x+p.x-this.drag.pointer.x,y:p.y});
      }else if(handle)item[handle]=point;
      else{
        const bars=this.getBars();
        const base=this.pixel(item.a);
        let target=this.point({x:base.x+p.x-this.drag.pointer.x,y:base.y+p.y-this.drag.pointer.y});
        if(!target)return;
        const a=this.logicalAt(item.a,bars);
        let shift=this.logicalAt(target,bars)-a;
        if(item.b){
          const b=this.logicalAt(item.b,bars);
          if(flowNames[item.type]){
            shift=Math.max(-Math.min(a,b),Math.min(bars.length-1-Math.max(a,b),shift));
            target=this.anchorAt(bars,a+shift,target.price);
          }
          item.b=this.anchorAt(bars,b+shift,item.b.price+target.price-item.a.price);
        }
        item.a=target;
      }
      this.items=before.slice();
      this.items[index]=item;
    }else if(isBox(this.mode)){
      this.preview=this.positionBox(this.mode,this.down.p,p);
    }else if(twoPoints.has(this.mode)){
      this.preview={type:this.mode,a:this.anchor || this.down.point,b:point,
        color:$('#drawing-color').value,width:2,style:'dash'};
    }
    this.redraw();
  }
  release(event){
    if(!this.down || this.down.id!==event.pointerId)return;
    const down=this.down;
    const p=this.position(event);
    const point=this.point(p);
    const moved=distance(p,down.p)>4;
    this.down=null;
    if(!point){this.cancel();return;}
    if(this.drag){
      const {before,index}=this.drag;
      const after=this.items;
      this.items=before;
      this.drag=null;
      if(moved)this.commit(after,index);
      else if(this.lastClick?.index===index && performance.now()-this.lastClick.at<400 && before[index].type==='text')this.textDialog();
      else this.lastClick={index,at:performance.now()};
      this.refresh();
      return;
    }
    if(isBox(this.mode)){this.add(this.positionBox(this.mode,down.p,p));return;}
    if(this.mode==='text'){this.textDialog(point);return;}
    if(twoPoints.has(this.mode)){
      if(!moved && !this.anchor){
        this.anchor=down.point;
        this.preview={type:this.mode,a:down.point,b:point,color:$('#drawing-color').value,width:2,style:'dash'};
        this.refresh();
        return;
      }
      this.add({type:this.mode,a:this.anchor || down.point,b:point});
    }else if(this.mode!=='browse')this.add({type:this.mode,a:point});
  }
  bind(){
    const signal=this.events.signal;
    for(const [event,method] of Object.entries({pointerdown:'press',pointermove:'move',pointerup:'release',pointercancel:'cancel'})){
      this.element.addEventListener(event,e=>this[method](e),{signal,capture:true});
    }
    for(const type of ['mousedown','touchstart']){
      this.element.addEventListener(type,event=>{
        if(this.down){event.preventDefault();event.stopPropagation();}
      },{signal,capture:true,passive:false});
    }
    document.querySelectorAll('[data-tool]').forEach(button=>button.onclick=()=>{
      const mode=button.dataset.tool==='position'?(isBox(this.mode)?'browse':'long'):button.dataset.tool;
      this.activate(mode===this.mode?'browse':mode);
    });
    $('#undo-drawing').onclick=()=>this.history(this.undo,this.redo);
    $('#redo-drawing').onclick=()=>this.history(this.redo,this.undo);
    $('#delete-one').onclick=()=>this.deleteSelected();
    $('#clear-drawings').onclick=()=>this.commit([]);
    $('#rr-flip').onclick=()=>{
      const item=this.items[this.selected];
      const type=(item?.type??this.mode)==='long'?'short':'long';
      if(!item){this.activate(type);return;}
      if(isBox(item.type))this.change({type,target:roundPrice(2*item.a.price-item.target),stop:roundPrice(2*item.a.price-item.stop)});
    };
    $('#rr-fields').onchange=()=>{
      const item=this.items[this.selected];
      if(!isBox(item?.type))return;
      const [entry,target,stop]=['entry','target','stop'].map(k=>roundPrice($('#rr-'+k).valueAsNumber));
      const lots=$('#rr-lots').valueAsNumber,side=item.type==='long'?1:-1;
      if(!(Math.min(entry,target,stop)>0 && (target-entry)*side>0 && (entry-stop)*side>0 && Number.isSafeInteger(lots) && lots>0)){
        $('#message').textContent='止盈和止损须分居入场价两侧，手数须为正整数';
        this.refresh();return;
      }
      this.change({a:{...item.a,price:entry},b:{...item.b,price:entry},target,stop,lots});
    };
    $('#edit-text').onclick=()=>this.textDialog();
    $('#flow-close').onclick=()=>this.cancel();
    $('#cancel-drawing').onclick=()=>this.cancel();
    $('#drawing-color').onchange=e=>this.change({color:e.target.value});
    $('#drawing-width').onchange=e=>this.change({width:Number(e.target.value)});
    $('#drawing-style').onchange=e=>this.change({style:e.target.value});
    $('#lock').onclick=()=>{this.locked=!this.locked;this.cancel();};
    $('#drawings').onchange=()=>{this.visible=$('#drawings').checked;this.cancel();};
    $('#visibility').onclick=()=>$('#drawings').click();
    $('#magnet').onclick=()=>{
      const mode=$('#snap-mode');
      if(mode.value!=='off')this.lastSnap=mode.value;
      mode.value=mode.value==='off'?(this.lastSnap||'weak'):'off';
      mode.dispatchEvent(new Event('change',{bubbles:true}));
    };
    $('#snap-mode').onchange=()=>this.refresh();
    document.addEventListener('keydown',e=>{
      if($('#note').open || e.target.matches('input,select,textarea') && e.key!=='Escape')return;
      const key=e.key.toLowerCase();
      if(e.ctrlKey || e.metaKey){
        if(key==='z' || key==='y'){
          e.preventDefault();
          $(key==='y' || e.shiftKey?'#redo-drawing':'#undo-drawing').click();
        }
        return;
      }
      if(key==='escape'){this.cancel();return;}
      if(key==='delete'){this.deleteSelected();return;}
      const tool=e.altKey?{t:'trend',h:'horizontal',v:'vertical',r:'ray'}[key]:{l:'long',k:'short',r:'rectangle',t:'text',m:'measure',p:'rangeVP',d:'rangeDelta',w:'avwap',s:'flowStats'}[key];
      if(tool){e.preventDefault();this.activate(tool);}
    },{signal});
  }
  remove(){
    this.events.abort();
    this.series.detachPrimitive(this.main);
    this.volumeSeries.detachPrimitive(this.volume);
  }
}
