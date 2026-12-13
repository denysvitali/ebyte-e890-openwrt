// SPDX-License-Identifier: GPL-2.0-only
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const file = new URL('../htdocs/luci-static/resources/view/e890/lora.js', import.meta.url);
const source = readFileSync(file, 'utf8');
const decode = new Function('_', source.slice(source.indexOf('function frameInfo'),
	source.indexOf('function messageRow')) + 'return decodeFrame;')(s => s);

assert.equal(decode('').text, '');
assert.equal(decode('4772C3BC737365').text, 'Grüsse');
assert.equal(decode('00E280AE').text, '\\u0000\\u202e');
assert.equal(decode('FF80').text, null);
assert.equal(decode('FF80').base64, '/4A=');
assert.deepEqual(decode('00010203040506070811121314151617183412AABBCCDD').info, {
	name: 'Join request', joinEui: '0807060504030201', devEui: '1817161514131211',
	nonce: 4660, mic: 'AA BB CC DD'
});
assert.deepEqual(decode('20' + 'AA'.repeat(16)).info, {
	name: 'Join accept', encryptedJoin: Array(16).fill('AA').join(' ')
});
assert.equal(decode('2000').info, null);
assert.equal(decode('41' + '00'.repeat(12)).info, null);
assert.equal(decode('40000000000F000000000000').info, null);
assert.equal(decode('400000000000000000000000').info.port, null);
assert.equal(decode('4000000000023412ABCD00FF00000000').info, null); // FOpts and port zero
assert.deepEqual(decode('8001020304003412011122334455AABBCCDD').info, {
	name: 'Confirmed uplink', confirmed: true, devAddr: '04030201', control: '00',
	flags: [], counter: 4660, options: '', port: 1, payload: '11 22 33 44 55', length: 5, mic: 'AA BB CC DD'
});
const down = decode('60FFFFFFFFB2FFFFABCD01FF01020304').info;
assert.equal(down.devAddr, 'FFFFFFFF');
assert.equal(down.confirmed, false);
assert.deepEqual(down.flags, ['ADR', 'ACK', 'FPending']);
assert.equal(down.options, 'AB CD');
assert.equal(down.counter, 65535);
assert.equal(down.payload, 'FF');
const mac = decode('400000000050000000A000000000').info;
assert.deepEqual(mac.flags, ['ADRACKReq', 'Class B']);
assert.equal(mac.port, 0);
assert.equal(mac.payload, 'A0');
console.log('UTF-8, binary, Base64 and tentative LoRaWAN frame parsing passed');
