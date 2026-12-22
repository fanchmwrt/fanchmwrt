'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.home.fanchmwrt as fanchmwrt';
'require fanchmwrt.mobile.home.fwx-data as fwxData';

const {el,t,icon,button} = ui;
const layoutKey = 'fanchmwrt.mobile.home';
const layouts = [
	['style1',t('经典信息面板','Classic dashboard')],
	['style2',t('家庭路由器面板','Home router')]
];

function initialLayout() {
	try {
		const saved = localStorage.getItem(layoutKey);
		return saved === 'style2' || saved === 'network' ? 'style2' : 'style1';
	}
	catch (_) { return 'style1'; }
}

function layoutPicker(active,select) {
	return el('div','picker',layouts.map(([id,label]) => {
		const preview = el('span','mini',el('i'),el('span','',el('i'),el('i')));
		preview.setAttribute('aria-hidden','true');
		const choice = button('choice',label,() => {
			choice.closest('dialog').close();
			if (id !== active) select(id);
		},preview,el('span','',label,icon('check')));
		choice.dataset.layout = id;
		choice.setAttribute('aria-pressed',String(id === active));
		return choice;
	}));
}

return baseclass.extend({
	mount(page,state) {
		const shell = state.shell;
		const settings = t('首页风格','Home style');
		const title = el('strong','brand');
		const top = el('div','top',title,button('options',settings,options,icon('settings')));
		const message = el('div','home-message');
		message.setAttribute('role','status');
		const body = el('div','overview');
		page.append(top,message,body);
		const source = fwxData.create();
		let layout = initialLayout(), active = false, view, last, today;
		let generation = 0, timer, dailyTimer;

		function options() {
			const items = [];
			if (shell.installed?.hasLogout)
				items.push([t('退出登录','Log out'),() => window.location.assign(L.url('admin/logout'))]);
			state.showSheet(settings,items,layoutPicker(layout,id => {
				layout = id;
				try { localStorage.setItem(layoutKey,id); }
				catch (_) { state.notice(t('仅本次访问生效','Changed for this visit only')); }
				page.scrollTop = 0;
				refresh();
			}));
		}

		function draw() {
			if (!last) return;
			title.textContent = layout === 'style2' ? t('首页','Home') : last.model || last.hostname || 'FanchmWrt';
			view.update(last,today);
			body.hidden = false;
		}

		function stop() {
			generation++;
			clearTimeout(timer);
			clearTimeout(dailyTimer);
			view?.pause?.();
		}

		async function poll(token) {
			try {
				const result = await source.read();
				if (token !== generation) return;
				last = result;
				state.fwxVersion = result.fwxVersion;
				state.oaf = result.oaf;
				message.textContent = '';
				draw();
			}
			catch (err) {
				if (token !== generation) return;
				message.textContent = t('首页数据暂时不可用，正在重试','Dashboard unavailable. Retrying…');
			}
			if (token === generation) timer = setTimeout(()=>poll(token),3000);
		}

		async function daily(token) {
			const value = await fwxData.today().catch(()=>null);
			if (token !== generation) return;
			if (value != null) {
				today = value;
				draw();
			}
			dailyTimer = setTimeout(()=>daily(token),30000);
		}

		function start() {
			if (!active || !view) return;
			poll(generation);
			if (layout === 'style2') daily(generation);
		}

		function refresh() {
			stop();
			body.replaceChildren();
			body.dataset.layout = layout;
			body.hidden = !last;
			title.textContent = t('首页','Home');
			message.textContent = last ? '' : t('正在加载设备信息…','Loading device information…');
			view = fanchmwrt.mount(body,state,layout === 'style2',state.shortcuts.node);
			draw();
			start();
		}

		return {
			refresh,
			activate(value) {
				if (value === active) return;
				active = value;
				if (active) start();
				else stop();
			}
		};
	}
});
