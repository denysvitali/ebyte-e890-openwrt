'use strict';
'require view';
'require poll';
'require rpc';

function endpoint(method, params) {
	return rpc.declare({ object: 'e890.lora', method, params, reject: true });
}

const settings = ['region', 'subband', 'public'];
const status = endpoint('status');
const preview = endpoint('plan', settings);
const start = endpoint('start', settings);
const stop = endpoint('stop');
const probe = endpoint('probe');
const forward = endpoint('forward', ['enabled', 'host', 'port', 'eui', 'crc', 'interval', 'downlink', 'down_port']);

const errors = {
	tuning: _('Could not verify the channel plan on the radio.'),
	board: _('This board does not match the E890 profile.'),
	busy: _('Another process is using the radio. Stop it before checking again.'),
	spi: _('The LoRa SPI device is unavailable. Check the SPI service.'),
	reset: _('The reset line is unavailable. Check GPIO 11 and the board revision.'),
	revision: _('The chip revision could not be verified. Check the module, power and SPI wiring.'),
	model: _('This concentrator model is unsupported. Check the module marking.'),
	init: _('Radio initialization failed. Check that the module matches the selected band.'),
	clock: _('The concentrator clock did not advance. Check the module clock and power.'),
	receive: _('Reception failed. Stop the receiver and check the radio.'),
	timeout: _('The radio did not respond in time. Check the module and retry.'),
	config: _('Check the channel plan and receiver settings.'),
	status: _('Receiver status is unavailable.')
};

function button(label, action, style = '') {
	return E('button', { type: 'button', click: action, class: style }, [label]);
}

function choice(items) {
	return E('select', items.map(([value, label]) => E('option', { value }, [label])));
}

function field(label, control) {
	return E('label', { class: 'lr-field' }, [E('span', [label]), control]);
}

function panel(title, nodes) {
	return E('section', { class: 'lr-panel' }, [E('h3', [title]), ...nodes]);
}

function metric(label, value) {
	return E('div', [E('span', [label]), E('strong', [value ?? '—'])]);
}

function duration(seconds) {
	if (!Number.isFinite(seconds)) return '—';
	if (seconds < 60) return '%ds'.format(seconds);
	if (seconds < 3600) return '%dm %ds'.format(seconds / 60, seconds % 60);
	return '%dh %dm'.format(seconds / 3600, seconds % 3600 / 60);
}

function signal(value) {
	return Number.isFinite(value) ? Number(value.toFixed(1)) : '—';
}

function channelTable(channels, live) {
	if (!channels?.length) return E('p', [_('No channel plan available.')]);
	const digits = channels.some(c => c.hz % 1000) ? 4 : 3;
	const serviceFrequencies = new Set(channels.filter(c => c.sf).map(c => c.hz));
	return E('table', { 'aria-label': _('Channel frequencies and packet counts') }, [
		E('thead', {}, E('tr', [_('MHz'), _('Packets'), _('Valid'), 'RSSI', 'SNR', 'SF']
			.map(title => E('th', { scope: 'col' }, [title])))),
		E('tbody', channels.map(c => {
			const label = [(c.hz / 1e6).toFixed(digits)];
			if (serviceFrequencies.has(c.hz)) {
				label.push(E('span', [_('%d kHz').format(c.bandwidth ?? 125)]),
					E('span', [c.sf ? _('Service SF%d').format(c.sf) : _('Multi-SF')]));
			}
			return E('tr', { class: c.sf ? 'lr-service' : '' }, [
				E('th', { scope: 'row' }, label),
				...[c.received, c.valid, signal(c.last_rssi), signal(c.last_snr), c.last_sf]
					.map(value => E('td', [live ? value ?? '—' : '—']))
			]);
		}))
	]);
}

