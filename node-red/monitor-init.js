const runtime = env.get('SMART_HOSPITAL_RUNTIME') ||
    path.join(env.get('LOCALAPPDATA') || os.homedir(), 'SmartHospitalRoom');
const filename = env.get('SMART_HOSPITAL_HISTORY_FILE') || path.join(runtime, 'room-history.sqlite');
try {
    fs.mkdirSync(path.dirname(filename), {recursive:true});
    const db = new sqlite.DatabaseSync(filename);
    try {
        db.exec(`
            PRAGMA busy_timeout = 1000;
            CREATE TABLE IF NOT EXISTS room_alerts (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                code TEXT NOT NULL,
                severity TEXT NOT NULL,
                started_at INTEGER NOT NULL,
                acknowledged_at INTEGER,
                resolved_at INTEGER
            );
            CREATE UNIQUE INDEX IF NOT EXISTS room_alerts_one_active
                ON room_alerts(code) WHERE resolved_at IS NULL;
            CREATE TABLE IF NOT EXISTS room_metrics (
                metric TEXT NOT NULL,
                minute INTEGER NOT NULL,
                value REAL NOT NULL,
                PRIMARY KEY (metric, minute)
            );
        `);
        const active = db.prepare('SELECT * FROM room_alerts WHERE resolved_at IS NULL').all();
        context.set('activeAlerts', Object.fromEntries(active.map(row => [row.code, row])));
        context.set('monitorDb', db);
        node.status({fill:'green',shape:'dot',text:'alert / chart storage ready'});
    } catch (error) {
        db.close();
        throw error;
    }
} catch (error) {
    node.warn('Monitoring storage unavailable: ' + error.message);
    node.status({fill:'yellow',shape:'ring',text:'live only · storage unavailable'});
}
