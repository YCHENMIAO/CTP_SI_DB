import asyncio,statistics,json,urllib.request,time
from playwright.async_api import async_playwright
base='http://127.0.0.1:18904'
def health():
 return json.load(urllib.request.urlopen(base+'/api/health'))
async def test():
 async with async_playwright() as w:
  browser=await w.chromium.launch(args=['--disable-background-timer-throttling','--disable-renderer-backgrounding','--disable-backgrounding-occluded-windows'])
  ctx=await browser.new_context()
  await ctx.add_init_script("window.times=[];window.addEventListener('gateway-draw',e=>times.push(e.detail))")
  pages=await asyncio.gather(*(ctx.new_page() for _ in range(10)))
  for p in pages:p.on('pageerror',lambda err: print('JS',err))
  for different in [False,True]:
   await asyncio.gather(*(p.goto(base+'/?symbol=TL_R'+str(100+i*different)) for i,p in enumerate(pages)))
   await asyncio.sleep(3)
   await asyncio.gather(*(p.evaluate('times.length=0') for p in pages))
   h=health();start=time.monotonic()
   await asyncio.sleep(16)
   k=health()
   data=await asyncio.gather(*(p.evaluate('times') for p in pages))
   x=sorted(sum(data,[]))
   print('different',different,'counts',list(map(len,data)),'rows/s',round(sum(k[f]-h[f] for f in ['ticks','snapshots'])/(time.monotonic()-start)),'p95,p99',[x[int(len(x)*i)] for i in [.95,.99]] if x else [],'queries',k['queries']-h['queries'],'drops',k['drops'],flush=True)
  await browser.close()
asyncio.run(test())
