'use strict';
'require baseclass';
'require poll';
'require rpc';

const paths = {
	home: 'M3 3h7v7H3z M14 3h7v7h-7z M3 14h7v7H3z M14 14h7v7h-7z',
	lora: 'M10 9a2 2 0 1 0 4 0a2 2 0 1 0-4 0M8 5a6 6 0 0 0 0 8M16 5a6 6 0 0 1 0 8M5 2a10 10 0 0 0 0 14M19 2a10 10 0 0 1 0 14M12 11l-4 11m4-11 4 11m-6-4h4',
	wifi: 'M2 8a15 15 0 0 1 20 0M5 12a10.5 10.5 0 0 1 14 0M8.5 16a5 5 0 0 1 7 0M12 20h.01',
	network: 'M9 3h6v6H9zM3 15h6v6H3zM15 15h6v6h-6zM12 9v3M6 15v-3h12v3',
	system: 'M4 5h16v14H4zM8 9h8M8 14h2m4 0h2',
	status: 'M2 12h5l3-8 4 16 3-8h5',
	logout: 'M10 4H4v16h6m-1-8h12m-5-5 5 5-5 5',
	more: 'M3 6h18M3 12h18M3 18h18',
	close: 'M5 5l14 14M5 19 19 5',
	right: 'M9 5l7 7-7 7',
	clock: 'M21 12a9 9 0 1 1-18 0a9 9 0 0 1 18 0M12 7v5l3 2',
	memory: 'M5 5h14v14H5zM9 9h6v6H9zM9 2v3m6-3v3M9 19v3m6-3v3M2 9h3m-3 6h3m14-6h3m-3 6h3',
	storage: 'M3 13l3-9h12l3 9v6H3zM3 13h18m-5 3h1'
};
function icon(key) {
	return E('<svg class="rg-icon" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="' + (paths[key] || paths.system) + '"/></svg>');
}
const info = rpc.declare({ object: 'system', method: 'info' });
const board = rpc.declare({ object: 'system', method: 'board' });
const radio = rpc.declare({ object: 'e890.lora', method: 'status', reject: true });

function metric(label, name) {
	const value = E('strong'), detail = E('small'), bar = E('i');
	const node = E('div', { class: 'rg-meter' }, [
		E('div', [icon(name), label]), value, E('div', { class: 'rg-track' }, [bar]), detail
	]);
	return { node, update(used, total) {
		const pct = total ? Math.round(100 * used / total) : null;
		value.textContent = pct == null ? '—' : pct + '%';
		detail.textContent = total ? '%s / %s MiB'.format(used.toFixed(1), total.toFixed(1)) : '';
		bar.style.width = (pct || 0) + '%';
	} };
}

function overview(view, link) {
	const uptime = E('span'), release = E('span'), rx = E('strong'), meta = E('small');
	const memory = metric(_('Memory'), 'memory'), storage = metric(_('Storage'), 'storage');
	const panel = E('section', { class: 'rg-overview' }, [
		E('div', { class: 'rg-hero' }, [
			E('small', [_('Gateway overview')]), E('h1', ['E890 LG12']), release,
			E('div', [icon('clock'), uptime])
		]),
		E('div', { class: 'rg-meters' }, [memory.node, storage.node]),
		link ? E('a', { class: 'rg-radio', href: link.href }, [
			E('span', [icon('lora')]), E('div', [E('b', [_('LoRa gateway')]), meta]), rx, icon('right')
		]) : ''
	]);
	document.body.classList.add('rg-home');
	view.before(panel);
	board().then(data => { release.textContent = 'OpenWrt ' + (data.release?.version || ''); });
	async function refresh() {
		const [s, r] = await Promise.all([L.resolveDefault(info(), {}), link && L.resolveDefault(radio(), {})]);
		const minutes = Math.floor(s.uptime / 60);
		uptime.textContent = s.uptime == null ? _('Unavailable') :
			_('Uptime') + '  ' + (minutes >= 1440 ? Math.floor(minutes / 1440) + 'd ' : '') +
			Math.floor(minutes / 60) % 24 + 'h ' + minutes % 60 + 'm';
		const m = s.memory || {}, disk = s.root || {};
		memory.update((m.total - (m.available ?? m.free)) / 1048576, m.total / 1048576);
		storage.update(disk.used / 1024, disk.total / 1024);
		if (!link) return;
		const state = r.state === 'running' && r.diagnostics?.modem === false ? 'error' : r.state;
		const recent = r.received && r.last_age != null && r.last_age < 60;
		rx.textContent = ({ running: recent ? _('Receiving') : _('Listening'), starting: _('Starting'), stopped: _('Stopped'),
			error: _('Check radio') })[state] || _('Unavailable');
		rx.classList.toggle('rg-on', state === 'running');
		const packets = state === 'running' && !r.received ? _('No packets yet') : _('%d packets').format(r.received || 0);
		meta.textContent = r.region ? '%s · %s'.format(r.region, packets) : '';
	}
	refresh();
	poll.add(refresh, 10);

	// Preserve LuCI's live include nodes and their event handlers.
	const observer = new MutationObserver(() => {
		const sections = view.querySelectorAll(':scope > .cbi-section');
		if (!sections.length) return;
		observer.disconnect();
		view.before(E('h2', { class: 'rg-details' }, [_('Device details')]));
		sections.forEach(section => {
			const title = section.querySelector('.cbi-title h3');
			if (!title) return;
			const toggle = title.querySelector('[data-indicator="poll-status"]');
			const label = title.firstChild.textContent;
			const control = E('button', { type: 'button', class: 'rg-fold' }, [label, icon('right')]);
			const content = title.parentElement.nextElementSibling;
			if (!content || !toggle) return;
			function expand(open) {
				if (open && content.style.display === 'none') toggle.click();
				section.classList.toggle('rg-closed', !open);
				control.setAttribute('aria-expanded', String(open));
			}
			title.replaceChildren(control);
			control.addEventListener('click', () => expand(section.classList.contains('rg-closed')));
			expand(false);
		});
	});
	observer.observe(view, { childList: true });
	if (view.querySelector('.cbi-section')) view.append(document.createTextNode(''));
}

