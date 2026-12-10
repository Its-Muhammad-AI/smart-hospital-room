const fs = require('node:fs');
const path = require('node:path');
const read = name => fs.readFileSync(path.join(__dirname, name), 'utf8').replace(/^\uFEFF/, '');
const filename = path.join(__dirname, 'hospital-local.flow.json');
const nodes = JSON.parse(read('hospital-local.flow.json'));
const byId = id => {
    const node = nodes.find(n => n.id === id);
    if (!node) throw new Error('Missing flow node ' + id);
    return node;
};
const upsert = node => {
    const index = nodes.findIndex(n => n.id === node.id);
    if (index < 0) nodes.push(node);
    else nodes[index] = node;
};
const html = read('../dashboard/hospital.html');
const ui = read('../dashboard/monitoring.js');
if (!html.includes('__HOSPITAL_MONITORING_SCRIPT__')) throw new Error('Missing dashboard script marker');
const pack = byId('n3pack');
pack.func = read('pack-readings.js').trim();
pack.outputs = 3;
pack.wires[2] = ['hospital_monitor'];
byId('n3tpl').template = html.replace('__HOSPITAL_TRANSPORT__', 'Local MQTT')
    .replace('__HOSPITAL_MONITORING_SCRIPT__', () => ui);

const topics = {
    surface_status:'DS18B20 status',
    surface_temp:'Surface temperature',
    surface_warning:'Experimental surface warning',
    noise_status:'Sound sensor status',
    noise_relative:'Relative noise level',
    noise_class:'Relative noise class',
    noise_sustained:'Sustained noise warning',
};
for (const [index,[key,name]] of Object.entries(topics).entries()) {
    upsert({...byId('i_temp'), id:'x_' + key, name, topic:'anas_room1/' + key, x:180, y:1260 + index*40});
}

const monitor = 'hospital_monitor';
const response = 'hospital_monitor_response';
for (const [index,[id,method,url]] of [
    ['hospital_monitor_get','get','/hospital/monitor'],
    ['hospital_monitor_samples','get','/hospital/monitor/samples'],
    ['hospital_monitor_ack','post','/hospital/monitor/ack'],
].entries()) {
    upsert({id,type:'http in',z:'n3flow',name:method.toUpperCase()+' '+url,url,method,upload:false,
        x:180,y:1580+index*40,wires:[[monitor]]});
}
upsert({id:'hospital_monitor_tick',type:'inject',z:'n3flow',name:'Check alert freshness',
    props:[{p:'monitor',v:'true',vt:'bool'}],repeat:'2',crontab:'',once:true,onceDelay:0.5,
    x:185,y:1700,wires:[[monitor]]});
upsert({id:monitor,type:'function',z:'n3flow',name:'Alerts and sampled trends',outputs:2,timeout:0,
    initialize:read('monitor-init.js').trim(),func:read('monitor-runtime.js').trim(),
    finalize:"const db=context.get('monitorDb'); if(db) db.close(); context.set('monitorDb',undefined);",
    libs:byId('hospital_event_history').libs, x:525,y:1580,wires:[[response],['n3wsout']]});
upsert({id:response,type:'http response',z:'n3flow',name:'Monitoring response',
    statusCode:'',headers:{},x:790,y:1580,wires:[]});
fs.writeFileSync(filename,JSON.stringify(nodes,null,2)+'\n');
