const alertNames = {
  gas:'Gas and smoke', nurse:'Nurse call', bed_exit:'Unexpected bed exit',
  surface:'Experimental surface warning', patient_sensor:'Patient sensor needs attention',
  noise:'Sustained excessive noise', connectivity:'Device or broker disconnected'
};
const monitorMetrics = {
  heart:['Heart rate','bpm'], spo2:['SpO₂','%'], surface_temp:['Surface temperature','°C'],
  noise_relative:['Relative noise level','%']
};
const monitorStates = ['Starting / baseline','Available','Sensor unavailable'];
const clinicalAudio = {emergency:12000, high:24000, warning:60000};
let monitoredAlerts = [], resolvedAlerts = [], databaseOnline = null, monitorConnected = false;
let monitorVersion = 0, monitorFetch = null, audioContext = null, alarmEnabled = false;
let audioNodes = [], lastAlarmKey = '', lastAlarmSound = 0, nextAck = null, chartRequest = 0;

function statusLabel(key) {
  const sensor = current(key);
  if (sensor !== null) return monitorStates[sensor] || 'Unavailable';
  return values[key] ? 'Stale' : 'Waiting';
}

function renderMonitorHealth() {
  const surfaceStatus = current('surface_status'), noiseStatus = current('noise_status');
  const surface = surfaceStatus === 1 ? current('surface_temp') : null;
  const noise = noiseStatus === 1 ? current('noise_relative') : null;
  const cls = current('noise_class');
  set('surface-temp', surface === null ? '--' : surface.toFixed(1));
  set('surface-state', surface === null ? statusLabel('surface_status') :
    current('surface_warning') === 1 ? 'Experimental warning' : 'Surface probe estimate');
  tone('surface-card', surface === null ? 'unavailable' :
    current('surface_warning') === 1 ? 'alert' : 'active');
  set('noise-level', noise === null ? '--' : noise + '%');
  set('noise-state', noise === null ? statusLabel('noise_status') :
    current('noise_sustained') === 1 ? 'Sustained loud sound' : ['Quiet','Moderate','Loud'][cls] || 'Relative ADC');
  tone('noise-card', noise === null ? 'unavailable' : current('noise_sustained') === 1 ? 'alert' : 'active');
  set('health-esp', availability === 1 ? isOnline() ? 'Online' : 'No fresh data' : availability === 0 ? 'Offline' : 'Waiting');
  set('health-mqtt', brokerConnected === null ? 'Unknown' : brokerConnected ? 'Connected' : 'Offline');
  set('health-last', latest ? formatTime.format(latest.timestamp) : '—');
  set('health-db', !monitorConnected ? 'Unknown' : databaseOnline ? 'Available' : 'Unavailable');
  set('health-optical', ['Starting','No response','Wrong chip ID','No samples','Streaming'][current('optical_link')] || 'Unavailable');
  set('health-surface',statusLabel('surface_status'));
  set('health-noise',statusLabel('noise_status'));
  set('health-room',`${current('bed_weight') === null ? 'Bed unavailable' : 'Bed ready'} · ${current('temp') === null ? 'Climate unavailable' : 'Climate ready'}`);
}

