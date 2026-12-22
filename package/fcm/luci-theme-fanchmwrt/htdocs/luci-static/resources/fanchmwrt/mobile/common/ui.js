'use strict';
'require baseclass';

const paths = {
	health: 'M2 12h5l3-8 4 16 3-8h5',
	traffic: 'M6 3v17m-4-4 4 4 4-4m8 5V4l-4 4m4-4 4 4',
	cpu: 'M5 5h14v14H5zM9 9h6v6H9zM9 2v3m6-3v3M9 19v3m6-3v3M2 9h3m-3 6h3m14-6h3m-3 6h3',
	memory: 'M2 6h20v11H2zM6 10v3m4-3v3m4-3v3m4-3v3M6 17v2m4-2v2m4-2v2m4-2v2',
	storage: 'M2 14l4-10h12l4 10v6H2zM2 14h20M6 17h1m3 0h1',
	clients: 'M3 15V5h13v4M1 18h11m3-6h7v10h-7z',
	load: 'M3 18a10 10 0 1 1 18 0M12 14l5-6M12 14h.1',
	temp: 'M9 14V5a3 3 0 0 1 6 0v9a5 5 0 1 1-6 0M12 9v8m0 0v1',
	internet: 'M22 12a10 10 0 1 1-20 0 10 10 0 1 1 20 0M2 12h20M12 2q-9 10 0 20 9-10 0-20',
	topology: 'M9 3h6v5H9zM2 16h6v5H2zm14 0h6v5h-6zM12 8v4m-7 4v-4h14v4',
	wireless: 'M2 9q10-9 20 0M5 13q7-6 14 0m-11 4q4-3.5 8 0m-4 3h.1',
	system: 'M2 12h20v8H2zM6 16h.1m4 0h.1M6 12 4 3m14 9 2-9m-5 4q-3-3-6 0',
	ports: 'M2 4h20v13h-6v3H8v-3H2zM6 8v3m4-3v3m4-3v3m4-3v3',
	edit: 'M3 7h4m4 0h10M3 17h10m4 0h4M7 5h4v4H7zm6 10h4v4h-4z',
	grip: 'M9 5h.2M15 5h.2M9 12h.2M15 12h.2M9 19h.2M15 19h.2',
	up: 'M5 15l7-7 7 7', down: 'M5 9l7 7 7-7', close: 'M5 5l14 14M5 19 19 5',
	copy: 'M8 8h12v13H8zM4 16V3h11'
};

function svg(name, attrs) {
	const node = document.createElementNS('http://www.w3.org/2000/svg', name);
	for (const key in attrs) node.setAttribute(key, attrs[key]);
	return node;
}

function icon(name) {
	const node = svg('svg', { viewBox: '0 0 24 24', 'aria-hidden': true, class: 'fd-icon' });
	node.append(svg('path', { d: paths[name], 'stroke-width': name === 'grip' ? 3 : 1.8 }));
	return node;
}

function t(zh, en) {
	return /^zh/i.test(document.documentElement.lang) ? zh : _(en);
}

return baseclass.extend({
	icon, svg, t,
	bytes(value) {
		if (!Number.isFinite(value)) return '—';
		const unit = Math.max(0, Math.min(5, Math.floor(Math.log2(value || 1) / 10)));
		return (value / 1024 ** unit).toFixed(unit ? 1 : 0) + ' ' + ['B','KB','MB','GB','TB','PB'][unit];
	},
	duration(sec) {
		if (!Number.isFinite(sec)) return '—';
		const days = Math.floor(sec / 86400);
		return (days ? days + t(' 天 ','d ') : '') + Math.floor(sec / 3600 % 24) + t(' 时 ','h ') + Math.floor(sec / 60 % 60) + t(' 分','m');
	}
});
