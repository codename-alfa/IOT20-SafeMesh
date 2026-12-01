const net = require('node:net');
const Aedes = require('aedes');

function startBroker(port = 1883, host = '0.0.0.0') {
    const aedes = Aedes();
    const server = net.createServer(aedes.handle);

    aedes.on('client', (client) => {
        console.log(`[MQTT] client connected: ${client ? client.id : 'unknown'}`);
    });
    aedes.on('clientDisconnect', (client) => {
        console.log(`[MQTT] client disconnected: ${client ? client.id : 'unknown'}`);
    });

    return new Promise((resolve, reject) => {
        server.once('error', reject);
        server.listen(port, host, () => {
            const addr = server.address();
            const boundPort = typeof addr === 'object' && addr ? addr.port : port;
            console.log(`[MQTT] Aedes broker listening on ${host}:${boundPort}`);
            resolve({
                aedes,
                server,
                port: boundPort,
                close: () =>
                    new Promise((res) => {
                        server.close(() => {
                            aedes.close(() => res());
                        });
                    }),
            });
        });
    });
}

if (require.main === module) {
    const port = Number(process.env.MQTT_PORT || 1883);
    const host = process.env.MQTT_HOST || '0.0.0.0';
    startBroker(port, host).catch((err) => {
        console.error('[MQTT] failed to start:', err);
        process.exit(1);
    });
}

module.exports = { startBroker };
