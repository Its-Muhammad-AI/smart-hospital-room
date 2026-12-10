'use strict';

const {createServer, connect, isIPv4} = require('node:net');
const [brokerAddress, brokerPort, relayPort, ...addresses] = process.argv.slice(2);
if (!isIPv4(brokerAddress) || !addresses.length || addresses.some(address=>!isIPv4(address) || address==='0.0.0.0')) {
  throw new Error('Expected a WSL broker IPv4 and explicit Windows listener addresses.');
}

let connections = 0;
for (const host of addresses) {
  const server = createServer(client=>{
    if (connections >= 24) { client.destroy(); return; }
    connections++;
    const upstream = connect(Number(brokerPort),brokerAddress);
    function closeBoth() { client.destroy(); upstream.destroy(); }
    client.on('error',closeBoth);
    client.once('close',()=>{connections--;upstream.destroy();});
    upstream.on('error',closeBoth);
    upstream.once('close',()=>client.destroy());
    upstream.setTimeout(65000,closeBoth);
    client.pipe(upstream).pipe(client);
  });
  server.on('error',error=>{console.error(`MQTT relay could not bind ${host}:${relayPort} (${error.code})`);process.exit(1);});
  server.listen(Number(relayPort),host,()=>console.log(`MQTT relay listening on ${host}:${relayPort}`));
}