function renderAlertRows(container, rows, active) {
  const list = $(container), fragment = document.createDocumentFragment();
  if (!rows.length) {
    const blank = document.createElement('li');
    blank.className = 'sub';
    blank.textContent = active ? monitorConnected ? 'No active alerts' : 'Waiting for alerts' : 'No resolved alerts recorded';
    fragment.append(blank);
  }
  for (const row of rows) {
    const item = document.createElement('li');
    item.className = 'alert-row';
    item.dataset.severity = row.severity;
    item.dataset.alert = row.code;
    item.dataset.alertId = row.id;
    const description = document.createElement('div');
    const title = document.createElement('strong');
    const lines = document.createElement('p');
    title.textContent = (alertNames[row.code] || row.code) + ' · ' + row.severity.toUpperCase();
    const details = ['Started ' + formatHistoryTime.format(row.started_at)];
    if (row.acknowledged_at) details.push('Acknowledged ' + formatTime.format(row.acknowledged_at));
    if (active && (!row.verified || !monitorConnected)) details.push('Condition not currently verified');
    if (row.resolved_at) details.push('Resolved ' + formatHistoryTime.format(row.resolved_at));
    lines.textContent = details.join(' · ');
    description.append(title,lines);
    item.append(description);
    if (active && !row.acknowledged_at) {
      const button = document.createElement('button');
      button.type = 'button';
      button.className = 'control-option';
      button.textContent = 'Acknowledge';
      button.disabled = !monitorConnected || nextAck !== null;
      button.addEventListener('click', () => acknowledgeAlert(row.id));
      item.append(button);
    }
    fragment.append(item);
  }
  list.replaceChildren(fragment);
}

function renderAlertService() {
  const count = monitoredAlerts.length;
  set('alert-count', monitorConnected ? count ? `${count} active` : 'No active alerts' : 'Alert service offline');
  set('alarm-link-state', monitorConnected ?
    databaseOnline ? 'Acknowledgment keeps the alert active until the condition clears.' :
      'Alert storage unavailable. Live notices remain available.' : 'Alert status may be out of date');
  renderAlertRows('active-alerts',monitoredAlerts,true);
  renderAlertRows('resolved-alerts',resolvedAlerts,false);
  scheduleRender();
  tickAlarm();
}

function receiveMonitoring(message) {
  if (!Array.isArray(message.active)) return;
  const activeIds = new Set(message.active.map(row => row.id));
  const resolved = monitoredAlerts.some(row => !activeIds.has(row.id));
  ++monitorVersion;
  monitorConnected = true;
  monitoredAlerts = message.active;
  databaseOnline = message.database === true;
  if (Array.isArray(message.history)) resolvedAlerts = message.history;
  renderAlertService();
  if (resolved && !Array.isArray(message.history)) loadMonitoring();
}

async function loadMonitoring() {
  if (monitorFetch) monitorFetch.abort();
  const request = new AbortController();
  monitorFetch = request;
  const version = monitorVersion;
  try {
    const response = await fetch('/hospital/monitor',{cache:'no-store',signal:request.signal});
    if (!response.ok) throw new Error('Unavailable');
    const message = await response.json();
    if (!socketOpen || request.signal.aborted) return;
    if (version === monitorVersion) receiveMonitoring(message);
    else if (Array.isArray(message.history)) {
      resolvedAlerts = message.history;
      renderAlertRows('resolved-alerts',resolvedAlerts,false);
    }
  } catch (error) {
    if (!request.signal.aborted && version === monitorVersion) {
      monitorConnected = false;
      databaseOnline = null;
      renderAlertService();
    }
  } finally {
    if (monitorFetch === request) monitorFetch = null;
  }
}

function suspendMonitoring() {
  monitorFetch?.abort();
  monitorConnected = false;
  databaseOnline = null;
  stopAlarm();
  renderAlertService();
}

async function acknowledgeAlert(id) {
  nextAck = id;
  renderAlertRows('active-alerts',monitoredAlerts,true);
  try {
    const response = await fetch('/hospital/monitor/ack',{method:'POST',
      headers:{'Content-Type':'application/json','X-Hospital-Alert':'ack'},body:JSON.stringify({id})});
    if (!response.ok) throw new Error('Could not acknowledge this alert.');
    const result = await response.json();
    monitoredAlerts = monitoredAlerts.map(row => row.id === id ? {...row,acknowledged_at:result.acknowledged_at} : row);
    if (!monitoredAlerts.some(row => row.verified && !row.acknowledged_at)) stopAlarm();
  } catch {
    $('alarm-link-state').textContent = 'Acknowledgment could not be confirmed.';
    loadMonitoring();
  } finally {
    nextAck = null;
    renderAlertRows('active-alerts',monitoredAlerts,true);
  }
}

