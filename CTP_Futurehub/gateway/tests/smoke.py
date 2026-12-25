from playwright.sync_api import sync_playwright
import sys
with sync_playwright() as w:
 b=w.chromium.launch(args=['--disable-background-timer-throttling','--disable-renderer-backgrounding','--disable-backgrounding-occluded-windows'])
 for port in sys.argv[1:]:
  p=b.new_page()
  p.on('pageerror',lambda e: print('err',e.stack[:500]))
  p.on('console',lambda e: print(e.type,e.text[:150]) if e.type in ['error','warning'] else None)
  p.goto('http://127.0.0.1:'+port+'/')
  p.wait_for_timeout(3500)
  print(p.url,p.locator('body').inner_text()[-250:],p.locator('#depth tr').count())
  p.close()
 b.close()
