const assert = require('node:assert/strict');

module.exports = async ({browser, page, publish, http, expectText, sleep}) => {
  for (const name of ['Patient Monitoring','Room Monitoring','Nurse Station','System Monitoring']) {
    assert.equal(await page.getByRole('heading',{name,exact:true}).count(),1);
  }
  const fixture = {
    gas_level:0,bed_weight:1,bed_exit:0,nurse_call:0,optical_link:4,
    heart_status:3,spo2_status:3,heart:77,spo2:98,room_light:0,fan:0,
  };
  await publish('availability',1,true);
  for (const [key,value] of Object.entries(fixture)) await publish(key,value);
  await publish('surface_temp',33.2);
  await expectText(page,'surface-temp','--');
  await publish('surface_status',1);
  await publish('surface_temp',85);
  await publish('surface_temp',-127);
  await publish('surface_temp','NaN');
  await expectText(page,'surface-temp','--');
  await publish('surface_temp',33.2);
  await expectText(page,'surface-temp','33.2');
  await expectText(page,'health-db','Available');
  await publish('surface_status',2);
  await expectText(page,'surface-temp','--');
  await page.locator('#active-alerts [data-alert="patient_sensor"]').waitFor();
  await publish('surface_status',1);
  await publish('surface_temp',34.5);
  await expectText(page,'surface-temp','34.5');
  const stored=(await fetch(http+'/hospital/monitor/samples?metric=surface_temp').then(r=>r.json())).points;
  assert(stored.length>=1 && stored.length<=2 && new Set(stored.map(p=>p.minute)).size===stored.length);
  assert.equal((await fetch(http+'/hospital/monitor/samples?metric=bad')).status,400);
  await page.getByRole('button',{name:'Surface history'}).click();
  await page.locator('#monitor-trend circle').waitFor();
  await page.getByRole('button',{name:'Close',exact:true}).click();
  await publish('noise_status',1);
  await publish('noise_relative',48);
  await publish('noise_class',1);
  await publish('noise_sustained',0);
  await expectText(page,'noise-level','48%');
  await expectText(page,'noise-state','Moderate');
  await publish('noise_class',2);
  await expectText(page,'noise-state','Loud');
  assert.equal(await page.locator('#active-alerts [data-alert="noise"]').count(),0);
  await publish('noise_sustained',1);
  await page.locator('#active-alerts [data-alert="noise"][data-severity="info"]').waitFor();
  await publish('surface_warning',1);
  await page.locator('#active-alerts [data-alert="surface"][data-severity="warning"]').waitFor();
  await publish('nurse_call',1);
  await publish('bed_exit',1);
  await publish('gas_level',3);
  const gas=page.locator('#active-alerts [data-alert="gas"]');
  await gas.waitFor();
  assert.equal(await page.locator('#active-alerts .alert-row').first().getAttribute('data-severity'),'emergency');
  const alarmId=await gas.getAttribute('data-alert-id');
  await publish('gas_level',3);await publish('gas_level',3);
  assert.equal(await gas.count(),1);
  assert.equal(await gas.getAttribute('data-alert-id'),alarmId);
  const denied=await fetch(http+'/hospital/monitor/ack',{method:'POST',headers:{
    Origin:'http://another.test','Content-Type':'application/json','X-Hospital-Alert':'ack'
  },body:JSON.stringify({id:Number(alarmId)})});
  assert.equal(denied.status,403);
  assert(await page.getByRole('button',{name:'Test alarm'}).isDisabled());
  await page.getByRole('button',{name:'Enable Alarm Sound'}).click();
  const disable=page.getByRole('button',{name:'Disable Alarm Sound'});
  await disable.waitFor();
  assert(await page.getByRole('button',{name:'Test alarm'}).isEnabled());
  await page.getByRole('button',{name:'Test alarm'}).click();
  await expectText(page,'alarm-audio-state','Test tone played in this tab');
  await disable.click();
  assert(await page.getByRole('button',{name:'Test alarm'}).isDisabled());
  await gas.getByRole('button',{name:'Acknowledge',exact:true}).click();
  await gas.getByText(/Acknowledged/).waitFor();
  assert.equal(await gas.getAttribute('data-alert-id'),alarmId,'acknowledged condition stays active');
  await expectText(page,'nurse_call','Active');

  await publish('availability',0,true);
  await expectText(page,'connection','Offline');
  await gas.getByText(/not currently verified/).waitFor();
  await publish('availability',1,true);
  await publish('gas_level',3);
  await expectText(page,'connection','Live');
  assert.equal(await gas.getAttribute('data-alert-id'),alarmId);
  await publish('gas_level',0);
  await gas.waitFor({state:'detached'});
  await page.getByText('Resolved alerts',{exact:true}).click();
  await page.locator(`#resolved-alerts [data-alert-id="${alarmId}"]`).waitFor();
  await publish('nurse_call',0);
  await publish('bed_exit',0);
  await publish('surface_status',1);
  await publish('surface_warning',0);
  await publish('noise_status',1);
  await publish('noise_sustained',0);
  await publish('noise_relative',36);
  await publish('surface_temp',34);
  await expectText(page,'surface-temp','34.0');
  await expectText(page,'noise-level','36%');
  const mobile = await browser.newPage({viewport:{width:390,height:844},isMobile:true,hasTouch:true});
  try {
    await mobile.goto(http+'/hospital');
    await expectText(mobile,'surface-temp','34.0');
    assert(await mobile.evaluate(()=>document.documentElement.scrollWidth <= innerWidth + 1));
  } finally { await mobile.close(); }
  await sleep(6200);
  await expectText(page,'surface-temp','--');
  await expectText(page,'noise-level','--');
  return [
    'exhibition sections and responsive viewport',
    'DS18B20 gating, bad values and stale data',
    'noise classes, sustained events and stale data',
    'valid SQLite chart samples, minute deduplication and chart rendering',
    'server alert priority, duplicate suppression, acknowledgment distinct from resolution',
    'audio enable, test pattern request and disable in headless Chrome',
    'alert remains active during disconnect and revalidates after reconnect',
  ];
};
