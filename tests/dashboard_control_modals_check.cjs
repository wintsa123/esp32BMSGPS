const assert=require('node:assert/strict');
let chromium;
try { ({chromium} = require('playwright')); }
catch { ({chromium} = require('/vol1/1000/.tools/battery-browser/node_modules/playwright')); }
(async()=>{const browser=await chromium.launch({headless:true,args:['--no-sandbox']});try{
 const page=await browser.newPage({viewport:{width:390,height:844},serviceWorkers:'block'});
 await page.goto(process.env.DASHBOARD_PREVIEW_URL || 'http://127.0.0.1:8787/');await page.getByRole('button',{name:'功能',exact:true}).click();
 const controls=page.getByRole('region',{name:'面板功能控制'});
 const closeCentered = async label => {
  const samples = await page.locator('.dashboard-sheet.center').evaluate(async (sheet, label) => {
   const phone = document.getElementById('phone').getBoundingClientRect();
   const height = sheet.getBoundingClientRect().height;
   const samples = [];
   [...sheet.querySelectorAll('button')].find(button=>button.textContent===label).click();
   await new Promise(resolve => {
    const sample = () => {
     if (!sheet.isConnected) { resolve(); return; }
     const box = sheet.getBoundingClientRect();
     samples.push({center:sheet.classList.contains('center'),x:box.x+box.width/2-phone.x-phone.width/2,y:box.y+box.height/2-phone.y-phone.height/2,height:box.height-height});
     requestAnimationFrame(sample);
    };
    requestAnimationFrame(sample);
   });
   return samples;
  }, label);
  assert(samples.length>0,'sample the exit animation');
  assert(samples.every(frame=>frame.center&&Math.abs(frame.x)<2&&Math.abs(frame.y)<2&&Math.abs(frame.height)<15),'confirmation stays centered with its content throughout exit');
 };
 assert.equal(await controls.locator('#control-dashboard_style, #control-boot_style').count(),0);
 await controls.locator('#control-bluetooth').click();
 const action=page.getByRole('dialog',{name:'开启蓝牙广播',exact:true});await action.waitFor();
 assert.equal(await page.locator('.toast').count(),0,'opening confirmation must not execute');
 assert.equal(await action.locator('.sheet-head button').count(),0);
 await page.waitForTimeout(350);
 const actionBounds=await action.boundingBox();const actionPhone=await page.locator('#phone').boundingBox();
 assert(Math.abs(actionBounds.y+actionBounds.height/2-actionPhone.y-actionPhone.height/2)<2,'action confirmation is centered');
 await page.screenshot({path:'preview/control-action-confirm.png',animations:'disabled'});
 await closeCentered('取消');await action.waitFor({state:'detached'});
 assert.equal(await page.locator('.toast').count(),0,'cancel must not execute');
 await page.waitForFunction(()=>document.activeElement===document.getElementById('control-bluetooth'),{},{timeout:2000});
 await controls.locator('#control-bluetooth').click();
 await page.waitForTimeout(350);
 await closeCentered('确认执行');
 await page.locator('.toast').filter({hasText:'模拟操作完成，未发送到设备'}).waitFor();
 await action.waitFor({state:'detached'});
 await controls.locator('#control-ratio').click();
 const numeric=page.getByRole('dialog',{name:'传动比 × 100',exact:true});await numeric.getByRole('spinbutton').fill('250');
 await page.waitForTimeout(350);await page.screenshot({path:'preview/control-number-modal.png',animations:'disabled'});
 assert.equal(await numeric.locator('[data-back]').count(),0);
 await page.setViewportSize({width:320,height:568});
 assert(await numeric.evaluate(el=>el.scrollWidth<=el.clientWidth));
 await page.keyboard.press('Escape');await numeric.waitFor({state:'detached'});
 await controls.locator('#control-ratio').click();assert.equal(await numeric.getByRole('spinbutton').inputValue(),'100','dismiss cancels draft');
 await page.keyboard.press('Escape');await numeric.waitFor({state:'detached'});
 await controls.locator('#control-bms_disconnect').click();
 const confirm=page.getByRole('dialog',{name:'断开保护板',exact:true});await confirm.getByRole('button',{name:'取消',exact:true}).last().click();await confirm.waitFor({state:'detached'});
 await page.waitForFunction(()=>!document.getElementById('scroll').inert);
 await page.locator('#scroll').evaluate(el=>el.scrollTop=0);
 await page.waitForFunction(()=>!document.querySelector('.topbar-controls').inert);
 await page.getByRole('button',{name:'主题',exact:true}).click();
 const theme=page.getByRole('dialog',{name:'主题',exact:true});await theme.waitFor();
 assert.equal(await theme.locator('.sheet-head button').count(),0);
 await page.keyboard.press('Escape');await theme.waitFor({state:'hidden'});
 await page.waitForFunction(()=>document.activeElement===document.querySelector('.theme-trigger'));
 console.log('PASS: centered action confirmations, cancel without execution, focus restoration, compact numeric bottom modal, keyboard dismissal, draft cancellation, narrow layout, confirmation');
}finally{await browser.close()}})().catch(e=>{console.error(e);process.exitCode=1});
