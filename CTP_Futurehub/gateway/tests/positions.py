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
 p.on('console',lambda m:print(m.text[:150],flush=True) if m.type=='error' else None)
 p.on('pageerror',lambda e:print(e.stack[:500],flush=True))
 def go(sym):
  p.goto('http://127.0.0.1:8904/?symbol='+sym)
  p.wait_for_function('window.rows && rows().length>=500 && tool.bounds',timeout=8000)
  p.wait_for_timeout(400)
 go('TL2703')
 ev=p.evaluate
 box=p.locator('#chart').bounding_box()
 def move(x,y):p.mouse.move(x+box['x'],y+box['y'])
 def drag(x,y,dx,dy):
  move(x,y);p.mouse.down();move(x+dx,y+dy);p.mouse.up();p.wait_for_timeout(100)
 def geo():return ev('tool.boxGeometry(tool.items.at(-1))')
 for name in ['long','short']:
  p.click('#tool-position')
  if name=='short':p.click('#rr-flip')
  assert ev('tool.mode')==name
  drag(300,245,300,0)
  g=geo();print(name,g,ev('tool.items.at(-1)'),errors[:2],flush=True)
  assert (g['target']<g['entry']<g['stop']) if name=='long' else (g['target']>g['entry']>g['stop'])
  original=ev('tool.items')
  p.click('#rr-flip')
  assert ev('tool.items.at(-1).type')!=name
  p.click('#rr-flip')
  assert ev('tool.items')==original
  drag(430,g['stop'],0,2*(g['entry']-g['stop']))
  assert ev('tool.items.at(-1).type')!=name
  p.click('#undo-drawing')
  assert ev('tool.items')==original
  drag(450,g['target'],0,-60 if name=='long' else 60)
  assert abs(geo()['target']-g['target'])>1
  drag(g['right'],g['entry'],65,0)
  assert abs(geo()['right']-g['right']-65)<2
  p.fill('#rr-lots','3');p.press('#rr-lots','Tab')
  assert ev('tool.items.at(-1).lots')==3
  p.click('#undo-drawing');assert ev('tool.items.at(-1).lots')==1
  p.click('#redo-drawing')
  g=geo()
  sign=1 if name=='long' else -1
  drag(430,g['stop'],0,sign*55)
  assert abs(geo()['stop']-g['stop'])>1
  g=geo()
  drag(430,g['entry'],0,-sign*45)
  assert abs(geo()['entry']-g['entry'])>1
  g=geo()
  drag(450,(g['stop']+g['entry'])/2,32,0)
  assert abs(geo()['left']-g['left']-32)<2
  p.fill('#rr-stop',str(ev('tool.items.at(-1).target')))
  p.press('#rr-stop','Tab')
  assert ev('tool.items.at(-1).target!==tool.items.at(-1).stop')
  if name=='long':p.click('#clear-drawings')
 saved=ev('tool.items')
 ev('scale.setVisibleLogicalRange({from:488,to:501})');p.wait_for_timeout(250)
 assert ev('tool.items')==saved
 go('TL2706');assert not ev('tool.items')
 go('TL2703');assert ev('tool.items')==saved
 assert not errors,errors
 print('positions passed')
 b.close()
