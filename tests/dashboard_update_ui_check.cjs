// Production UI: explicit actions, selected-source firmware downloads, small viewports and focus restoration.
const assert = require('node:assert/strict');
const fs = require('node:fs');
let playwright;try {playwright=require('playwright');} catch {playwright=require('/vol1/1000/.tools/battery-browser/node_modules/playwright');}
(async()=>{
  const browser=await playwright.chromium.launch({headless:true,args:['--no-sandbox']});
  try {
    for (const viewport of [{width:320,height:568},{width:390,height:844},{width:844,height:390}]) {
      const context=await browser.newContext({viewport,serviceWorkers:'block'});const page=await context.newPage();const errors=[],requests=[];
      page.on('pageerror',error=>errors.push(error.message));
      await context.route('**/firmware/firmware.json',route=>{requests.push(route.request().url());return route.fulfill({contentType:'application/json',body:JSON.stringify({firmwares:[{profile:'esp32',name:'ESP32 测试固件',url:'/firmware/esp32.bin',version:'fixture',code:'1234'}]})});});
      await context.route('**/firmware/esp32.bin',route=>{requests.push(route.request().url());return route.fulfill({contentType:'application/octet-stream',body:Buffer.from('test fixture, never uploaded to hardware')});});
      await page.goto(process.env.DASHBOARD_URL||'http://127.0.0.1:8787/');
      await page.getByRole('button',{name:'设置',exact:true}).click();
      assert.equal(await page.getByRole('button',{name:'App 更新 · 查看更新',exact:true}).count(),0);
      const entry=page.getByRole('button',{name:'固件更新 · 查看更新',exact:true});await entry.click();
      let dialog=page.getByRole('dialog',{name:'固件更新',exact:true});await dialog.waitFor();
      assert.equal(requests.length,0,'opening a card must not check or download');
      assert.equal(await dialog.getByRole('button').filter({hasText:'×'}).count(),0,'download source must not have a stray close icon');
      await dialog.getByRole('button',{name:'GitHub',exact:true}).click();assert.equal(requests.length,0);
      const check=dialog.getByRole('button',{name:'检查更新',exact:true});await check.click();
      await dialog.getByText('找到 1 款固件',{exact:true}).waitFor();assert(requests[0].startsWith('https://raw.githubusercontent.com/wintsa123/espBmsSetting/updates/firmware/'));
      await dialog.locator('.dropdown-trigger').click();
      await dialog.getByRole('button',{name:'ESP32 测试固件 vfixture',exact:true}).click();
      assert.equal(requests.length,1,'choosing a firmware must not download it');
      await dialog.getByRole('button',{name:'下载所选固件',exact:true}).click();await dialog.getByText('已准备 · esp32.bin · 0 KB',{exact:true}).waitFor();
      assert.equal(requests[1],'https://raw.githubusercontent.com/wintsa123/espBmsSetting/updates/firmware/esp32.bin');
      await dialog.getByRole('button',{name:'Cloudflare',exact:true}).click();assert.equal(await dialog.getByText('已准备 · esp32.bin · 0 KB',{exact:true}).count(),0,'source changes discard downloaded online bytes');
      // 主弹窗：在线下载 + 默认置灰的更新按钮；右上角设置图标进入手动更新二级页面。
      const update=dialog.getByRole('button',{name:'更新',exact:true});
      const gear=dialog.getByRole('button',{name:'手动更新',exact:true});
      await update.waitFor();
      assert.equal(await update.isDisabled(),true,'更新 stays disabled until the online download finishes');
      assert.equal(await gear.count(),1,'固件更新弹窗右上角有设置图标');
      await gear.click();
      const manual=page.getByRole('dialog',{name:'手动更新',exact:true});
      await manual.getByRole('button',{name:'选择本地固件',exact:true}).waitFor();
      assert.equal(await manual.locator('.sheet-head [data-back]').count(),1,'手动更新是带返回箭头的二级页面');
      assert.equal(await manual.locator('.head-actions').count(),0,'二级页面不再显示设置图标');
      const localBytes=Buffer.from('local firmware fixture, never uploaded to hardware');
      await page.route('**/api/ota',route=>route.fulfill({status:200,headers:{'Access-Control-Allow-Origin':'*','Access-Control-Allow-Headers':'*','Access-Control-Allow-Methods':'POST, OPTIONS'},body:'ok'}));
      await manual.locator('input[type=file]').setInputFiles({name:'local.bin',mimeType:'application/octet-stream',buffer:localBytes});
      await manual.getByText('已选择 · local.bin',{exact:false}).waitFor();
      const push=manual.getByRole('button',{name:'推送并更新',exact:true});
      assert.equal(await push.isDisabled(),true,'the four-digit code is still required');
      await manual.locator('input[inputmode="numeric"]').fill('1234');
      assert.equal(await push.isEnabled(),true,'local file plus code enables the manual push');
      const pushedRequest=page.waitForRequest(request=>request.method()==='POST'&&request.url().endsWith('/api/ota'));
      await push.click();
      const request=await pushedRequest;
      assert.equal(request.headers()['x-firmware-code'],'1234','manual push carries the firmware code');
      assert(Buffer.from(request.postDataBuffer()||Buffer.alloc(0)).equals(localBytes),'manual push sends the selected bytes unchanged');
      await page.getByText('设备正在重启',{exact:false}).first().waitFor();
      await manual.locator('.sheet-head [data-back]').click();
      await dialog.getByRole('button',{name:'更新',exact:true}).waitFor();
      assert.equal(await dialog.getByRole('button',{name:'更新',exact:true}).isDisabled(),true,'本地固件改由二级页面推送，主按钮保持置灰');
      // 下载在线固件后，更新按钮才可点击。
      await dialog.getByRole('button',{name:'检查更新',exact:true}).click();
      await dialog.getByText('找到 1 款固件',{exact:true}).waitFor();
      await dialog.locator('.dropdown-trigger').click();
      await dialog.getByRole('button',{name:'ESP32 测试固件 vfixture',exact:true}).click();
      assert.equal(await update.isDisabled(),true,'仅选择固件但未下载时仍置灰');
      await dialog.getByRole('button',{name:'下载所选固件',exact:true}).click();
      await dialog.getByText('已准备 · esp32.bin · 0 KB',{exact:true}).waitFor();
      assert.equal(await update.isEnabled(),true,'下载完成后 更新 可点击');
      const onlineRequest=page.waitForRequest(request=>request.method()==='POST'&&request.url().endsWith('/api/ota'));
      await update.click();
      assert.equal((await onlineRequest).headers()['x-firmware-code'],'1234','在线固件沿用清单里的四位验证码');
      assert(await dialog.evaluate(el=>el.scrollWidth<=el.clientWidth+1),'no horizontal dialog overflow');
      await dialog.getByRole('button',{name:'返回',exact:true}).click();await dialog.waitFor({state:'detached'});
      assert(await entry.evaluate(el=>el===document.activeElement),'closing restores focus to the card');
      await entry.scrollIntoViewIfNeeded();
      fs.mkdirSync('preview',{recursive:true});await page.screenshot({path:`preview/updates-${viewport.width}x${viewport.height}.png`});
      assert.deepEqual(errors,[]);await context.close();
    }
    console.log('PASS: 320px, portrait and short landscape; explicit check/download; selected-source firmware; manual subpage push behind the settings icon; 更新 gated on the download; reset stale file; close/focus; no horizontal overflow');
  } finally {await browser.close();}
})().catch(error=>{console.error(error);process.exitCode=1});
