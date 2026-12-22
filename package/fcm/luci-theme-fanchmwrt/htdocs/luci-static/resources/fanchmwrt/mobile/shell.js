'use strict';
'require baseclass';
'require ui';
'require fanchmwrt.appicons as appIcons';
'require fanchmwrt.mobile.main as mobile';
'require fanchmwrt.mobile.components as components';

const {t,el} = components;
const colors = ['#1769c2','#6854c4','#0b796d','#af3e72','#28619f',
	'#4756b8','#b74f21','#08728c','#8048ab','#24724d','#395f90'];

function letterTile(title) {
	let hash = 0;
	for (const ch of title) hash = (hash * 31 + ch.codePointAt(0)) >>> 0;
	const tile = el('div','',(Array.from(title.trim())[0] || '?').toUpperCase());
	tile.className = 'letter-tile';
	tile.style.background = colors[hash % colors.length];
	return tile;
}

// ui.menu supplies only the current session's visible routes, in LuCI order.
function catalog(tree) {
	const installed = new Map(), groups = [];
	const other = {id:'other',title:t('其他应用','Other apps'),apps:[]};
	const admin = ui.menu.getChildren(tree).find(node => node.name === 'admin');
	function add(group,app) {
		group.apps.push({id:app.path,app,label:app.title,category:group.title});
	}
	function visit(parent,base,group) {
		for (const child of ui.menu.getChildren(parent)) {
			const path = base + '/' + child.name;
			if (path === 'admin/logout') { installed.hasLogout = true; continue; }
			if (!child.title || path === 'admin/fanchmwrt_mobile') continue;
			const children = ui.menu.getChildren(child);
			if (!children.length && child.action?.type === 'firstchild') continue;
			const app = {path,title:_(child.title)};
			installed.set(path,app);
			if (!group) {
				const section = {id:path,title:app.title,apps:[]};
				if (children.length) visit(child,path,section);
				if (section.apps.length) groups.push(section);
				else add(other,app);
			}
			else {
				if (base === group.id) add(group,app);
				if (children.length) visit(child,path,group);
			}
		}
	}
	if (admin) visit(admin,'admin');
	if (other.apps.length) groups.push(other);
	return {installed,groups};
}

// The outer page passes bookmarks in the fragment, never in a server-side redirect.
function destination(value,installed) {
	if (!value || !installed) return null;
	try {
		const url = new URL(value,location.href);
		const admin = new URL(L.url('admin'),location.href).pathname.replace(/\/$/, '') + '/';
		if (url.origin !== location.origin || url.username || url.password || !url.pathname.startsWith(admin)) return null;
		let path = 'admin/' + url.pathname.slice(admin.length).replace(/\/$/, '');
		while (path.includes('/')) {
			const app = installed.get(path);
			if (app) return {url:url.href,title:app.title};
			path = path.slice(0,path.lastIndexOf('/'));
		}
	}
	catch (_) {}
	return null;
}

return baseclass.extend({
	async start(host) {
		const menu = await ui.menu.load().then(catalog).catch(() => ({installed:null,groups:[]}));
		const shell = {
			user:host.dataset.user || '', installed:menu.installed,
			catalog:{groups:menu.groups},
			appGlyph(app,cls) { return appIcons.glyph(shell,app,cls); },
			letterTile,
			destination:value => destination(value,menu.installed)
		};
		let initial;
		if (location.hash) {
			try { initial = shell.destination(decodeURIComponent(location.hash.slice(1))); }
			catch (_) {}
			history.replaceState(null,'',location.pathname);
		}
		mobile.mount(shell,initial);
		host.hidden = true;
	}
});
