import {buildExtendedZones,grouped,findImbalances} from './footprint-plugin.js';
// Profile of visible minute bars. Rebuilt from snapshots, never double-counts updates.
export function profileWidth(width){
  return Math.min(155,width*.23)+20;
}
export class VisibleProfile {
 constructor(chart,series,rows){this.chart=chart;this.series=series;this.rows=rows;this.view={zOrder:()=> 'bottom',renderer:()=>this};}
 attached({requestUpdate}){this.requestUpdate=requestUpdate;}
 detached(){this.requestUpdate=null;}
 paneViews(){return [this.view];}
 refresh(){this.requestUpdate?.();}
 draw(target){target.useMediaCoordinateSpace(({context:c,mediaSize:{width,height}})=>{
  const range=this.chart.timeScale().getVisibleRange();if(!range)return;
  const bars=this.rows().filter(b=>b.time>=range.from&&b.time<=range.to), levels=new Map();
  for(const b of bars)for(const r of b.profileLevels||b.levels){const price=r.price,total=r.volume??(r.buyVolume+r.sellVolume);levels.set(price,(levels.get(price)||0)+total);}
  if(!levels.size)return;
  const max=Math.max(...levels.values());if(max<=0)return;
  const poc=[...levels].sort((a,b)=>b[1]-a[1]||a[0]-b[0])[0][0];
  const area=profileWidth(width)-20,edge=width-8,tick=bars[0]?.priceTick||.2;
  c.fillStyle='rgba(11,20,32,.88)';c.fillRect(edge-area-12,0,area+20,height);
  for(const [price,volume] of levels){const y=this.series.priceToCoordinate(price),y2=this.series.priceToCoordinate(price+tick);if(y===null||y2===null||y<26||y>height)continue;
   const h=Math.max(2,Math.abs(y2-y)-1),w=volume/max*area;c.fillStyle=price===poc?'#d9b668':'#58d3b56b';c.fillRect(edge-w,y-h/2,w,h);
  }
  const y=this.series.priceToCoordinate(poc);if(y!==null){c.setLineDash([5,4]);c.strokeStyle='#d9b668';c.beginPath();c.moveTo(0,y);c.lineTo(edge,y);c.stroke();c.setLineDash([]);
   c.font='11px system-ui';c.fillStyle='#d9b668';c.textAlign='right';
   const label=`POC ${poc.toFixed(2)}`, labelY=Math.max(42,y-7);
   c.fillStyle='#101b29';c.fillRect(edge-c.measureText(label).width-4,labelY-10,c.measureText(label).width+6,13);
   c.fillStyle='#d9b668';c.fillText(label,edge,labelY);}
  c.font='11px system-ui';c.fillStyle='#9aadc3';c.textAlign='right';c.fillText('VP · 可见范围',edge,18);
  c.fillText(`${bars.length} 分钟 · ${[...levels.values()].reduce((a,b)=>a+b,0)} 手`,edge,height-12);
 });}
}

