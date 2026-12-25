"""Run against 8904 in a disposable browser profile. No production JS debug hooks."""
from playwright.sync_api import sync_playwright
import sys
from pathlib import Path
with sync_playwright() as w:
 b=w.chromium.launch()
 p=b.new_page(viewport={'width':1280,'height':740})
 errors=[]
 p.on('pageerror',lambda e:errors.append(str(e)))
 def expose(route):
  response=route.fetch()
  js=response.text()+"\nwindow.tool=drawingTool; window.rows=sorted; window.scale=chart.timeScale();"
  route.fulfill(response=response,body=js)
 p.route('**/footprint.js',expose)
 if '--local' in sys.argv:
  for name in ['drawing-controller.js','footprint.css']:
   p.route('**/'+name,lambda route:route.fulfill(path='../web/'+route.request.url.split('/')[-1]))
 p.goto('http://127.0.0.1:8904/?symbol=TL2703')
 p.wait_for_function('window.rows && rows().length>=500 && tool.bounds')
 p.wait_for_timeout(450)
 ev=p.evaluate
 def click(id):p.locator('#'+id).click(timeout=2000)
 box=p.locator('#chart').bounding_box()
 def pos(x,y):return box['x']+x,box['y']+y
 def drag(x,y,a,c):
  p.mouse.move(*pos(x,y));p.mouse.down();p.mouse.move(*pos(a,c),steps=6);p.mouse.up()
 print('time axis',ev('[rows()[0].time,rows().at(-1).time,tool.bounds.width,scale.getVisibleLogicalRange()]'))
 for name in ['rangeVP','rangeDelta','avwap','flowStats','vertical','trend','rectangle','measure','ray','horizontal','text']:
  click('tool-'+name)
  assert ev('tool.mode')==name
  if name in ('vertical','ray','horizontal','text','avwap'):p.mouse.click(*pos(345,205))
  else:drag(345,205,670,310)
  if name=='text':
   p.fill('#note-value','check');p.click('#note .accept')
  p.wait_for_timeout(120)
  check=ev('''()=>{const a=tool.items.at(-1)?.a;if(!a)return null;
   return [Math.round(tool.pixel(a).x),a.time,tool.flowHits.size,tool.mode]}''')
  print(name,check,flush=True)
  if '--check' in sys.argv:
   assert check and 0<=check[0]<1000 and check[-1]=='browse'
   if name in ['rangeVP','rangeDelta','flowStats']:assert check[2]
  click('clear-drawings')
 click('tool-trend');click('tool-trend')
 assert ev('tool.mode')=='browse'
 click('tool-rectangle');p.mouse.click(*pos(270,204));p.keyboard.press('Escape')
 assert ev('!tool.anchor && !tool.items.length')
 ev("document.querySelector('#snap-mode').value='strong'")
 click('magnet')
 assert p.input_value('#snap-mode')=='off'
 click('tool-trend');drag(290,200,650,300)
 geom='''()=>tool.items.map(i=>[tool.pixel(i.a).x,tool.pixel(i.b).x])'''
 x,y=ev(geom)[0]
 assert abs(x-290)<1 and abs(y-650)<1,(x,y)
 drag(470,250,530,270)
 print('drag',ev(geom))
 assert abs(ev(geom)[0][0]-350)<1
 click('undo-drawing');assert abs(ev(geom)[0][0]-290)<1
 click('redo-drawing');assert abs(ev(geom)[0][0]-350)<1
 click('magnet');assert p.input_value('#snap-mode')=='strong'
 click('lock');assert p.is_disabled('#tool-ray')
 click('lock');click('visibility');assert ev('!tool.visible')
 click('visibility');assert ev('tool.visible')
 click('older');p.wait_for_function('rows().length>500')
 p.wait_for_timeout(250)
 assert ev('Math.abs(tool.logicalAt(tool.items[0].a)-rows().findIndex(b=>b.time===tool.items[0].a.time)-tool.items[0].a.offset)<1e-6')
 ev('''()=>{let arr=rows(),i=arr.findIndex((b,j)=>j>0&&b.time-arr[j-1].time>3600);
 if(i<1)throw Error('missing test gap');
 scale.setVisibleLogicalRange({from:i-2.5,to:i+2.5});window.gapIndex=i;}''')
 p.wait_for_timeout(180)
 click('tool-rangeVP')
 x,y=ev('[scale.logicalToCoordinate(gapIndex-1),scale.logicalToCoordinate(gapIndex)]')
 drag(x,205,y,285)
 p.wait_for_timeout(150)
 assert ev('tool.items.at(-1).a.time===rows()[gapIndex-1].time && tool.items.at(-1).b.time===rows()[gapIndex].time')
 assert ev('Math.abs(tool.pixel(tool.items.at(-1).b).x-tool.pixel(tool.items.at(-1).a).x-tool.spacing())<1')
 print('gap check, magnet, lock, visibility, pagination, undo/redo passed; errors',errors)
 assert not errors
 b.close()