function stopAlarm() {
  for (const oscillator of audioNodes) {
    try { oscillator.stop(); } catch {}
  }
  audioNodes = [];
}

function playAlarm(severity) {
  if (!alarmEnabled || audioContext?.state !== 'running') return false;
  const soft = $('alarm-sound').value === 'soft';
  const patterns = soft ? {
    emergency: {tones:[[624,624],[780,780],[624,624],[780,780]], duration:0.18, gap:0.06, level:0.075},
    high: {tones:[[452,452],[577,577],[452,452]], duration:0.18, gap:0.06, level:0.075},
    warning: {tones:[[355,355],[429,429]], duration:0.18, gap:0.06, level:0.075},
  } : {
    emergency: {tones:[[650,1150],[1150,650],[650,1150],[1150,650]], duration:0.46, gap:0.08, level:0.40},
    high: {tones:[[640,1050],[1050,640],[640,1050]], duration:0.45, gap:0.09, level:0.34},
    warning: {tones:[[540,730],[540,730]], duration:0.27, gap:0.10, level:0.24},
  };
  const pattern = patterns[severity];
  if (!pattern) return false;
  stopAlarm();
  const {tones, duration, gap, level} = pattern;
  const start = audioContext.currentTime + 0.015;
  const pulseCount = tones.length * (soft ? 1 : 2);
  for (let i = 0; i < pulseCount; i++) {
    const [from,to] = tones[i % tones.length];
    const oscillator = audioContext.createOscillator(), gain = audioContext.createGain();
    const at = start + i * (duration + gap);
    oscillator.type = soft ? 'sine' : 'triangle';
    oscillator.frequency.setValueAtTime(from,at);
    oscillator.frequency.exponentialRampToValueAtTime(to,at + duration);
    gain.gain.setValueAtTime(0.001,at);
    gain.gain.linearRampToValueAtTime(level,at + 0.02);
    if (!soft) gain.gain.setValueAtTime(level,at + duration - 0.10);
    gain.gain.exponentialRampToValueAtTime(0.001,at + duration - 0.01);
    oscillator.connect(gain);
    gain.connect(audioContext.destination);
    oscillator.start(at);
    oscillator.stop(at + duration);
    audioNodes.push(oscillator);
    oscillator.onended = () => {
      oscillator.disconnect();
      gain.disconnect();
      audioNodes = audioNodes.filter(node => node !== oscillator);
    };
  }
  return true;
}

function tickAlarm() {
  const first = monitorConnected && isOnline() && monitoredAlerts.find(row =>
    row.verified && !row.acknowledged_at && clinicalAudio[row.severity]);
  if (!first) {
    if (lastAlarmKey) stopAlarm();
    lastAlarmKey = '';
    return;
  }
  const key = first.id + '/' + first.severity;
  if (key === lastAlarmKey && performance.now() - lastAlarmSound < clinicalAudio[first.severity]) return;
  if (playAlarm(first.severity)) {
    lastAlarmKey = key;
    lastAlarmSound = performance.now();
  }
}

async function toggleAlarm() {
  const toggle = $('enable-alarm');
  if (alarmEnabled) {
    alarmEnabled = false;
    lastAlarmKey = '';
    stopAlarm();
  } else {
    try {
      const Audio = window.AudioContext || window.webkitAudioContext;
      if (!Audio) throw new Error('Web Audio unavailable');
      audioContext ||= new Audio();
      await audioContext.resume();
      alarmEnabled = audioContext.state === 'running';
    } catch {
      alarmEnabled = false;
    }
  }
  toggle.textContent = alarmEnabled ? 'Disable Alarm Sound' : 'Enable Alarm Sound';
  toggle.setAttribute('aria-pressed',String(alarmEnabled));
  $('test-alarm').disabled = !alarmEnabled;
  set('alarm-audio-state',alarmEnabled ? 'Sound enabled for this tab · supplemental to bedside warnings' :
    'Sound disabled · use Enable Alarm Sound to activate');
  tickAlarm();
}