function traffic(s, live) {
	const values = live ? s : {};
	const children = [E('div', { class: 'lr-stats' }, [
		metric(_('Packets'), values.received), metric(_('Valid'), values.valid),
		metric(_('CRC errors'), values.invalid), metric(_('No CRC'), values.no_crc)
	])];
	if (live && s.minutes?.length) {
		const peak = Math.max(1, ...s.minutes);
		children.push(E('div', { class: 'lr-trend' }, s.minutes.map((n, i) =>
			E('i', { title: _('%d min ago · %d packets').format(s.minutes.length - i - 1, n),
				style: 'height:' + (100 * n / peak) + '%' }))));
		children.push(E('p', [_('Packets per minute · Last 15 minutes')]));
	}
	if (!live) {
		children.push(E('p', [_('Start the receiver to see live packet counts.')]));
		return children;
	}
	if (!s.valid) {
		const state = s.received ? _('No packets have passed CRC yet.') : _('No packets decoded yet.');
		children.push(E('p', { class: 'lr-verify' }, [E('strong', [state]), ' ',
			_('To verify reception, check that the valid count rises on the expected channel during a known uplink.')]));
	}
	if (!s.received) return children;
	children.push(E('p', [_('Last packet %s ago · %s dBm · %s dB · SF%s')
		.format(duration(s.last_age), signal(s.last_rssi), signal(s.last_snr), s.last_sf ?? '—')]));
	if (s.sf?.length) {
		const max = Math.max(1, ...s.sf);
		children.push(E('div', { class: 'lr-spread', 'aria-label': _('Packets by spreading factor') },
			s.sf.map((n, i) => E('div', [
				E('strong', [n]), E('div', {}, E('div', { style: 'height:' + n / max * 100 + '%' })),
				E('span', ['SF' + (i + 5)])
			]))));
	}
	return children;
}

function diagnostics(s) {
	const sync = s.public ? _('Public sync word 0x34 for SF7–12. SF5–6 use private 0x12.') : _('Private sync word 0x12.');
	const modes = [_('125 kHz · SF5–12')];
	for (const c of s.channels || [])
		if (c.sf) modes.push(_('%d kHz · Service SF%d').format(c.bandwidth, c.sf));
	const nodes = [E('p', [modes.join('  /  '), '. ', sync])];
	const d = s.diagnostics;
	if (!d) {
		nodes.push(E('p', [_('Hardware readings are unavailable.')]));
		return nodes;
	}
	const range = (min, max) => d.samples > 0 && Number.isInteger(min) && Number.isInteger(max)
		? '%d–%d'.format(min, max) : '—';
	nodes.push(
		E('div', { class: 'lr-stats lr-diag' }, [
			metric(_('Modem'), d.modem ? _('Enabled') : _('Disabled')),
			metric(_('HAL packets'), d.fetched), metric(_('Samples'), d.samples),
			metric(_('Raw RSSI A'), range(d.a_min, d.a_max)),
			metric(_('Raw RSSI B'), range(d.b_min, d.b_max))
		]),
		E('p', [_('RSSI ranges are uncalibrated. Signal activity alone cannot verify packet reception.')]),
		E('div', { class: 'lr-stats lr-diag' }, [
			metric(_('Sync errors'), d.sync_errors), metric(_('Payload errors'), d.payload_errors),
			metric(_('Good packets'), d.good)
		]),
		E('p', [_('The three 8-bit counters cover the multi-SF modem and can reset. HAL packets include all active modems this session.')])
	);
	return nodes;
}