export class ImbalanceExtensions {
 constructor(chart,series,rows,options){this.chart=chart;this.series=series;this.rows=rows;this.options=options;this.zones=[];this.view={zOrder:()=> 'bottom',renderer:()=>this};}
 attached({requestUpdate}){this.requestUpdate=requestUpdate;this.refresh();}
 detached(){this.requestUpdate=null;}
 paneViews(){return [this.view];}
 refresh(){const o=this.options();this.zones=o.showImbalance&&o.showExtensions?buildExtendedZones(this.rows(),o.rowsPerLevel,o,o.extensionMode):[];this.requestUpdate?.();}
 draw(target){target.useMediaCoordinateSpace(({context:c,mediaSize:{width,height}})=>{
  const range=this.chart.timeScale().getVisibleRange();if(!range)return;
  c.save();c.beginPath();c.rect(0,0,width,height);c.clip();
  for(const z of this.zones.slice(-200)){
   if(z.startTime>range.to||(z.endTime!==null&&z.endTime<range.from))continue;
   const start=this.chart.timeScale().timeToCoordinate(z.startTime),end=z.endTime===null?width:this.chart.timeScale().timeToCoordinate(z.endTime);
   const x=start??(z.startTime<range.from?0:width),right=end??(z.endTime>range.to?width:0);
   const top=this.series.priceToCoordinate(z.high),bottom=this.series.priceToCoordinate(z.low);
   if(top===null||bottom===null||right<=x)continue;
   const buy=z.side==='buy',active=z.status==='active';
   c.fillStyle=buy?`rgba(88,211,181,${active?.14:.06})`:`rgba(245,140,155,${active?.14:.06})`;
   c.fillRect(x,top,right-x,bottom-top);c.strokeStyle=buy?'#58d3b590':'#f58c9b90';c.lineWidth=1;c.setLineDash(active?[6,4]:[2,5]);c.strokeRect(x,top,right-x,bottom-top);c.setLineDash([]);
  }
  c.restore();
 });}
}
// Profiles and VWAP use native price levels, independent of display aggregation.
export function orderFlow(bars,item,options){
  const anchor=item.type==='avwap';
  const box=item.type==='flowStats';
  const start=anchor?item.a.time:Math.min(item.a.time,item.b.time);
  const end=anchor?bars.at(-1).time:Math.max(item.a.time,item.b.time);
  if(start<bars[0].time || end>bars.at(-1).time)return null;
  const lower=box?Math.min(item.a.price,item.b.price):-Infinity;
  const upper=box?Math.max(item.a.price,item.b.price):Infinity;
  const result={start,end,lower,upper,buy:0,sell:0,bars:0,buyImbalance:0,sellImbalance:0,curve:[]};
  const levels=new Map();
  let weight=0,mean=0,m2=0;
  for(const bar of bars){
    if(bar.time<start || bar.time>end)continue;
    result.bars++;
    for(const row of bar.levels){
      if(row.price<lower-1e-7 || row.price>upper+1e-7)continue;
      const volume=row.buyVolume+row.sellVolume;
      if(!volume)continue;
      result.buy+=row.buyVolume;
      result.sell+=row.sellVolume;
      if(anchor){
        // Weighted running variance avoids subtracting two large squared prices.
        weight+=volume;
        const diff=row.price-mean;
        mean+=volume/weight*diff;
        m2+=volume*diff*(row.price-mean);
      }else{
        const value=levels.get(row.level) || {price:row.price,volume:0,delta:0};
        value.volume+=volume;
        value.delta+=row.buyVolume-row.sellVolume;
        levels.set(row.level,value);
      }
    }
    if(anchor && weight){
      result.curve.push({time:bar.time,price:mean,sigma:Math.sqrt(Math.max(0,m2/weight))});
    }
    if(box){
      const size=options.rowsPerLevel;
      const analysis=findImbalances(grouped(bar,size),size,options);
      for(const row of analysis.rows){
        const price=row.level*bar.priceTick;
        if(price<lower-1e-7 || price>upper+1e-7)continue;
        if(row.buyImbalance)result.buyImbalance++;
        if(row.sellImbalance)result.sellImbalance++;
      }
    }
  }
  result.volume=result.buy+result.sell;
  result.delta=result.buy-result.sell;
  if(anchor || !result.volume)return result;
  const rows=[...levels.values()].sort((a,b)=>a.price-b.price);
  const peak=rows.reduce((best,row)=>row.volume>best.volume?row:best);
  result.rows=rows;
  result.poc=peak;
  result.maxDelta=rows.reduce((best,row)=>Math.abs(row.delta)>Math.abs(best.delta)?row:best);
  // Expand from POC toward the larger adjacent traded level, lower first on ties.
  let left=rows.indexOf(peak),right=left,coverage=peak.volume;
  while(coverage<result.volume*options.valueArea && (left>0 || right<rows.length-1)){
    if((rows[left-1]?.volume ?? -1)>=(rows[right+1]?.volume ?? -1))coverage+=rows[--left].volume;
    else coverage+=rows[++right].volume;
  }
  result.val=rows[left].price;
  result.vah=rows[right].price;
  return result;
}

