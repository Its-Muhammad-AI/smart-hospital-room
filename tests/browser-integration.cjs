// This test publishes simulated values only. Run on the isolated test ports.
const assert = require('node:assert/strict');
const {createRequire} = require('node:module');
const {randomUUID} = require('node:crypto');
const libraries = createRequire(process.env.SMART_HOSPITAL_NODE_RED_PACKAGE);
const mqtt = libraries('mqtt');
const WS = libraries('ws');
const {chromium} = require(process.env.SMART_HOSPITAL_PLAYWRIGHT);
const http = 'http://127.0.0.1:21880';
const broker = 'mqtt://127.0.0.1:21884';
const sleep = ms => new Promise(resolve=>setTimeout(resolve,ms));
const testUser = process.env.SMART_HOSPITAL_TEST_PUBLISHER;
const subscriber = process.env.SMART_HOSPITAL_TEST_SUBSCRIBER;
const options = {protocolVersion:5,reconnectPeriod:0,connectTimeout:2500};

async function openMqtt(username,password) {
  const client = mqtt.connect(broker,{...options,username,password});
  try {
    await new Promise((resolve,reject)=>{client.once('connect',resolve);client.once('error',reject);});
    return client;
  } catch (error) { client.end(true); throw error; }
}

function collect(ws) {
  const map = new Map();
  ws.on('message',raw=>{
    const item=JSON.parse(raw);
    if (item.type==='update') map.set(item.k,{...item,received:Date.now()});
  });
  return map;
}

async function expectText(page,id,target) {
  await page.waitForFunction(([key,text])=>document.getElementById(key).textContent===text,[id,target],{timeout:5000});
}

async function expectTone(page,id,tone) {
  await page.waitForFunction(([key,state])=>document.getElementById(key).dataset.tone===state,[id,tone],{timeout:5000});
}

function stat(samples) {
  const sorted=[...samples].sort((a,b)=>a-b);
  return {samples:sorted.length,min:sorted[0],median:sorted[Math.floor(sorted.length/2)],p95:sorted[Math.ceil(sorted.length*.95)-1],max:sorted.at(-1)};
}