function validHost(name) {
	if (/^[0-9.]+$/.test(name))
		return name.split('.').length === 4 &&
			name.split('.').every(part => /^(0|[1-9][0-9]{0,2})$/.test(part) && +part <= 255);
	return name.length <= 253 && name.split('.').every(part =>
		/^[a-zA-Z0-9]([a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?$/.test(part));
}

function serverForm(save, readonly) {
	const input = attrs => E('input', { type: 'text', autocomplete: 'off', ...attrs });
	const enabled = input({ type: 'checkbox' });
	const host = input({ maxlength: 253, spellcheck: 'false', autocapitalize: 'none' });
	const port = input({ type: 'number', min: 1, max: 65535, required: '' });
	const eui = input({ maxlength: 16, spellcheck: 'false', autocapitalize: 'none' });
	const interval = input({ type: 'number', min: 10, max: 3600, required: '' });
	const crc = [1, 2, 4].map(value => input({ type: 'checkbox', value }));
	const downlink = input({ type: 'checkbox' });
	const downPort = input({ type: 'number', min: 1, max: 65535, required: '' });
	const help = E('p');
	const downState = E('p');
	const downStats = E('div', { class: 'lr-stats lr-down' });
	const last = E('p');
	const message = E('p', { role: 'status' });
	const submit = E('button', { type: 'submit', class: 'lr-primary' }, [_('Save settings')]);
	const stats = E('div', { class: 'lr-stats' });
	const state = E('p');
	let dirty = false, locked = true, eu = false, current;

	const form = E('form', { class: 'lr-stack' }, [
		E('label', { class: 'lr-check' }, [enabled, _('Forward uplinks to this server')]),
		E('p', { class: 'lr-note' }, [_('Semtech UDP sends packet payloads and radio metadata without transport encryption. Use a trusted network or VPN.')]),
		field(_('Hostname or IPv4 address'), host),
		field(_('Gateway EUI · 16 hex digits'), eui),
		E('div', { class: 'lr-pair' }, [field(_('Uplink UDP port'), port), field(_('Status interval (s)'), interval)]),
		E('fieldset', [E('legend', [_('Forward packets with')]),
			...[_('Valid CRC'), _('CRC errors'), _('No CRC')].map((label, i) =>
				E('label', { class: 'lr-check' }, [crc[i], label]))]),
		E('fieldset', { class: 'lr-gate' }, [
			E('legend', [_('EU868 downlinks')]),
			E('label', { class: 'lr-check' }, [downlink, _('Allow radio transmissions')]),
			help, field(_('Downlink UDP port'), downPort)
		]),
		submit, message
	]);

	function gates() {
		const allowed = enabled.checked && eu && current?.tx_ready;
		for (const item of [host, eui, port, interval, ...crc]) item.disabled = locked || !enabled.checked;
		// A lost profile must never leave a checked permission impossible to revoke.
		downlink.disabled = locked || (!allowed && !downlink.checked);
		downPort.disabled = locked || !downlink.checked || !allowed;
		help.className = downlink.checked ? 'lr-note' : '';
		help.textContent = (current?.downlink || current?.down_active) && !downlink.checked
			? _('Saving stops the receiver and disables automatic startup immediately.')
			: !eu ? _('The saved and selected channel plans must both be EU868. Disable downlinks before changing regions.')
			: !current?.tx_ready ? _('A verified local transmit power profile is required. This page cannot create one.')
			: !enabled.checked ? _('Enable forwarding before allowing server downlinks.')
			: _('This permits the configured server to request over-the-air transmissions. Semtech UDP does not authenticate the server.');
	}


	form.addEventListener('input', () => {
		dirty = true;
		message.textContent = '';
		if (!enabled.checked) downlink.checked = false;
		gates();
	});
	form.addEventListener('submit', async ev => {
		ev.preventDefault();
		if (locked) return;
		const name = host.value.trim(), id = eui.value.trim();
		const mask = crc.reduce((bits, item) => item.checked ? bits | +item.value : bits, 0);
		if (enabled.checked && !validHost(name)) {
			message.textContent = _('Enter a DNS name or IPv4 address without a scheme or port.');
			host.focus();
		} else if (enabled.checked && !/^[0-9a-fA-F]{16}$/.test(id)) {
			message.textContent = _('Enter all 16 hexadecimal digits of the gateway EUI without separators.');
			eui.focus();
		} else if (enabled.checked && !mask) {
			message.textContent = _('Choose at least one packet type.');
			crc[0].focus();
		} else if (downlink.checked && (!enabled.checked || !eu || !current.tx_ready)) {
			message.textContent = _('Disable radio transmissions to save these settings.');
		} else {
			if (downlink.checked && !window.confirm(_('Allow this server to request EU868 radio transmissions? Only approve a trusted server on a protected network.'))) return;
			const revoke = (current.downlink || current.down_active) && !downlink.checked;
			message.textContent = _('Saving…');
			const saved = await save(enabled.checked, name, +port.value, id, mask, +interval.value,
				downlink.checked, downlink.checked ? +downPort.value : current.down_port || 1700);
			dirty = !saved;
			message.textContent = !saved ? _('Could not save settings. Check the fields and retry.') :
				revoke ? _('Downlinks disabled. The receiver is stopped.') :
				_('Saved. Changes take effect the next time the receiver starts.');
		}
	});

	return {
		nodes: [panel(_('Network server'), [form]), E('div', { class: 'lr-stack' }, [
			panel(_('Uplink delivery'), [state, stats,
				E('p', [_('Counts cover the current receiver session. An acknowledgement means the server replied to the UDP message.')])]),
			panel(_('Downlink activity'), [downState, downStats, last,
				E('p', [_('Accepted requests have been scheduled. A sent packet does not confirm delivery to an end device.')])])
		])],
		update(f, busy, eu868) {
			current = f;
			eu = eu868;
			locked = busy || readonly || !f;
			if (f && !dirty) {
				enabled.checked = !!f.enabled;
				downlink.checked = !!f.downlink;
				downPort.value = f.down_port ?? 1700;
				host.value = f.host || '';
				eui.value = f.eui || '';
				port.value = f.port ?? 1700;
				interval.value = f.interval ?? 30;
				crc.forEach(item => item.checked = !!((f.crc ?? 1) & +item.value));
			}
			for (const item of form.elements) item.disabled = locked;
			gates();
			state.textContent = !f ? _('Forwarding status unavailable') :
				f.active ? _('Forwarding active') : f.enabled ? _('Enabled for the next start') : _('Forwarding disabled');
			downState.textContent = !f ? _('Downlink status unavailable') :
				f.down_active ? _('Downlink socket active') : !f.downlink ? _('Downlinks disabled') :
				!f.tx_ready || !eu ? _('Downlinks blocked. Check the channel plan and power profile.') : _('Downlinks configured');
			downStats.replaceChildren(metric(_('Polls'), f?.pulls), metric(_('Poll replies'), f?.pull_acks),
				metric(_('Requests'), f?.requests), metric(_('Accepted'), f?.accepted),
				metric(_('Rejected'), f?.rejected), metric(_('Sent'), f?.down_sent));
			const result = f?.last_result;
			last.textContent = result ? _('Last request · %s').format(result === 'NONE' ? _('Scheduled') : result) : _('No requests this session.');
			stats.replaceChildren(metric(_('Sent'), f?.sent), metric(_('Acknowledged'), f?.acked), metric(_('Failed'), f?.failed));
		}
	};
}

return view.extend({
	load() {
		return status().catch(() => null);
	},

	render(initial) {
		const readonly = !L.hasViewPermission();
		const regions = ['EU868', 'US915', 'AU915', 'AS923', 'IN865', 'KR920', 'RU864'];
		const region = choice(regions.map(band => [band, band === 'AS923' ? 'AS923-1' : band]));
		const subband = choice(Array.from({ length: 8 }, (_, i) => [i + 1, String(i + 1)]));
		const group = field(_('Sub-band'), subband);
		const network = choice([['1', _('Public · LoRaWAN')], ['0', _('Private')]]);
		const badge = E('span', { class: 'lr-badge', role: 'status' });
		const device = E('strong');
		const revision = E('span');
		const buses = E('div', { class: 'lr-buses' });
		const diagnosis = E('p', { role: 'status' });
		const outbound = E('p', { class: 'lr-note' });
		const feedback = E('p', { role: 'alert', class: 'lr-note' });
		const channelView = E('div', { class: 'lr-table' });
		const totals = E('div');
		const readings = E('div', { class: 'lr-readings' });
		const details = E('details', { class: 'lr-diagnostics' }, [
			E('summary', [_('Receiver diagnostics')]), readings
		]);
		const active = E('span', { class: 'lr-region' });
		const check = button(_('Check radio'), () => run(probe));
		const enable = button(_('Start receiver'), () => {
			if (latest?.forward?.downlink && !window.confirm(_('Start with EU868 radio transmissions enabled for the configured network server?'))) return;
			return run(start, ...selection());
		}, 'lr-primary');
		const disable = button(_('Stop receiver'), () => run(stop), 'lr-stop');
		const server = serverForm((...params) => run(forward, ...params), readonly);
		let latest, lastProbe, busy, draft, previewData, generation = 0, request = 0;

		function selection() {
			return [region.value, group.hidden ? 1 : +subband.value, network.value === '1'];
		}

		function drawChannels() {
			const live = latest?.state === 'running';
			const channels = draft ? previewData?.channels : latest?.channels;
			active.textContent = region.value + (group.hidden ? '' : ' · ' + subband.value);
			if (draft && !previewData) channelView.textContent = _('Loading channel plan…');
			else channelView.replaceChildren(channelTable(channels, !draft && live));
		}

		async function edit() {
			group.hidden = !['US915', 'AU915'].includes(region.value);
			draft = true;
			previewData = null;
			update(latest);
			const token = ++request;
			const result = await preview(...selection()).catch(() => null);
			if (token !== request || !draft) return;
			previewData = result || {};
			drawChannels();
		}

		function update(s) {
			const running = s?.state === 'running';
			const listening = running || s?.state === 'starting';
			const locked = readonly || !s || !!busy;
			latest = s;
			if (listening) draft = false;
			if (!draft && s) {
				region.value = s.region;
				subband.value = s.subband || 1;
				group.hidden = !['US915', 'AU915'].includes(region.value);
				network.value = s.public ? '1' : '0';
			}
			for (const item of [region, subband, network]) item.disabled = locked || listening;
			enable.hidden = listening || readonly;
			const eu = s?.region === 'EU868' && region.value === 'EU868';
			const blocked = s?.forward?.downlink && (!eu || !s.forward.tx_ready || !s.forward.enabled);
			enable.disabled = locked || !region.value || !s.spi2 || blocked;
			enable.textContent = busy === start ? _('Starting…') : s?.enabled ? _('Restart receiver') : _('Start receiver');
			disable.hidden = readonly || !(listening || s?.enabled);
			disable.disabled = locked;
			disable.textContent = busy === stop ? _('Stopping…') : _('Stop receiver');
			check.hidden = readonly || listening;
			check.disabled = locked || !s.spi2;
			check.textContent = busy === probe ? _('Checking…') : _('Check radio');

			const result = s && !listening && (s.probe || lastProbe) || s;
			const issue = result?.error || s?.error;
			const chip = result?.model || s?.model;
			const code = result?.version;
			badge.dataset.state = s?.state || 'unknown';
			badge.textContent = !s ? _('Unavailable') : running ? _('Listening') :
				listening ? _('Starting') : s.state === 'error' ? _('Receiver error') : _('Stopped');
			device.textContent = chip ? 'Semtech ' + chip : _('LoRa concentrator');
			revision.textContent = (code || issue === 'revision') && Number.isInteger(code)
				? _('Revision 0x%s').format(code.toString(16).toUpperCase().padStart(2, '0'))
				: _('Unknown revision');
			buses.replaceChildren(...[['SPI 2 · LoRa', s?.spi2], ['SPI 1 · AUX', s?.spi1]].map(([name, available]) =>
				E('span', { class: available ? 'lr-ok' : '' }, [name + ' · ' + (!s ? '—' : available ? _('bound') : _('missing'))])));
			diagnosis.textContent = !s ? _('Cannot reach the radio service. Retrying…') :
				!s.spi2 ? errors.spi : issue ? errors[issue] || _('Radio check failed.') :
				running ? _('Listening for %s.').format(duration(s.uptime)) :
				listening ? _('Starting the radio…') : chip ? _('Radio identified. Choose a matching channel plan.') :
				_('The SPI driver is bound. Check the radio to identify the chip.');
			totals.replaceChildren(...traffic(s || {}, running));
			details.hidden = !running;
			readings.replaceChildren(...(running ? diagnostics(s) : []));
			drawChannels();
			outbound.textContent = blocked ? _('Disable downlinks in Network server before starting with this configuration.') :
				s?.forward?.down_active ? _('Downlinks are active over unencrypted UDP. Stop the receiver to end this session.') :
				s?.forward?.downlink ? _('Starting permits radio transmissions requested by the server over unencrypted UDP.') :
				s?.forward?.active ? _('Uplinks are being forwarded over unencrypted UDP.') :
				s?.forward?.enabled ? _('Starting the receiver will forward uplinks to the configured server over unencrypted UDP.') : '';
			server.update(s?.forward, locked, eu);
		}

		async function run(action, ...params) {
			if (busy || readonly || !latest) return false;
			++generation;
			feedback.textContent = '';
			busy = action;
			update(latest);
			try {
				const response = await action(...params);
				if (!response?.state) throw new Error();
				if (action === probe) lastProbe = response.probe;
				if (action === start || action === stop) lastProbe = null;
				if (action === start) draft = false;
				latest = response;
				return true;
			} catch (e) {
				feedback.textContent = _('The gateway did not confirm the request. Check the receiver status before retrying.');
				return false;
			} finally {
				busy = null;
				update(latest);
			}
		}

		for (const item of [region, subband, network]) item.addEventListener('change', edit);
		const receiver = E('div', { class: 'lr-grid' }, [
			E('div', { class: 'lr-stack' }, [
				E('section', { class: 'lr-panel lr-radio' }, [
					E('div', { class: 'lr-identity' }, [
						E('<svg aria-hidden="true" width="44" height="44" viewBox="0 0 44 44" fill="none" stroke="currentColor" stroke-linecap="round" stroke-width="2"><circle cx="22" cy="18" r="2" fill="currentColor"/><path d="M17 38l5-18 5 18m-7-6h4M15 11a10 10 0 0 0 0 14m14 0a10 10 0 0 0 0-14M10 6a17 17 0 0 0 0 24m24 0a17 17 0 0 0 0-24"/></svg>'),
						E('div', [device, revision])
					]), buses, diagnosis, check
				]),
				panel(_('Channel plan'), [
					E('div', { class: 'lr-pair' }, [field(_('Region'), region), group]),
					field(_('Sync word'), network),
					E('p', [readonly ? _('Read-only access') :
						_('Choose the band fitted to this gateway. Starting saves the plan and enables startup after reboot. Stopping disables it.')]),
					outbound, E('div', { class: 'lr-actions' }, [enable, disable])
				])
			]),
			E('div', { class: 'lr-stack' }, [
				panel(_('Packet activity'), [totals, details]),
				panel(_('Channels'), [active, channelView,
					E('p', [_('RSSI in dBm, SNR in dB and spreading factor (SF) refer to the last packet on each channel.')])])
			])
		]);
		const uplink = E('div', { class: 'lr-grid' }, server.nodes);
		const tabs = [_('Receiver'), _('Network server')].map((name, i) =>
			button(name, () => {
				receiver.hidden = i !== 0;
				uplink.hidden = i !== 1;
				tabs.forEach((tab, n) => tab.setAttribute('aria-pressed', String(i === n)));
			}));
		tabs[0].click();
		update(initial);
		poll.add(async () => {
			if (busy) return;
			const token = generation;
			const s = await status().catch(() => null);
			if (token === generation) update(s);
		}, 5);

		return E('div', { id: 'e890-lora' }, [
			E('link', { rel: 'stylesheet', href: L.resource('view/e890/lora.css') }),
			E('div', { class: 'lr-title' }, [E('h2', [_('LoRa gateway')]), badge]),
			E('div', { class: 'lr-tabs' }, tabs), feedback, receiver, uplink
		]);
	},

	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});