function svgElement(tag, attributes, content) {
  const shape = document.createElementNS('http://www.w3.org/2000/svg',tag);
  for (const [key,value] of Object.entries(attributes)) shape.setAttribute(key,value);
  if (content) shape.textContent = content;
  return shape;
}

function renderTrend(points, unit) {
  const svg = $('monitor-trend');
  svg.replaceChildren();
  if (!points.length) return;
  const end = Date.now(), start = end - 86400000;
  const low = Math.min(...points.map(p => p.value)), high = Math.max(...points.map(p => p.value));
  const span = Math.max(high-low,0.1), padding = span * 0.1;
  const x = minute => 58 + (minute-start) * 560 / (end-start);
  const y = sample => 185 - (sample-low+padding) * 150 / (span+2*padding);
  svg.append(svgElement('path',{class:'trend-rule',d:'M58 30V185H618'}));
  for (const [label,at] of [[Math.round(low*10)/10 + ' ' + unit,185],
                           [Math.round(high*10)/10 + ' ' + unit,32]]) {
    svg.append(svgElement('text',{x:2,y:at},label));
  }
  svg.append(svgElement('text',{x:58,y:214},'−24 h'),svgElement('text',{x:584,y:214},'Now'));
  let previous = null;
  const path = points.map(point => {
    const join = previous !== null && point.minute - previous <= 120000;
    previous = point.minute;
    return (join ? 'L' : 'M') + x(point.minute).toFixed(1) + ' ' + y(point.value).toFixed(1);
  }).join(' ');
  svg.append(svgElement('path',{class:'trend-line',d:path}));
  for (const [i,point] of points.entries()) {
    if ((i === 0 || point.minute-points[i-1].minute>120000) &&
        (i === points.length-1 || points[i+1].minute-point.minute>120000)) {
      svg.append(svgElement('circle',{cx:x(point.minute),cy:y(point.value),r:3}));
    }
  }
}

async function openMonitorChart(metric) {
  const [name,unit] = monitorMetrics[metric], request = ++chartRequest;
  set('monitor-chart-title',name + ' · last 24 hours');
  set('monitor-chart-status','Loading valid stored samples…');
  $('monitor-trend').replaceChildren();
  $('monitor-chart-dialog').showModal();
  try {
    const response = await fetch('/hospital/monitor/samples?metric=' + encodeURIComponent(metric),{cache:'no-store'});
    if (!response.ok) throw new Error('History unavailable');
    const {points} = await response.json();
    if (request !== chartRequest) return;
    renderTrend(points,unit);
    set('monitor-chart-status',points.length ? 'At most one valid sample per minute. Gaps indicate missing data.' : 'No valid samples recorded yet.');
  } catch {
    if (request === chartRequest) set('monitor-chart-status','Historical readings are unavailable.');
  }
}

$('enable-alarm').addEventListener('click',toggleAlarm);
$('test-alarm').addEventListener('click',() => {
  if (playAlarm('emergency')) set('alarm-audio-state','Test tone played in this tab');
});
$('alarm-sound').addEventListener('change',() => {
  try { localStorage.setItem('hospitalAlarmSound',$('alarm-sound').value); } catch {}
});
try {
  if (localStorage.getItem('hospitalAlarmSound') === 'soft') $('alarm-sound').value = 'soft';
} catch {}
document.querySelector('.alert-history').addEventListener('toggle',event => {
  if (event.target.open && socketOpen) loadMonitoring();
});
for (const button of document.querySelectorAll('[data-monitor-chart]')) {
  button.addEventListener('click',() => openMonitorChart(button.dataset.monitorChart));
}
setInterval(tickAlarm,1000);
