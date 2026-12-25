// Custom Series for Lightweight Charts 5.0.8. Data and options are independent of transport.
export class FootprintSeries {
  constructor(){this.view=new FootprintRenderer();}
  renderer(){return this.view;}
  update(data,options){this.view.data=data;this.view.options=options;}
  priceValueBuilder(bar){return [bar.high+bar.priceTick*2,bar.low-bar.priceTick*2,bar.close];}
  isWhitespace(bar){return !Array.isArray(bar.levels);}
  defaultOptions(){return {...LightweightCharts.customSeriesDefaultOptions,showNumbers:true,showPoc:true,showStacked:true,profilePower:1.65,highlight:.75,fontLimit:13,bubbleMode:"off",bubbleMin:30,bubbleScale:1,bubbleOpacity:.7,showBarVolume:true,showBarDelta:true,rowsPerLevel:1,showImbalance:true,imbalanceRatio:3,imbalanceMinVolume:20,stackedLevels:3,buyColor:'#58d3b5',sellColor:'#f58c9b',priceLineVisible:false,lastValueVisible:false,priceFormat:{type:'price',precision:2,minMove:.01}};}
  destroy(){this.view.data=null;}
}
export function grouped(bar,size){
  const groups=new Map();
  for(const row of bar.levels){const level=Math.floor(row.level/size)*size;let r=groups.get(level);if(!r){r={level,buyVolume:0,sellVolume:0};groups.set(level,r);}r.buyVolume+=row.buyVolume;r.sellVolume+=row.sellVolume;}
  return [...groups.values()].sort((a,b)=>a.level-b.level);
}
// Diagonal comparison on displayed groups: ask(p) / bid(p-step),
// bid(p) / ask(p+step). Missing/zero opposite side is not an infinite ratio.
export function findImbalances(rows,size,{imbalanceRatio=3,imbalanceMinVolume=20,stackedLevels=3}={}){
 const byLevel=new Map(rows.map(r=>[r.level,r]));
 const marked=rows.map(r=>{const below=byLevel.get(r.level-size),above=byLevel.get(r.level+size);
  return {...r,buyImbalance:!!below&&below.sellVolume>0&&r.buyVolume>=imbalanceMinVolume&&r.buyVolume>=imbalanceRatio*below.sellVolume,
   sellImbalance:!!above&&above.buyVolume>0&&r.sellVolume>=imbalanceMinVolume&&r.sellVolume>=imbalanceRatio*above.buyVolume};});
 const zones=[];
 for(const side of ['buy','sell']){let run=[];const flush=()=>{if(run.length>=stackedLevels)zones.push({side,low:run[0].level,high:run.at(-1).level,count:run.length});run=[];};
  for(const r of marked){if(!r[side+'Imbalance']){flush();continue;}if(run.length&&r.level!==run.at(-1).level+size)flush();run.push(r);}flush();}
 return {rows:marked,zones};
}
function drawTrades(ctx,bar,x,spacing,available,priceToCoordinate,options){
  const only=options.bubbleMode==='only';
  const lane=only ? spacing : (spacing-available)/2;
  const limit=Math.min(lane/2-1,22);
  if(limit<2)return;
  const prints=[];
  for(const trade of bar.trades){
    if(trade.volume<options.bubbleMin)continue;
    const buy=trade.side==='buy';
    const y=priceToCoordinate(trade.price);
    if(y===null)continue;
    const radius=Math.min(limit,Math.sqrt(trade.volume)*1.5*options.bubbleScale);
    const origin=only ? x-spacing/2 : buy ? x+available/2 : x-spacing/2;
    const progress=(trade.timeMs-bar.barStartMs)/bar.intervalMs;
    const center=origin+limit+progress*(lane-2*limit);
    const color=buy?'#38e7ba':'#ff7085';
    prints.push({center,y,radius,color,volume:trade.volume});
  }
  // Draw overlapping circles first. Give the newest label priority at each price.
  for(const {center,y,radius,color} of prints){
    ctx.save();
    ctx.beginPath();
    ctx.arc(center,y,radius,0,2*Math.PI);
    ctx.fillStyle=color;
    ctx.globalAlpha=options.bubbleOpacity;
    ctx.fill();
    ctx.globalAlpha=1;
    ctx.strokeStyle=color;
    ctx.stroke();
    ctx.restore();
  }
  const labels=[];
  for(const {center,y,radius,volume} of prints.reverse()){
    if(radius<7)continue;
    const label=String(volume);
    ctx.save();
    ctx.font='bold '+Math.min(12,Math.floor(radius*1.18))+'px system-ui';
    const halfWidth=ctx.measureText(label).width/2;
    const overlaps=labels.some(other=>Math.abs(other.y-y)<13 &&
      Math.abs(other.center-center)<halfWidth+other.halfWidth+2);
    if(!overlaps && halfWidth<=radius*.925){
      labels.push({center,y,halfWidth});
      ctx.fillStyle=options.bubbleOpacity>.5?'#061824':'#fff';
      ctx.fillText(label,center,y);
    }
    ctx.restore();
  }
}
class FootprintRenderer {
  draw(target,priceToCoordinate){
    if(!this.data?.visibleRange)return;
    target.useMediaCoordinateSpace(({context:ctx})=>{
      const {bars,barSpacing,visibleRange}=this.data, options=this.options;
      const size=options.rowsPerLevel;
      const gutter=options.bubbleMode==='overlay' ? Math.min(76,barSpacing*.35) : Math.min(12,barSpacing*.1);
      const available=barSpacing-gutter;
      const profiles=options.showBarVolume || options.showBarDelta;
      const gap=profiles ? Math.min(3,available*.035) : 0;
      // Keep the candle on its time coordinate, even with only one profile enabled.
      const reach=profiles ? Math.min(available*.28,Math.max(available*.13,(available-46)/2-gap)) : 0;
      const width=Math.max(2,available-2*(reach+gap)),half=width/2;
      const cellWidth=half-2;
      const centerOffset=2+cellWidth/2;
      const labelSize=Math.min(10,Math.floor(available/8));
      ctx.textAlign='center';
      ctx.textBaseline='middle';
      function drawProfile(value, peak, origin, direction, top, height, color){
        if(!value)return;
        const ratio=Math.abs(value)/peak;
        // Preserve a thin mark for small trades while emphasizing the upper range.
        const length=Math.min(reach,1+(reach-1)*ratio**options.profilePower);
        ctx.save();
        ctx.globalAlpha=.35+.65*ratio;
        ctx.fillStyle=color;
        ctx.fillRect(origin,top,direction*length,height);
        if(options.showNumbers && ratio>=options.highlight && height>=9){
          const label=direction>0 && value>0 ? '+'+value : String(value);
          ctx.font='bold '+Math.min(11,Math.floor(height))+'px ui-monospace, monospace';
          if(ctx.measureText(label).width+3<=length){
            ctx.globalAlpha=1;
            ctx.fillStyle='#081522';
            ctx.fillText(label,origin+direction*length/2,top+height/2);
          }
        }
        ctx.restore();
      }
      function drawVolume(value, center, y, fontSize, highlighted, color, brightColor){
        ctx.font=(highlighted?'bold ':'')+fontSize+'px ui-monospace, monospace';
        ctx.fillStyle=highlighted?brightColor:color;
        const text=String(value);
        const metrics=ctx.measureText(text);
        const baseline=y+(metrics.actualBoundingBoxAscent-metrics.actualBoundingBoxDescent)/2;
        ctx.fillText(text,center,baseline,cellWidth-4);
      }
      for(let i=visibleRange.from;i<visibleRange.to;i++){
        const item=bars[i];if(!item)continue;
        const bar=item.originalData,x=item.x,analysis=findImbalances(grouped(bar,size),size,options),rows=analysis.rows;
        if(options.bubbleMode!=='off' && bar.trades){
          drawTrades(ctx,bar,x,barSpacing,available,priceToCoordinate,options);
          if(options.bubbleMode==='only')continue;
        }
        if(options.showStacked && cellWidth>=4){for(const zone of analysis.zones){
          const top=priceToCoordinate((zone.high+size-.5)*bar.priceTick),bottom=priceToCoordinate((zone.low-.5)*bar.priceTick);
          if(top===null||bottom===null)continue;
          const left=zone.side==='buy'?x+2:x-half,color=zone.side==='buy'?'#58d3b5':'#f58c9b';
          ctx.fillStyle=zone.side==='buy'?'rgba(88,211,181,.16)':'rgba(245,140,155,.16)';ctx.fillRect(left-3,top,half+4,bottom-top);
          ctx.strokeStyle=color;ctx.lineWidth=2;ctx.strokeRect(left-3,top,half+4,bottom-top);
        }}
        const maximum=Math.max(1,...rows.map(r=>r.buyVolume+r.sellVolume));
        const peakSide=Math.max(1,...rows.map(r=>Math.max(r.buyVolume,r.sellVolume)));
        const maxDelta=Math.max(1,...rows.map(r=>Math.abs(r.buyVolume-r.sellVolume)));
        for(const row of rows){
          const top=priceToCoordinate((row.level+size-.5)*bar.priceTick);
          const bottom=priceToCoordinate((row.level-.5)*bar.priceTick);
          if(top===null||bottom===null)continue;
          const height=Math.max(1,bottom-top-1),y=top+height/2;
          const total=row.buyVolume+row.sellVolume,alpha=.06+.29*total/maximum;
          const delta=row.buyVolume-row.sellVolume;
          if(options.showBarVolume){
            drawProfile(total,maximum,x-half-gap,-1,top,height,options.showPoc && total===maximum?'#ffcc66':'#87bdff');
          }
          if(options.showBarDelta){
            drawProfile(delta,maxDelta,x+half+gap,1,top,height,delta>0?'#40efbc':'#ff7588');
          }
          if(cellWidth<=0)continue;
          ctx.fillStyle=`rgba(245,140,155,${alpha})`;ctx.fillRect(x-half,top,half-2,height);
          ctx.fillStyle=`rgba(88,211,181,${alpha})`;ctx.fillRect(x+2,top,half-2,height);
          if(options.showImbalance){
            if(row.sellImbalance && cellWidth>=3){ctx.fillStyle='rgba(245,140,155,.48)';ctx.fillRect(x-half,top,half-2,height);ctx.fillStyle='#ffb4c0';ctx.fillRect(x-half,top,3,height);}
            if(row.buyImbalance && cellWidth>=3){ctx.fillStyle='rgba(88,211,181,.48)';ctx.fillRect(x+2,top,half-2,height);ctx.fillStyle='#9affdf';ctx.fillRect(x+half-3,top,3,height);}
          }
          if(options.showPoc && total===maximum){ctx.strokeStyle='#d9b668';ctx.lineWidth=1;ctx.strokeRect(x-half+.5,top+.5,width-1,height-1);}
          if(options.showNumbers && height>=7 && cellWidth>=14){
            const digits=String(Math.max(row.sellVolume,row.buyVolume)).length;
            const fontSize=Math.min(options.fontLimit,Math.floor(height+1),Math.floor((cellWidth-4)/(.61*digits)));
            if(fontSize>=8){
              drawVolume(row.sellVolume,x-centerOffset,y,fontSize,row.sellVolume>=options.highlight*peakSide || (options.showImbalance && row.sellImbalance),options.sellColor,'#ffe3e8');
              drawVolume(row.buyVolume,x+centerOffset,y,fontSize,row.buyVolume>=options.highlight*peakSide || (options.showImbalance && row.buyImbalance),options.buyColor,'#dcfff3');
            }
          }
        }
        const high=priceToCoordinate(bar.high),low=priceToCoordinate(bar.low),open=priceToCoordinate(bar.open),close=priceToCoordinate(bar.close);
        ctx.strokeStyle=bar.close>=bar.open?options.buyColor:options.sellColor;ctx.lineWidth=1;ctx.beginPath();ctx.moveTo(x,high);ctx.lineTo(x,low);ctx.stroke();
        ctx.fillStyle=ctx.strokeStyle;const bodyWidth=Math.min(4,width);ctx.fillRect(x-bodyWidth/2,Math.min(open,close),bodyWidth,Math.max(2,Math.abs(open-close)));
        if(labelSize>=8 && rows.length){
          const highest=priceToCoordinate((rows.at(-1).level+size-.5)*bar.priceTick);
          const lowest=priceToCoordinate((rows[0].level-.5)*bar.priceTick);
          const header=highest-8;
          ctx.font=labelSize+'px system-ui';
          ctx.fillStyle='#899bae';
          if(reach>=19 && cellWidth>=19){
            if(options.showBarVolume){
              ctx.fillStyle='#93bce4';
              ctx.fillText('VP',x-half-gap-reach/2,header);
            }
            if(options.showBarDelta){
              ctx.fillStyle='#b5c6dc';
              ctx.fillText('Δ',x+half+gap+reach/2,header);
            }
          }
          ctx.fillStyle='#899bae';
          if(cellWidth>=19){
            ctx.fillText('SELL',x-centerOffset,header,cellWidth);
            ctx.fillText('BUY',x+centerOffset,header,cellWidth);
          }
          ctx.fillStyle=bar.delta>=0?options.buyColor:options.sellColor;
          ctx.fillText(`Δ ${bar.delta>0?'+':''}${bar.delta}`,x,lowest+8,available);
          ctx.fillStyle='#c3d4e8';
          ctx.fillText(`Vol ${bar.totalVolume}`,x,lowest+8+labelSize+3,available);
          if(options.showStacked){
            ctx.font='bold '+labelSize+'px system-ui';
            analysis.zones.forEach((zone,index)=>{
              const buy=zone.side==='buy';
              ctx.fillStyle=buy?options.buyColor:options.sellColor;
              ctx.fillText(`${buy?'买':'卖'}失衡 ×${zone.count}`,x,header-13*(index+1),width);
            });
          }
        }
      }
    });
  }
}

// Confirm only closed origin bars. A later bar may end a zone; origin cannot.
export function buildExtendedZones(bars,size,options={},mode='touch'){
 const zones=[];let active=[];
 for(const bar of bars){
  active=active.filter(z=>{
   const hit=mode==='touch'?bar.high>=z.low&&bar.low<=z.high:
     mode==='close'&&bar.closed?(z.side==='buy'?bar.close<z.low:bar.close>z.high):false;
   if(hit){z.endTime=bar.time;z.status=mode==='touch'?'touched':'broken';return false;}return true;
  });
  if(!bar.closed)continue;
  for(const zone of findImbalances(grouped(bar,size),size,options).zones){
   const z={side:zone.side,low:(zone.low-.5)*bar.priceTick,high:(zone.high+size-.5)*bar.priceTick,
    startTime:bar.time,endTime:null,status:'active',count:zone.count};zones.push(z);active.push(z);
  }
 }
 return zones;
}
