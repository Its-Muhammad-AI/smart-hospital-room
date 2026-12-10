const db = context.get('monitorDb');
const now = Date.now();
const ttl = 6000;
const link = flow.get('roomLink') || {};
const readings = flow.get('roomReadings') || {};
const online = link.brokerConnected === true && link.availability === 1;
const active = context.get('activeAlerts') || {};
const chartMetrics = ['heart','spo2','surface_temp','noise_relative'];
const rank = {emergency:4, high:3, warning:2, info:1};

function reply(status, payload) {
    return [Object.assign(msg, {statusCode:status, headers:{'Cache-Control':'no-store'}, payload}), null];
}
function reading(key) {
    const sample = readings[key];
    return online && sample && now - sample.t < ttl ? sample.v : null;
}
function truth(value, condition) {
    return value === null ? null : condition(value);
}
function validMetric(metric) {
    const number = reading(metric);
    if (metric === 'surface_temp' && reading('surface_status') !== 1) return null;
    if (metric === 'noise_relative' && reading('noise_status') !== 1) return null;
    if (metric === 'heart' || metric === 'spo2') {
        if (reading('optical_link') !== 4 || reading(metric + '_status') !== 3) return null;
    }
    return number;
}
if (online && msg.monitorKey) context.set('lastDeviceAt', now);
const lastDeviceAt = context.get('lastDeviceAt') || null;
const gas = reading('gas_level');
const bed = reading('bed_weight');
const optical = reading('optical_link');
const surface = reading('surface_status');
const opticalFault = (optical !== null && optical >= 1 && optical <= 3) ||
    (online && optical === null && readings.optical_link && now - readings.optical_link.t >= 10000);
const surfaceFault = surface === 2 ||
    (online && surface === null && readings.surface_status && now - readings.surface_status.t >= 10000);
const conditions = {
    gas: [truth(gas, n => n >= 2), gas === 3 ? 'emergency' : 'warning'],
    nurse: [truth(reading('nurse_call'), n => n === 1), 'high'],
    bed_exit: [truth(reading('bed_exit'), n => n === 1), 'high'],
    surface: [surface === 1 ? truth(reading('surface_warning'), n => n === 1) : null, 'warning'],
    patient_sensor: [bed === 0 ? false : bed !== 1 ? null :
        opticalFault || surfaceFault ? true : optical === 4 && surface === 1 ? false : null, 'warning'],
    noise: [reading('noise_status') === 1 ? truth(reading('noise_sustained'), n => n === 1) : null, 'info'],
    connectivity: [link.brokerConnected === false || link.availability === 0 ||
        (online && lastDeviceAt && now - lastDeviceAt >= 10000) ? true :
        online && lastDeviceAt ? false : null, 'info'],
};

function summary() {
    const alerts = Object.values(active).map(row => ({
        ...row, verified:conditions[row.code]?.[0] === true
    })).sort((a,b) => rank[b.severity] - rank[a.severity] || a.started_at - b.started_at);
    return {active:alerts, database:!!db && !context.get('storageFault'), lastDeviceAt};
}
function snapshotIfChanged() {
    const payload = summary();
    const signature = JSON.stringify([payload.active, payload.database]);
    if (signature === context.get('previousMonitoring')) return null;
    context.set('previousMonitoring', signature);
    return {payload:JSON.stringify({type:'monitoring', ...payload})};
}

if (msg.req?.method === 'GET') {
    try {
        if (msg.req.path.endsWith('/samples')) {
            const metric = msg.req.query?.metric;
            if (!chartMetrics.includes(metric)) return reply(400, {error:'Unknown chart metric.'});
            const since = now - 24 * 60 * 60 * 1000;
            const points = db?.prepare('SELECT minute, value FROM room_metrics WHERE metric=? AND minute>=? ORDER BY minute').all(metric,since);
            return points ? reply(200,{points}) : reply(503,{error:'Chart storage is unavailable.'});
        }
        const history = db?.prepare('SELECT * FROM room_alerts WHERE resolved_at IS NOT NULL ORDER BY resolved_at DESC LIMIT 30').all() || [];
        return reply(200,{...summary(), history});
    } catch (error) {
        context.set('storageFault', true);
        node.warn(error.message);
        return reply(503,{error:'Monitoring storage could not be read.'});
    }
}

