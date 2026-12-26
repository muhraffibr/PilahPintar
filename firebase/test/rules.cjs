// Run only with the local Realtime Database emulator and a demo project.
const fs = require('node:fs');
const { initializeTestEnvironment, assertFails, assertSucceeds } = require('@firebase/rules-unit-testing');
const seed = require('../seed_data.json');
const path = 'commands/latest';
const fresh = { command: 'START', issued_at: { '.sv': 'timestamp' }, source: 'mobile_app', status: 'PENDING' };

async function run() {
  const env = await initializeTestEnvironment({
    projectId: 'demo-pilahpintar',
    database: {
      host: '127.0.0.1', port: 9106,
      rules: fs.readFileSync(__dirname + '/../database.rules.json', 'utf8'),
    },
  });
  let count = 0;
  const allow = async (promise) => { const v = await assertSucceeds(promise); count++; return v; };
  const deny = async (promise) => { await assertFails(promise); count++; };
  try {
    await env.withSecurityRulesDisabled(ctx => ctx.database().ref().set({
      ...seed, operators: { operator: true, dual: true }, devices: { device: true, dual: true },
    }));
    const ref = id => (id ? env.authenticatedContext(id) : env.unauthenticatedContext()).database().ref();
    const op = ref('operator');
    const dev = ref('device');
    for (const client of [ref(), ref('stranger'), ref('dual')]) {
      await deny(client.child('bins').once('value'));
      await deny(client.child(path).set(fresh));
      await deny(client.child('settings').set(seed.settings));
      await deny(client.child('operators/stranger').set(true));
      await deny(client.child('system_status').set(seed.system_status));
      await deny(client.child('notifications/id').set(seed.notifications.seed_full_anorganik));
    }
    await deny(op.once('value'));
    await allow(op.child('operators/operator').once('value'));
    await deny(op.child('operators/other').once('value'));
    await deny(op.child('devices/device').once('value'));
    await deny(op.child('devices/operator').set(true));
    await deny(dev.child('operators/device').set(true));
    for (const key of ['system_status', 'bins', 'sortings', 'settings', 'notifications', path]) {
      await allow(op.child(key).once('value'));
    }
    await allow(dev.child('settings').once('value'));
    await deny(dev.child('settings').set(seed.settings));
    await allow(op.child('settings').set(seed.settings));
    await deny(op.child('settings/full_threshold').set(71));
    await deny(op.child('settings').remove());
    await allow(op.child('notifications').update({ 'seed_full_anorganik/is_read': true }));
    await allow(op.child('notifications/demo').set({ ...seed.notifications.seed_full_anorganik, id: 'demo' }));
    await deny(op.child('system_status').set(seed.system_status));
    await allow(dev.child('system_status').update(seed.system_status));
    await allow(dev.child('bins').update({ 'organik/capacity_percentage': 60 }));
    await deny(dev.child('bins/organik/capacity_percentage').set(110));
    await allow(dev.child('sortings/new').set(seed.sortings['-seed0001']));
    await deny(dev.child('sortings/new/status').set('FAILED'));
    await deny(dev.child(path).set(fresh));
    await deny(op.child(path).set({ ...fresh, issued_at: 1 }));
    await deny(op.child(path).set({ ...fresh, extra: true }));
    await deny(op.child(path).set({ ...fresh, command: 'INVALID' }));
    await allow(op.child(path).set(fresh));
    const cmd = (await allow(dev.child(path).once('value'))).val();
    await deny(op.child(path + '/status').set('DONE'));
    await deny(dev.child(path).set({ ...cmd, command: 'STOP', status: 'ACK' }));
    await deny(dev.child(path).set({ ...cmd, issued_at: 1, status: 'DONE' }));
    await allow(dev.child(path).set({ ...cmd, status: 'ACK' }));
    await allow(dev.child(path).set({ ...cmd, status: 'DONE' }));
    await deny(dev.child(path + '/status').set('FAILED'));
    await deny(op.child(path).remove());
    await allow(op.child(path).set({ ...fresh, command: 'STOP' }));
    await allow(dev.child(path).update({ status: 'FAILED', reason: 'NO_REPLY' }));
    await env.withSecurityRulesDisabled(ctx => ctx.database().ref('operators/operator').remove());
    await deny(op.child(path).set(fresh));
    console.log(count + ' checks passed on local RTDB emulator');
  } finally {
    await env.cleanup();
  }
}
run().catch(e => { console.error(e); process.exitCode = 1; });