async function main() {
  assert(testUser && subscriber,'Use unique isolated test credentials.');
  const response=await fetch(`${http}/hospital`);
  assert.equal(response.status,200);
  const ws=new WS(http.replace('http','ws')+'/ws/hospital');
  const observed=collect(ws);
  await new Promise((resolve,reject)=>{ws.on('open',resolve);ws.on('error',reject);});
  await assert.rejects(openMqtt(undefined,undefined));
  await assert.rejects(openMqtt('room01',randomUUID()));
  const publisher=await openMqtt('room01',testUser);
  const reader=await openMqtt('dashboard',subscriber);
  const commandTopic='anas_room1/control/set';
  const resultTopic='anas_room1/control/result';
  let denied=await reader.publishAsync('anas_room1/room_light','1',{qos:1}).catch(e=>e);
  assert.equal(denied.reasonCode ?? denied.code,135,'subscriber cannot write');
  denied=await publisher.publishAsync('other/room_light','1',{qos:1}).catch(e=>e);
  assert.equal(denied.reasonCode ?? denied.code,135,'publisher cannot write outside the room');
  denied=await publisher.publishAsync(commandTopic,'unexpected',{qos:1}).catch(e=>e);
  assert.equal(denied.reasonCode ?? denied.code,135,'room cannot publish a dashboard command');
  denied=await reader.publishAsync(resultTopic,'unexpected',{qos:1}).catch(e=>e);
  assert.equal(denied.reasonCode ?? denied.code,135,'dashboard cannot fake a device confirmation');
  const publisherReads=[];
  publisher.on('message',topic=>publisherReads.push(topic));
  await publisher.subscribeAsync('anas_room1/#',{qos:1}).catch(error=>{
    assert(error.packet?.granted?.every(code=>code>=128),'unexpected subscription failure');
  });
  const publish=(key,value,retain=false)=>publisher.publishAsync(`anas_room1/${key}`,String(value),{qos:1,retain});
  const browser=await chromium.launch({executablePath:process.env.SMART_HOSPITAL_CHROME,headless:true});
  try {
    const page=await browser.newPage({viewport:{width:1448,height:1086}});
    const errors=[];
    page.on('pageerror',error=>errors.push(error.message));
    await page.goto(`${http}/hospital`);
    await expectText(page,'heart','--');
    await expectText(page,'spo2','--');
    await expectText(page,'bed_weight','--');
    await expectText(page,'connection','Waiting for device');
    await expectTone(page,'nurse_call-card','unavailable');
    await publish('availability',1,true);
    await publish('smoke',422);
    await publish('air',177);
    await publish('temp',24.1);
    await publish('humidity',50);
    await publish('gas_level',0);
    await publish('fan',0);
    await publish('motion',0);
    await publish('bed_weight',1);
    await publish('bed_exit',0);
    await publish('room_light',0);
    await publish('nurse_call',0);
    await expectText(page,'connection','Live');
    await expectText(page,'summary','Monitoring');
    for (const [key,value] of Object.entries({temp:'24.1',humidity:'50',fan:'Off',motion:'Clear',bed_weight:'Occupied',room_light:'Off',nurse_call:'Standby'})) {
      await expectText(page,key,value);
    }
    await expectText(page,'smoke-note','Normal');
    await expectText(page,'air-note','Normal');
    assert.equal(await page.locator('#gas-dial-bands use').count(),6);
    const initialNeedle=await page.locator('#needle-smoke').evaluate(el=>parseFloat(el.style.getPropertyValue('--needle-angle')));
    assert(initialNeedle < -55,'a normal reading keeps the needle in the green section');
    assert(!((await page.locator('#smoke-card').textContent()).includes('422')),'raw ADC is hidden on the main card');
    await expectText(page,'gas-status','Normal');
    assert.equal(await page.locator('#gas-badge-icon').getAttribute('href'),'#i-shield');
    await expectTone(page,'climate-card','active');
    await expectTone(page,'bed_weight-card','active');
    const idlePaint={};
    for (const key of ['nurse_call','motion','room_light','fan']) {
      await expectTone(page,`${key}-card`,'idle');
      idlePaint[key]=await page.locator(`#${key}-card`).evaluate(el=>getComputedStyle(el).backgroundImage);
    }
    assert.equal(publisherReads.length,0,'publisher cannot receive room data');
    await publish('fan',''); await publish('fan',2); await publish('temp','Infinity');
    await sleep(100);
    assert.equal((await page.locator('#temp').textContent()),'24.1');
    assert.equal((await page.locator('#fan').textContent()),'Off');

    await publish('heart_status',0);
    await expectText(page,'vitals-status','Sensor unavailable');
    await publish('heart_status',1);
    await expectText(page,'vitals-status','Place finger');
    await publish('heart',72);
    await expectText(page,'heart','--');
    await publish('heart_status',2);
    await expectText(page,'vitals-status','Measuring…');
    await publish('heart_status',3);
    await expectText(page,'vitals-status','Waiting for reading');
    await publish('heart',74);
    await expectText(page,'heart','74');
    await expectTone(page,'heart-card','active');
    await expectText(page,'spo2','--');
    await publish('spo2_status',1);
    await expectText(page,'spo2-state','Place finger');
    await publish('spo2_status',2);
    await expectText(page,'spo2-state','Measuring…');
    await publish('spo2',97);
    await expectText(page,'spo2','--');
    await publish('spo2_status',3);
    await expectText(page,'spo2-state','Waiting for reading');
    await publish('spo2',101);
    await publish('spo2',98);
    await expectText(page,'spo2','98');
    await expectTone(page,'spo2-card','active');
    await expectText(page,'heart','74');
    await publish('spo2_status',1);
    await expectText(page,'spo2-state','Place finger');
    await expectText(page,'spo2','--');
    await publish('heart_status',1);
    await expectText(page,'vitals-status','Place finger');
    await expectText(page,'heart','--');
    await publish('optical_link',1);
    await expectText(page,'vitals-status','Check sensor connection');
    await publish('heart_status',3);
    await publish('heart',80);
    await expectText(page,'heart','--');
    assert.equal(observed.get('heart').v,74,'failed sensor link must block new values');
    await publish('optical_link',2);
    await expectText(page,'vitals-status','Unexpected sensor ID');
    await publish('optical_link',3);
    await expectText(page,'vitals-status','Waiting for samples');
    await publish('heart_status',1);
    await publish('optical_link',4);
    await expectText(page,'vitals-status','Place finger');

    const second=await browser.newPage({viewport:{width:390,height:844},isMobile:true,deviceScaleFactor:2,hasTouch:true});
    await second.goto(`${http}/hospital`);
    await expectText(second,'bed_weight','Occupied');
    await expectText(second,'vitals-status','Place finger');
    await expectText(second,'heart','--');
    await expectText(second,'spo2','--');
    assert(await second.locator('#events-empty').isVisible(),'snapshot does not fabricate activity');
    assert(await second.evaluate(()=>document.documentElement.scrollWidth<=innerWidth),'mobile layout fits the viewport');
    await second.close();

    // Mutation timestamps are captured inside the same Windows host as the publisher.
    await page.evaluate(()=>{
      window.displayed={};
      const element=document.getElementById('nurse_call');
      new MutationObserver(()=>{window.displayed[element.textContent]=Date.now();}).observe(element,{childList:true,subtree:true,characterData:true});
    });
    const wsDelays=[],browserDelays=[];
    for (let i=0;i<30;i++) {
      if (i%8===0) await publish('smoke',422+i);
      const value=(i+1)%2, label=value?'Active':'Standby';
      const start=Date.now();
      await publish('nurse_call',value);
      await expectText(page,'nurse_call',label);
      await expectTone(page,'nurse_call-card',value?'active':'idle');
      const result=await page.evaluate(text=>window.displayed[text],label);
      assert(result>=start);
      browserDelays.push(result-start);
      const frame=observed.get('nurse_call');
      assert.equal(frame.v,value);
      wsDelays.push(frame.received-start);
      await sleep(70);
    }
    await publish('bed_weight',0);
    await expectTone(page,'bed_weight-card','idle');
    await publish('bed_exit',1);
    await expectText(page,'summary','Bed exit alert');
    await expectTone(page,'bed_weight-card','alert');
    await publish('smoke',960);await publish('gas_level',2);
    await expectText(page,'summary','Gas warning');
    assert.equal(await page.locator('#ck-smoke-icon').getAttribute('href'),'#i-flame');
    assert.equal(await page.locator('#gas-badge-icon').getAttribute('href'),'#i-warning');
    await publish('smoke',1710);await publish('gas_level',3);
    await expectText(page,'summary','High gas alert');
    await expectTone(page,'safety-card','danger');
    await expectText(page,'smoke-note','High smoke / gas reading');
    const warningAngle=await page.locator('#needle-smoke').evaluate(el=>parseFloat(el.style.getPropertyValue('--needle-angle')));
    assert(warningAngle>=55,'the needle moves into the red section when raw smoke rises');
    assert.equal(await page.locator('#gas-badge-icon').getAttribute('href'),'#i-flame');
    for (const key of ['nurse_call','motion','room_light','fan']) {
      await publish(key,1);
      await expectTone(page,`${key}-card`,'active');
      const activePaint=await page.locator(`#${key}-card`).evaluate(el=>getComputedStyle(el).backgroundImage);
      assert.notEqual(activePaint,idlePaint[key],`${key} changes the full card background`);
      await publish(key,0);
      await expectTone(page,`${key}-card`,'idle');
      assert.equal(await page.locator(`#${key}-card`).evaluate(el=>getComputedStyle(el).backgroundImage),idlePaint[key]);
      await publish(key,1);
    }
    await expectText(page,'fan','On');
    await expectText(page,'motion','Detected');
    await expectText(page,'room_light','On');
    await publish('temp',26);await publish('humidity',59);
    await expectText(page,'climate-status','Check Climate');
    await expectTone(page,'temp-card','alert');
    await page.getByRole('button',{name:/MQ-2 smoke/}).click();
    await expectText(page,'chart-title','MQ-2 smoke trend');
    await expectText(page,'chart-reading','Current reading: 1710 raw ADC');
    assert(await page.getByRole('dialog').isVisible(),'reading opens its trend');
    await page.getByRole('button',{name:'Close',exact:true}).click();
    if (process.env.SMART_HOSPITAL_SCREENSHOT) await page.screenshot({path:process.env.SMART_HOSPITAL_SCREENSHOT,fullPage:true});
    await publish('smoke',422);
    await expectText(page,'smoke-note','Normal');
    assert.equal(await page.locator('#needle-smoke').evaluate(el=>parseFloat(el.style.getPropertyValue('--needle-angle'))),initialNeedle);

    // The history records state changes, including when no dashboard is open.
    const readHistory=async()=> (await fetch(`${http}/hospital/history`)).json();
    const motionBefore=(await readHistory()).records.map(record=>record.id);
    await publish('motion',0);
    await expectText(page,'motion','Clear');
    await publish('motion',1);
    await expectText(page,'motion','Detected');
    assert.deepEqual((await readHistory()).records.map(record=>record.id),motionBefore);
    assert(!((await page.locator('#events').textContent()).includes('Motion')));
    await page.reload();
    await expectText(page,'connection','Live');
    await page.getByRole('button',{name:'History',exact:true}).click();
    await page.locator('#history-events li').first().waitFor();
    assert((await page.locator('#history-events').textContent()).includes('High gas alert'));
    const deniedClear=await fetch(`${http}/hospital/history`,{method:'DELETE'});
    assert.equal(deniedClear.status,403,'history clear requires explicit dashboard action');
    for (let i=0;i<52;i++) await publish('room_light',i%2);
    await page.getByRole('button',{name:'Live',exact:true}).click();
    await page.getByRole('button',{name:'History',exact:true}).click();
    await page.getByRole('button',{name:'Load older events'}).click();
    await page.waitForFunction(()=>document.querySelectorAll('#history-events li').length>50);
    page.once('dialog',dialog=>dialog.dismiss());
    await page.getByRole('button',{name:'Clear History'}).click();
    assert((await readHistory()).records.length > 0, 'cancelling leaves saved events intact');
    page.once('dialog',dialog=>dialog.accept());
    await page.getByRole('button',{name:'Clear History'}).click();
    await expectText(page,'history-note','No saved events yet.');
    assert.deepEqual((await readHistory()).records,[]);
    await expectText(page,'connection','Live');
    await publish('room_light',0);
    await page.locator('#history-events li').first().waitFor();
    assert.equal((await readHistory()).records[0].label,'Room light off');

    // Exercise the control endpoint against the real MQTT ACL with a simulated ESP32.
    const received=[];
    publisher.on('message',(topic,payload,packet)=>{
      if (topic===commandTopic) received.push({value:payload.toString(),retain:packet.retain});
    });
    await publisher.subscribeAsync(commandTopic,{qos:0});
    for (const [key,value] of Object.entries({
      availability:1,room_light:0,corridor_light:0,corridor_override:0,fan:1,fan_override:0,gas_level:2
    })) await publish(key,value,key==='availability');
    const controlHeaders={'Content-Type':'application/json','X-Hospital-Control':'set',Origin:http};
    const invalid={id:'12345678901234567890abcd',device:'fan',action:'off'};
    const post=(headers,body)=>fetch(`${http}/hospital/control`,{method:'POST',headers,body:JSON.stringify(body)});
    assert.equal((await post({...controlHeaders,Origin:'http://example.test'},invalid)).status,403);
    assert.equal((await post(controlHeaders,invalid)).status,400,'fan cannot be forced off');
    assert.equal(received.length,0);
    async function command(device,action,suffix,update,rejected=false) {
      const button=page.locator(`[data-device="${device}"][data-action="${action}"]`);
      const count=received.length;
      await button.click();
      await expectText(page,`${device}-feedback`,'Waiting for ESP32…');
      const deadline=Date.now()+1500;
      while (received.length===count && Date.now()<deadline) await sleep(20);
      const message=received.at(count);
      assert.match(message?.value||'',new RegExp(`^[a-f0-9]{24}${suffix}$`));
      assert.equal(message.retain,false);
      await publish('control/result','ffffffffffffffffffffffff');
      assert.equal(await page.locator(`#${device}-feedback`).textContent(),'Waiting for ESP32…','unrelated result must not confirm');
      for (const [key,value] of Object.entries(update)) await publish(key,value);
      await publish('control/result',message.value.slice(0,24)+(rejected?'!':''));
      await expectText(page,`${device}-feedback`,rejected?'The nurse call was cleared or changed.':'Confirmed by ESP32.');
      if (device!=='nurse_call') {
        await page.waitForFunction(([device,action])=>document.querySelector(`[data-device="${device}"][data-action="${action}"]`).getAttribute('aria-pressed')==='true',[device,action]);
      }
    }
    await command('room_light','on','L1',{room_light:1});
    await expectText(page,'room_light','On');
    await command('room_light','off','L0',{room_light:0});
    await expectText(page,'room_light','Off');
    await command('corridor','on','C1',{corridor_light:1,corridor_override:1});
    await expectText(page,'corridor-mode','Corridor light · On · Timed');
    await command('corridor','auto','CA',{corridor_light:0,corridor_override:0});
    await expectText(page,'corridor-mode','Corridor light · Off · Auto');
    await command('fan','on','F1',{fan_override:1});
    await command('fan','auto','FA',{fan_override:0});
    await expectText(page,'fan','On');
    await expectText(page,'fan-mode','Auto · Gas ventilation');
    await publish('corridor_override',0);
    await publish('nurse_call',1);
    await publish('nurse_call_id',0xabc);
    await expectText(page,'nurse_call','Active');
    await page.waitForFunction(()=>!document.querySelector('[data-device="nurse_call"]').disabled);
    const nurseRequest={id:invalid.id,device:'nurse_call',action:'clear',callId:0xaaa};
    assert.equal((await post(controlHeaders,nurseRequest)).status,409,'stale call ID is rejected before sending');
    assert.equal((await post(controlHeaders,{...nurseRequest,action:'on'})).status,400);
    await command('nurse_call','clear','N0000abc',{nurse_call_id:0xdef},true);
    await expectText(page,'nurse_call','Active');
    await command('nurse_call','clear','N0000def',{nurse_call:0,nurse_call_id:0});
    await expectText(page,'nurse_call','Standby');
    assert.equal(await page.getByRole('button',{name:'Clear call'}).isEnabled(),false);
    assert.equal((await readHistory()).records[0].label,'Nurse call cleared');
    await publish('availability',0,true);
    await page.waitForFunction(()=>document.querySelector('[data-device="room_light"]').disabled);
    assert.equal((await post(controlHeaders,{...invalid,action:'auto'})).status,503);

    // Simulate the Last Will by using an ungracefully closed MQTT client.
    const device = mqtt.connect(broker,{...options,username:'room01',password:testUser,
      will:{topic:'anas_room1/availability',payload:Buffer.from('0'),qos:0,retain:true}});
    await new Promise((resolve,reject)=>{device.once('connect',resolve);device.once('error',reject);});
    device.stream.destroy();
    await expectText(page,'connection','Offline');
    await expectText(page,'summary','Device data unavailable');
    await expectText(page,'nurse_call','--');
    await expectTone(page,'nurse_call-card','unavailable');
    await expectTone(page,'safety-card','unavailable');
    await publish('availability',1,true);await publish('temp',23.7);
    await expectText(page,'connection','Live');
    await expectText(page,'temp','23.7');
    await page.waitForFunction(()=>document.getElementById('connection').textContent==='Stale',null,{timeout:8000});
    await expectText(page,'temp','--');
    const exhibition = await require('./exhibition-integration.cjs')({browser,page,publish,http,expectText,sleep});
    assert.deepEqual(errors,[]);
    console.log(JSON.stringify({http:response.status,mqttToWebSocketMs:stat(wsDelays),mqttToDomMs:stat(browserDelays),exhibition,
      verified:['Mosquitto ACL and authentication','numeric validation','all live project topics','browser snapshots','mobile viewport','segmented gas dials, needle travel, hidden ADC and bed priority','full-card active and idle colors','climate state and measurement trends','local history, paging, motion exclusion, clear confirmation and resumed history','LWT and recovery','stale readings','independent pulse and SpO2 measurements, invalid data, contact removal and clean snapshots','MAX30102 diagnostics and blocking stale readings','room controls, command confirmation, unavailable controls and fan safety','nurse call clearing, stale call rejection and recorded state change']},null,2));
  } finally {
    ws.terminate();publisher.end(true);reader.end(true);await browser.close();
  }
}

main().then(()=>process.exit(0),error=>{console.error(error);process.exit(1);});
