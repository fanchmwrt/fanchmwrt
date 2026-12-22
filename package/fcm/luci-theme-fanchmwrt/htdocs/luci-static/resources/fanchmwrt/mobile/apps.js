'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.shared.panel as panel';

const {el,t,button,search,heading} = ui;

function tile(state,entry) {
	let timer, start, held = false;
	const node = button('tile',entry.label,ev => {
		if (!held || !ev.detail) state.open(entry);
	},state.shell.appGlyph(entry.app,'fm-glyph'),el('span','',entry.label));
	node.dataset.key = entry.id;
	const stop = () => { clearTimeout(timer); start = null; };
	function hold() {
		stop();
		if (held) return;
		held = true;
		state.shortcuts.actions(entry);
	}
	node.oncontextmenu = ev => { ev.preventDefault(); hold(); };
	node.onpointerdown = ev => {
		stop();
		held = false;
		if (!ev.isPrimary || ev.button !== 0) return;
		start = ev;
		timer = setTimeout(hold,530);
	};
	node.onpointermove = ev => {
		if (start && Math.hypot(ev.clientX-start.clientX,ev.clientY-start.clientY)>9) stop();
	};
	node.onpointerup = node.onpointercancel = node.onpointerleave = stop;
	return node;
}

return baseclass.extend({
	tile,
	mount(page,state,title) {
		let term = '', mode = 'basic';
		const header = el('div','system-head',el('h1','title',title));
		const groups = el('div','groups');
		const finder = search(t('搜索系统设置和应用','Search settings and apps'),value => {
			term = value;
			render();
			page.scrollTop = 0;
		});
		const input = finder.querySelector('input');
		input.onkeydown = ev => {
			if (!ev.isComposing && ev.key === 'Enter') groups.querySelector('.fm-tile')?.click();
		};
		page.append(header,finder,groups);

		function selectMode(value) {
			mode = value;
			input.value = term = '';
			page.scrollTop = 0;
			render();
		}

		const picker = panel.segments([
			['basic',t('普通模式','Normal mode')],['advanced',t('高级模式','Advanced mode')]
		],mode,selectMode);
		picker.setAttribute('role','group');
		picker.setAttribute('aria-label',t('系统菜单模式','System menu mode'));
		header.append(picker);

		function render() {
			const sections = [];
			for (const group of state.catalog.groups) {
				// The shared catalogue puts standalone routes from both modes in Other.
				const recommended = mode === 'basic' && group.id === 'other';
				const groupTitle = recommended ? t('推荐应用','Recommended apps') : group.title;
				const entries = group.apps.filter(e => {
					if (/^admin\/fwx/i.test(e.app.path) !== (mode === 'basic')) return false;
					return !term || [e.id,e.label,e.app.title,groupTitle]
						.join(' ').toLocaleLowerCase().includes(term);
				});
				if (!entries.length) continue;
				const grid = el('div','grid',entries.map(entry => tile(state,entry)));
				const card = el('section','card',heading(groupTitle,el('small','',entries.length)),grid);
				card.dataset.group = recommended ? 'recommended' : group.id;
				if (recommended) sections.unshift(card);
				else sections.push(card);
			}
			if (!state.shell.installed) sections.push(el('div','empty',state.shell.installed === null
				? t('无法加载系统菜单','Menu unavailable') : t('加载中…','Loading…')));
			else if (!sections.length) sections.push(el('div','empty',term
				? t('没有匹配的应用','No matching apps') : t('暂无可用菜单','No menus available')));
			groups.replaceChildren(...sections);
		}
		return {refresh:render};
	}
});
