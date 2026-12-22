'use strict';
'require baseclass';
'require fanchmwrt.icons.registry as registry';

const { icons, routes, aliases, palette } = registry;
const byName = new Map();
for (const [name, icon] of Object.entries(icons)) {
	const key = name.replace(/_/g, '');
	if (!byName.has(key)) byName.set(key, icon);
}
for (const [alias, name] of Object.entries(aliases)) byName.set(alias, icons[name]);

// Only registry entries can select an SVG. A shortcut alias never changes the icon.
function resolve(path) {
	const route = String(path || '').toLowerCase();
	if (Object.hasOwn(routes, route)) return icons[routes[route]];
	if (route.startsWith('builtin:')) {
		const id = route.slice(8);
		return Object.hasOwn(icons, id) ? icons[id] : null;
	}
	const name = route.split('/').pop().replace(/^luci-app-/, '').replace(/^fwx_/, '').replace(/[-_]/g, '');
	return byName.get(name) || null;
}

function colorFor(path) {
	let hash = 0;
	for (let i = 0; i < path.length; i++)
		hash = (Math.imul(hash, 31) + path.charCodeAt(i)) | 0;
	return palette[(hash >>> 0) % palette.length];
}

function glyph(shell, app, cls) {
	const { path } = app;
	const title = (path && shell?.installed?.get(path)?.title) || app.title;
	const key = path || 'builtin:' + app.id;
	const spec = resolve(key);
	const tile = document.createElement('span');
	tile.className = 'fanchmwrt-app-icon';
	tile.setAttribute('aria-hidden', 'true');
	if (cls) {
		tile.classList.add(cls);
		tile.dataset.iconSlot = cls;
	}
	if (path) tile.dataset.appIcon = path;

	function label(text) {
		const mark = document.createElement('i');
		mark.textContent = text;
		mark.style.setProperty('--letters', Array.from(text).length);
		tile.appendChild(mark);
	}

	function fallback() {
		tile.replaceChildren();
		tile.classList.add('is-initial');
		label((Array.from((title || '').trim())[0] || '?').toUpperCase());
	}

	function image(src, kind, onError) {
		const img = document.createElement('img');
		img.alt = '';
		img.draggable = false;
		img.className = kind;
		img.onerror = onError;
		tile.appendChild(img);
		img.src = src;
	}

	function standard() {
		tile.replaceChildren();
		tile.style.setProperty('--icon-color', spec?.color || colorFor(key));
		if (!spec) return fallback();
		if (spec.glyph) {
			const kind = spec.text ? 'shield' : 'symbol';
			image(L.resource('fanchmwrt/icons/glyphs/' + spec.glyph + '.svg'), kind, fallback);
		}
		if (spec.text) label(spec.text);
	}

	standard();
	return tile;
}

return baseclass.extend({ glyph, resolve });
