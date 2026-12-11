const assert = require('node:assert/strict');
let chromium;
try { ({ chromium } = require('playwright')); }
catch { ({ chromium } = require('/vol1/1000/.tools/battery-browser/node_modules/playwright')); }
(async () => {
  const browser = await chromium.launch({ headless: true, args: ['--no-sandbox'] });
  try {
    const page = await browser.newPage({ viewport: { width: 390, height: 844 }, serviceWorkers: 'block' });
    const dashboardUrl = process.env.DASHBOARD_URL || 'http://127.0.0.1:8788/';
    const sent = [];
    await page.route('**/api/**', async route => {
      const request = route.request();
      const url = new URL(request.url());
      const path = url.pathname + url.search;
      let result = {};
      if (path === '/api/settings/manifest') result = { protocol_version: 1, sections: [{id:'device', label:{zh:'设备',en:'Device'},submit:{endpoint:'/api/config',method:'POST'}, items:[
        {id:'brightness',kind:'range',label:{zh:'亮度',en:'Brightness'},value:80,min:10,max:100,step:1},
        {id:'bms_type',kind:'select',label:{zh:'保护板类型',en:'BMS type'},value:'ant',options:[{value:'ant',label:{zh:'蚂蚁 ANT',en:'ANT'}},{value:'jk',label:{zh:'极空 JK',en:'JK'}}]},
        {id:'language',kind:'select',label:{zh:'语言',en:'Language'},value:'zh',options:[{value:'zh',label:{zh:'中文',en:'Chinese'}}]},
      ]}, {id:'bms',label:{zh:'BMS',en:'BMS'}, items:[{id:'bms_mac',kind:'choice',label:{zh:'蓝牙连接',en:'Bluetooth'},value:null,options_endpoint:'/api/bms/candidates',submit_endpoint:'/api/bms/bind',submit_key:'mac'}]}] };
      if (path === '/api/settings/manifest') result.sections.push({id:'update',label:{zh:'固件更新',en:'Firmware update'},items:[{id:'firmware_file',kind:'upload',label:{zh:'上传固件',en:'Upload firmware'},endpoint:'/api/ota',code_header:'X-OTA-Code',accept:'.bin'}]});
      if (path === '/api/status') result = {version:'WEB-TEST',gps_fix:true,gps_satellite_info_valid:true,gps_fix_dimension:3,gps_constellation_mask:7,gps_satellites_visible:18,gps_satellites_used:9,gps_average_cn0:32,gps_hdop_valid:true,gps_hdop_centi:85};
      if (path === '/api/config') result = { bms_type: 'ant', ant_channel: 1 };
      if (path.startsWith('/api/controls?')) {
        const byGroup = {
          vehicle: [{ id: 'ratio', zh: '传动比 × 100', en: 'Gear ratio × 100', value: 100, min: 50, max: 1000, step: 1 }],
          display: [
            { id: 'dashboard_style', zh: '仪表样式', en: 'Dashboard style', value: 0, min: 0, max: 2, step: 1 },
            { id: 'boot_style', zh: '开机动画', en: 'Boot animation', value: 1, min: 0, max: 2, step: 1 },
            { id: 'dashboard', zh: '显示仪表首页', en: 'Show dashboard' },
            { id: 'range', zh: '满电预估续航 (km)', en: 'Full-charge range (km)', value: 100, min: 0, max: 9999, step: 1 },
          ],
          system: [{ id: 'restore', zh: '恢复默认设置', en: 'Restore defaults', confirm: true }],
        };
        result = { controls: byGroup[path.split('=')[1]] ?? [] };
      }
      if (path === '/api/bms/candidates') result = {candidates:[{mac:'AA:BB:CC:DD:EE:FF',name:'测试保护板',rssi:-48}]};
      if (request.method() === 'POST') sent.push({ path, body: request.postDataJSON() ?? {} });
      await route.fulfill({ json: result });
    });
    await page.route('**/firmware/firmware.json', route => route.fulfill({ json: { firmwares: [] } }));
    await page.goto(dashboardUrl);
    await page.getByRole('button', { name: '设置', exact: true }).click();
    await page.getByText('自定义局域网地址', { exact: true }).click();
    await page.getByLabel('设备地址', { exact: true }).fill(new URL(dashboardUrl).origin);
    await page.getByRole('button', { name: '连接 Wi-Fi 设备', exact: true }).click();
    await page.getByRole('button', { name: '固件更新 · 查看更新', exact: true }).click();
    const firmware = page.getByRole('dialog', {name:'固件更新',exact:true});
    const update = firmware.getByRole('button', { name: '更新', exact: true });
    await update.waitFor();
    assert.equal(await update.isDisabled(), true, '更新 stays disabled until an online firmware is downloaded');
    assert.deepEqual(await firmware.locator('.sheet-head button').evaluateAll(nodes => nodes.map(node => node.getAttribute('aria-label'))), ['手动更新'], '弹层头部只有手动更新的设置图标');
    await firmware.getByRole('button', { name: '手动更新', exact: true }).click();
    const manual = page.getByRole('dialog', {name:'手动更新',exact:true});
    await manual.getByRole('button', { name: '选择本地固件', exact: true }).waitFor();
    await manual.locator('input[type="file"]').waitFor({state:'attached'});
    // 面板在清单里声明了上传项时，手动页的推送按钮沿用设备给的名称。
    await manual.getByRole('button', { name: '上传固件', exact: true }).waitFor();
    await manual.locator('.sheet-head [data-back]').click();
    await firmware.getByRole('button', { name: '更新', exact: true }).waitFor();
    await page.keyboard.press('Escape');await firmware.waitFor({state:'detached'});
    await page.getByRole('button', { name: '功能', exact: true }).click();
    const controls = page.getByRole('region', { name: '面板功能控制' });
    assert.equal(await controls.getByRole('button', { name: '读取 / 刷新' }).count(), 0);
    await controls.locator('#control-brightness').waitFor({state:'attached'});
    assert.equal(await controls.locator('#control-restore').evaluate(row => row === row.parentElement.querySelector('.feature-row:last-child')), true, 'read device controls also place destructive operations last');
    for(const value of ['3D 定位，测速精准','GPS+BDS+GLONASS 三模','18 可见 / 9 有效，测速稳定','32 dBHz，越大越好','0.85，优秀']) await controls.getByText(value,{exact:true}).waitFor();
    await controls.locator('#control-ratio').click();
    const editor = page.getByRole('dialog');
    const submit = (name, path) => Promise.all([
      page.waitForResponse(response => response.request().method() === 'POST' && new URL(response.url()).pathname === path),
      editor.getByRole('button', { name, exact: true }).click(),
    ]);
    const ratio = editor.getByRole('spinbutton');
    await ratio.fill('250');
    await submit('应用', '/api/controls');
    assert.deepEqual(sent[0], { path: '/api/controls', body: { action: 'ratio', value: 250 } });
    await ratio.fill('1001');
    await editor.getByRole('button', { name: '应用', exact: true }).click();
    assert.equal(sent.length, 1);
    await editor.getByRole('button',{name:'取消',exact:true}).click();
    await editor.waitFor({state:'detached'});
    await controls.locator('#control-restore').click();
    assert.equal(sent.length, 1);
    await editor.getByRole('button', { name: '取消', exact: true }).click();
    await editor.waitFor({state:'detached'});
    await controls.locator('#control-restore').click();
    await submit('确认执行', '/api/controls');
    await editor.waitFor({state:'detached'});
    await controls.locator('#control-ant_channel').click();
    await submit('应用', '/api/config');
    assert.deepEqual(sent[2].body, { ant_channel: 1 });
    await page.keyboard.press('Escape');await editor.waitFor({state:'detached'});
    assert.equal(await controls.locator('#control-dashboard_style, #control-boot_style, #control-dashboard').count(), 0);
    await controls.locator('#control-range').click();
    assert.equal(await editor.getByRole('spinbutton').inputValue(), '100');
    await editor.getByRole('spinbutton').fill('120');
    await submit('应用', '/api/controls');
    assert.deepEqual(sent[3],{path:'/api/controls',body:{action:'range',value:120}});
    await page.keyboard.press('Escape');await editor.waitFor({state:'detached'});
    await controls.locator('#control-bms_type').click();
    await editor.getByRole('radio',{name:'极空 JK',exact:true}).check();
    await submit('应用', '/api/config');
    assert.deepEqual(sent[4],{path:'/api/config',body:{bms_type:'jk'}});
    await page.keyboard.press('Escape');await editor.waitFor({state:'detached'});
    await controls.locator('#control-brightness').click();
    await editor.getByRole('spinbutton').fill('55');await submit('应用', '/api/config');
    assert.deepEqual(sent[5],{path:'/api/config',body:{brightness:55}});
    await page.keyboard.press('Escape');await editor.waitFor({state:'detached'});
    await controls.locator('#control-bms_mac').click();
    await editor.getByRole('button',{name:'ESP 扫描绑定',exact:true}).click();
    await submit('扫描设备', '/api/bms/scan');
    await editor.getByRole('button',{name:'刷新列表',exact:true}).click();
    await editor.getByRole('button',{name:/测试保护板/}).click();
    await editor.getByRole('button',{name:'绑定所选设备',exact:true}).click();
    await submit('确认执行', '/api/bms/bind');
    assert.deepEqual(sent[6],{path:'/api/bms/scan',body:{}});
    assert.deepEqual(sent[7],{path:'/api/bms/bind',body:{mac:'AA:BB:CC:DD:EE:FF'}});
    await page.keyboard.press('Escape');await editor.waitFor({state:'detached'});
    await controls.scrollIntoViewIfNeeded();
    await page.screenshot({ path: 'preview/app-device-controls.png', fullPage: true });
    await page.setViewportSize({ width: 320, height: 568 });
    assert(await controls.evaluate(el => el.scrollWidth <= el.clientWidth));
    console.log('PASS: control readback, numeric payload/bounds, destructive confirmation/cancel, ANT config, narrow layout');
  } finally { await browser.close(); }
})().catch(error => { console.error(error); process.exitCode = 1; });