function navigation(menu) {
	const header = document.querySelector('body > header'), route = L.env.dispatchpath.join('/');
	const links = Array.from(menu.querySelectorAll('a[href]:not([href="#"])'));
	const find = suffix => links.find(a => a.pathname.endsWith('/admin/' + suffix));
	const shortcuts = [[find('status/overview'), 'home', _('Overview')],
		[find('lora'), 'lora', _('LoRa')], [find('network/wireless'), 'wifi', _('Wi-Fi')]].filter(item => item[0]);
	const nav = E('nav', { class: 'rg-nav', 'aria-label': _('Navigation') });
	const dock = E('nav', { class: 'rg-dock', 'aria-label': _('Quick links') });
	const drawer = E('dialog', { class: 'rg-drawer', 'aria-label': _('Menu') });
	const dismiss = E('button', { type: 'button', 'aria-label': _('Close'), click: () => drawer.close() }, [icon('close')]);
	drawer.append(E('div', [E('b', [_('Menu')]), dismiss]));
	drawer.addEventListener('click', e => { if (e.target === drawer) drawer.close(); });
	const isCurrent = a => a.pathname === L.url(route);
	function link(a, key, label) {
		const el = E('a', { href: a.href }, [key ? icon(key) : '', label || a.textContent]);
		if (isCurrent(a)) el.setAttribute('aria-current', 'page');
		return el;
	}
	shortcuts.forEach(([a,key,label]) => {
		dock.append(link(a,key,label));
		nav.append(link(a,key,label));
	});
	for (const item of menu.children) {
		const a = item.firstElementChild;
		if (shortcuts.some(([shortcut]) => shortcut === a)) continue;
		const children = Array.from(item.querySelectorAll(':scope > ul > li > a'));
		if (!children.length) {
			nav.append(link(a, a.pathname.endsWith('/logout') ? 'logout' : 'right'));
			continue;
		}
		const group = E('details');
		const key = children[0].pathname.split('/admin/')[1]?.split('/')[0];
		group.append(E('summary', [icon(key), a.textContent, icon('right')]));
		for (const sub of children) {
			if (isCurrent(sub) && !shortcuts.some(([shortcut]) => shortcut === sub)) group.open = true;
			group.append(link(sub));
		}
		nav.append(group);
	}
	const side = E('aside', { class: 'rg-side' }, [nav]);
	drawer.append(nav.cloneNode(true));
	dock.append(E('button', { type: 'button', click: () => drawer.showModal() }, [icon('more'), _('More')]));
	const brand = header.querySelector('.brand');
	brand.replaceChildren(icon('lora'), 'E890');
	document.body.append(side, drawer, dock);
	document.body.classList.add('rg-ready');
	if (route === 'admin/status/overview' && document.querySelector('#view'))
		overview(document.querySelector('#view'), find('lora'));
}

return baseclass.extend({
	__init__() {
		const menu = document.querySelector('#topmenu');
		if (!menu) return;
		const watch = new MutationObserver(() => {
			if (!menu.children.length) return;
			watch.disconnect();
			navigation(menu);
		});
		watch.observe(menu, { childList: true });
		if (menu.children.length) menu.append(document.createTextNode(''));
	}
});
