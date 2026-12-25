// Canonical bar used by both history snapshots and live minute replacements.
// A live revision replaces the same symbol/barStart; volumes are not added twice.
export function normalizeBar(row){
 const time=row.time??Math.floor(row.barStart/1000);
 let levels=row.levels;
 if(!levels&&row.buyVolumes&&row.sellVolumes)levels=row.buyVolumes.map((buyVolume,i)=>({level:row.baseLevel+i,price:(row.baseLevel+i)*row.priceTick,buyVolume,sellVolume:row.sellVolumes[i]}));
 return {...row,time,barStartMs:row.barStartMs??row.barStart??time*1000,levels:levels||[],revision:row.revision??row.generatedAt??0,totalVolume:row.totalVolume??row.volume??0};
}
// DolphinDB vp_1m adapter. Only a revision committed by vp_1m_manifest is accepted.
export function attachCommittedVp(bar,rows,manifest){
 if(manifest.symbol!==bar.symbol||Number(manifest.barStart)!==bar.barStartMs)return bar;
 const committed=rows.filter(r=>r.symbol===bar.symbol&&Number(r.barStart)===bar.barStartMs&&r.revision===manifest.revision);
 return {...bar,profileLevels:committed.map(r=>({price:r.priceLevel,volume:r.volume}))};
}
// bar_1m cumVolume is an end-of-minute cumulative value, NOT minute volume.
// Supply the previous cumulative baseline from the same trading session, or
// use footprint_1m.totalVolume. Never plot cumVolume directly as minute volume.
export function minuteVolume(current,previous){return previous==null?null:Math.max(0,current-previous);}

// Historical adapter input: JSON timestamps in epoch milliseconds; LONG IDs and
// revision tokens should be serialized as strings when exceeding JS safe integers.
// Join OHLC from bar_1m with footprint arrays; VP revision is independent.
export function assembleHistory({bars,footprints,profiles=[],manifests=[]}){
 return bars.map(ohlc=>{
  const fp=footprints.find(r=>r.symbol===ohlc.symbol&&r.barStart===ohlc.barStart);
  if(!fp)return null;
  let bar=normalizeBar({...ohlc,...fp,closed:true});
  const manifest=manifests.filter(r=>r.symbol===bar.symbol&&Number(r.barStart)===bar.barStartMs).sort((a,b)=>Number(b.revision)-Number(a.revision))[0];
  return manifest?attachCommittedVp(bar,profiles,manifest):bar;
 }).filter(Boolean);
}
