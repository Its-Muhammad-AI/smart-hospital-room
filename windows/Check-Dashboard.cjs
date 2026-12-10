'use strict';

// Read-only health check. It observes the HTTP/WebSocket path without publishing.
const endpoint = process.argv[2] || 'ws://127.0.0.1:1880/ws/hospital';
const socket = new WebSocket(endpoint);
const topics = new Set();
let snapshot = false;
let connected = null;
let availability = null;
let done = false;

function finish() {
  if (done) return;
  done = true;
  const recent = [...topics].sort();
  const result = {snapshot, mqttBrokerConnected:connected, esp32Availability:availability, freshTopics:recent};
  console.log(JSON.stringify(result));
  if (!snapshot || connected===false || availability===0 || recent.length===0) process.exitCode=1;
  socket.close();
}

socket.onopen = () => socket.send(JSON.stringify({type:'snapshot_request'}));
socket.onmessage = event => {
  const message = JSON.parse(event.data);
  if (message.type==='snapshot' || message.type==='link') {
    snapshot ||= message.type==='snapshot';
    connected = message.brokerConnected;
    availability = message.availability;
  }
  if (message.type==='update') topics.add(message.k);
};
socket.onerror = finish;
setTimeout(finish,4200);