if (msg.req?.method === 'POST') {
    const site = msg.req.headers['sec-fetch-site'];
    const origin = msg.req.headers.origin;
    if (msg.req.headers['x-hospital-alert'] !== 'ack' || (site && site !== 'same-origin') ||
        (origin && origin !== 'http://' + msg.req.headers.host)) {
        return reply(403,{error:'Acknowledge from the local dashboard.'});
    }
    const id = msg.payload?.id;
    const row = Object.values(active).find(item => item.id === id);
    if (!Number.isSafeInteger(id) || !row) return reply(409,{error:'The alert is no longer active.'});
    if (!row.acknowledged_at) {
        try {
            if (db && row.id > 0) {
                db.prepare('UPDATE room_alerts SET acknowledged_at=? WHERE id=? AND resolved_at IS NULL').run(now,id);
            }
        } catch (error) {
            context.set('storageFault',true);
            node.warn(error.message);
            return reply(503,{error:'Acknowledgment could not be saved.'});
        }
        row.acknowledged_at = now;
        context.set('activeAlerts',active);
    }
    return [reply(200,{id,acknowledged_at:row.acknowledged_at})[0],snapshotIfChanged()];
}

for (const [code,[condition,severity]] of Object.entries(conditions)) {
    const row = active[code];
    try {
        if (condition === true && !row) {
            const temporaryId = (context.get('temporaryAlertId') || 0) - 1;
            let id = temporaryId;
            if (db) {
                id = Number(db.prepare('INSERT INTO room_alerts(code,severity,started_at) VALUES(?,?,?)')
                    .run(code,severity,now).lastInsertRowid);
            }
            if (id < 0) context.set('temporaryAlertId',id);
            active[code] = {id,code,severity,started_at:now,acknowledged_at:null,resolved_at:null};
        } else if (condition === true && row.severity !== severity) {
            const acknowledged = rank[severity] > rank[row.severity] ? null : row.acknowledged_at;
            if (db && row.id > 0) {
                db.prepare('UPDATE room_alerts SET severity=?, acknowledged_at=? WHERE id=?')
                    .run(severity,acknowledged,row.id);
            }
            row.severity = severity;
            row.acknowledged_at = acknowledged;
        } else if (condition === false && row) {
            if (db && row.id > 0) db.prepare('UPDATE room_alerts SET resolved_at=? WHERE id=?').run(now,row.id);
            delete active[code];
        }
    } catch (error) {
        if (!context.get('storageFault')) node.warn(error.message);
        context.set('storageFault',true);
        // Keep safety notifications available even if an individual write fails.
        if (condition === true && !row) {
            const id = (context.get('temporaryAlertId') || 0) - 1;
            context.set('temporaryAlertId',id);
            active[code] = {id,code,severity,started_at:now,acknowledged_at:null,resolved_at:null};
        } else if (condition === true) {
            if (rank[severity] > rank[row.severity]) row.acknowledged_at = null;
            row.severity = severity;
        } else if (condition === false) {
            delete active[code];
        }
    }
}
context.set('activeAlerts',active);

if (db && chartMetrics.includes(msg.monitorKey)) {
    const metric = msg.monitorKey;
    const number = validMetric(metric);
    const minute = Math.floor(now / 60000) * 60000;
    const stored = context.get('storedMinutes') || {};
    if (number !== null && stored[metric] !== minute) {
        try {
            db.prepare('INSERT OR IGNORE INTO room_metrics(metric,minute,value) VALUES(?,?,?)').run(metric,minute,number);
            stored[metric] = minute;
            context.set('storedMinutes',stored);
        } catch (error) {
            if (!context.get('storageFault')) node.warn(error.message);
            context.set('storageFault',true);
        }
    }
}
return [null,snapshotIfChanged()];
