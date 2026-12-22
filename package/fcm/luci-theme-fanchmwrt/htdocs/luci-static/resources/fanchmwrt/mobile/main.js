'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.navigation as navigation';
'require fanchmwrt.mobile.home as home';
'require fanchmwrt.mobile.home.shortcuts as shortcuts';
'require fanchmwrt.mobile.statistics as statistics';
'require fanchmwrt.mobile.network as network';
'require fanchmwrt.mobile.apps as apps';
'require fanchmwrt.mobile.terminal as terminal';

const {el,t,icon,button} = ui;

return baseclass.extend({
	mount(shell,initial) {
		const root = el('div','shell');
		root.hidden = true;
		document.body.append(root);
		const nav = el('nav','nav');
		const tabs = new Map();
		let current = 'home', toastTimer;
		const router = navigation.create(shell,root,sync);
		const toast = el('div','toast');
		toast.setAttribute('role','status');
		const state = {
			shell, detail:router.detail,
			showSheet:router.showSheet, select,
			notice(text) {
				toast.textContent = text;
				clearTimeout(toastTimer);
				toastTimer = setTimeout(() => { toast.textContent = ''; },1900);
			},
			open({app,label}) {
				router.open({title:label,url:L.url(app.path)});
			},
			refresh() {
				state.catalog = shell.catalog;
				state.shortcuts.refresh();
				tabs.get('apps').refresh();
				tabs.get('home').refresh();
				sync();
			}
		};
		state.shortcuts = shortcuts.create(state);
		function sync() {
			const foreground = !document.hidden && !root.hidden;
			if (foreground && !state.catalog) return state.refresh();
			for (const [id,tab] of tabs)
				tab.activate?.(foreground && current === id && shell.installed !== undefined);
		}
		function select(id) {
			if (current === id) {
				tabs.get(id).page.scrollTop = 0;
				return;
			}
			current = id;
			for (const [key,tab] of tabs) {
				tab.page.hidden = key !== id;
				tab.control.setAttribute('aria-current',key === id ? 'page':'false');
			}
			sync();
		}

		for (const [id,title,module] of [
			['home',t('首页','Home'),home], ['statistics',t('统计','Statistics'),statistics],
			['terminal',t('终端','Clients'),terminal],
			['network',t('网络','Network'),network], ['apps',t('系统','System'),apps]
		]) {
			const page = el('section','page');
			page.dataset.page = id;
			page.setAttribute('aria-label',title);
			page.hidden = id !== current;
			const control = button('tab',title,() => select(id),icon(id),title);
			control.dataset.tab = id;
			control.setAttribute('aria-current',id === current ? 'page':'false');
			nav.append(control);
			root.append(page);
			tabs.set(id,{page,control,...module.mount(page,state,title)});
		}
		root.append(nav,toast);
		document.addEventListener('visibilitychange',sync);
		document.documentElement.classList.add('fm-mobile');
		state.refresh();
		if (initial) router.open(initial);
		else router.home();
	}
});
