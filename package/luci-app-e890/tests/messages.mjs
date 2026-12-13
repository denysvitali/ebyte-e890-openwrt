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
assert.equal(decode('00'.repeat(23)).info.name, 'Join request');
assert.equal(decode('2000').info, null);
assert.equal(decode('41' + '00'.repeat(12)).info, null);
assert.equal(decode('40000000000F000000000000').info, null);
assert.equal(decode('400000000000000000000000').info.port, null);
assert.deepEqual(decode('4000000000023412ABCD00FF00000000').info, {
	name: 'Unconfirmed uplink', counter: 4660, port: 0, length: 1
});
console.log('UTF-8, binary, Base64 and tentative LoRaWAN frame parsing passed');
