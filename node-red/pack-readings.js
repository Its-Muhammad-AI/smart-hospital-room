const data = flow.get('roomReadings') || {};
const now = Date.now();
const link = flow.get('roomLink') || {brokerConnected:null, availability:null};
function broadcast(fields) {
    return {payload: JSON.stringify({now,...fields})};
}
if (msg.status) {
    link.brokerConnected = msg.status.fill === 'green' && msg.status.shape === 'dot';
    if (!link.brokerConnected) {
        link.availability = null;
        flow.set('roomReadings', {});
    }
    flow.set('roomLink', link);
    return [broadcast({type:'link',...link}),null,{monitor:true}];
}
if (typeof msg.topic !== 'string' || !msg.topic.startsWith('anas_room1/')) return null;
const key = msg.topic.slice('anas_room1/'.length);
const raw = typeof msg.payload === 'number' ? String(msg.payload) :
    (typeof msg.payload === 'string' ? msg.payload.trim() : '');
if (!/^-?\d+(?:\.\d+)?$/.test(raw)) return null;
const value = Number(raw);
const limits = {temp:[-40,80],humidity:[0,100],smoke:[0,4095],air:[0,4095],gas_level:[0,3],fan:[0,1],bed_weight:[0,1],bed_exit:[0,1],motion:[0,1],nurse_call:[0,1],room_light:[0,1],heart:[1,300],heart_status:[0,3],spo2:[1,100],spo2_status:[0,3],availability:[0,1],corridor_light:[0,1],corridor_override:[0,1],fan_override:[0,1],optical_link:[0,4],nurse_call_id:[0,0xffffff]};
Object.assign(limits, {
    surface_temp:[-55,125],surface_status:[0,2],surface_warning:[0,1],
    noise_relative:[0,100],noise_status:[0,2],noise_class:[0,2],noise_sustained:[0,1],
});
if (!Object.hasOwn(limits,key)) return null;
const [min,max] = limits[key];
if (!Number.isFinite(value) || value<min || value>max ||
    (!['temp','humidity','surface_temp'].includes(key) && !Number.isInteger(value))) return null;
if (key==='surface_temp' && value===85) return null;
if (key==='availability') {
    link.availability = value;
    if (value===0) flow.set('roomReadings', {});
    flow.set('roomLink',link);
    return [broadcast({type:'link',...link}),null,{monitor:true}];
}
if (msg.retain || link.availability===0) return null;
if (key==='optical_link' && value!==4) {
    delete data.heart;
    delete data.spo2;
}
if ((key==='heart_status' || key==='spo2_status') && value!==3) delete data[key.slice(0,-7)];
if (key==='heart' || key==='spo2') {
    const status = data[key+'_status'];
    if ((status && status.v!==3) || (data.optical_link && data.optical_link.v!==4)) return null;
}
const extensionValues = {
    surface_status:['surface_temp','surface_warning'],
    noise_status:['noise_relative','noise_class','noise_sustained'],
};
for (const [status, keys] of Object.entries(extensionValues)) {
    if (key===status && value!==1) for (const name of keys) delete data[name];
    if (keys.includes(key) && (data[status]?.v!==1 || now-data[status].t>=6000)) return null;
}
const entry = data[key] || {h:[]};
if (['temp','humidity','smoke','air'].includes(key)) {
    entry.h.push([now,value]);
    while (entry.h.length && (entry.h[0][0]<now-120000 || entry.h.length>300)) entry.h.shift();
}
entry.v = value;
entry.t = now;
data[key] = entry;
flow.set('roomReadings',data);
const labels = {
    nurse_call:['Nurse call cleared','Nurse call activated'],
    bed_weight:['Bed became empty','Bed became occupied'],
    bed_exit:['Bed exit alert cleared','Bed exit alert activated'],
    room_light:['Room light off','Room light on'],
    fan:['Ventilation relay off','Ventilation relay on'],
    gas_level:['Gas level normal','Gas ventilation active','Gas warning','High gas alert']
};
let logged = null;
if (Object.hasOwn(labels,key)) {
    const previous = flow.get('roomEventStates') || {};
    if (Object.hasOwn(previous,key) && previous[key] !== value) {
        const tone = key === 'gas_level' ? (value === 3 ? 'danger' : value === 2 ? 'alert' : '') :
            ((key === 'nurse_call' || key === 'bed_exit') && value === 1 ? 'alert' : '');
        logged = {roomEvent:{timestamp:now,label:labels[key][value],tone}};
        if (key === 'bed_weight') flow.set('roomBedChanged',now);
    }
    if (previous[key] !== value) {
        previous[key] = value;
        flow.set('roomEventStates',previous);
    }
}
return [broadcast({type:'update',k:key,v:value,t:now}),logged,{monitorKey:key}];
