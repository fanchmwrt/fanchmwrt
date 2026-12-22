'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.apps as apps';

const {t,el,button,icon,heading} = ui;
const limit = 8;
const label = t('快捷功能','Quick actions');

return baseclass.extend({
	create(state) {
		const key = 'fanchmwrt.mobile.shortcuts.fanchmwrt.' + state.shell.user;
		let selected, entries = new Map();
		const strip = el('div','favorites');
		const node = el('section','card',heading(label,button('edit',t('编辑快捷功能','Edit shortcuts'),edit,
			icon('edit'),t('编辑','Edit'))),strip);
		node.dataset.section = 'shortcuts';

		function display() {
			const left = strip.scrollLeft;
			strip.replaceChildren(...selected.map(id=>apps.tile(state,entries.get(id))));
			if (!selected.length) strip.append(el('span','empty',t('暂未选择快捷功能','No shortcuts selected')));
			strip.scrollLeft = left;
		}

		function refresh() {
			entries = new Map(state.catalog.groups.flatMap(g=>g.apps.map(e=>[e.id,e])));
			let saved;
			try { saved = JSON.parse(localStorage.getItem(key)); }
			catch (_) {}
			// Use only the current user's LuCI menu, including its order and permissions.
			const ids = Array.isArray(saved) ? new Set(saved) : entries.keys();
			selected = [...ids].filter(id=>entries.has(id)).slice(0,limit);
			display();
		}

		function save(ids) {
			selected = ids.filter(id=>entries.has(id)).slice(0,limit);
			try { localStorage.setItem(key,JSON.stringify(selected)); }
			catch (_) { state.notice(t('仅本次访问生效','Changed for this visit only')); }
			display();
		}

		function edit() {
			const draft = selected.slice();
			const status = el('div','edit-status');
			status.setAttribute('role','status');
			const options = el('div','edit-list');
			function update() {
				status.textContent = t('按选择顺序排列','In selection order')+' · '+draft.length+' / '+limit;
				for (const item of options.querySelectorAll('button')) {
					const index = draft.indexOf(item.dataset.key);
					item.setAttribute('aria-pressed',String(index >= 0));
					item.lastChild.textContent = index >= 0 ? index+1 : '+';
				}
			}
			for (const entry of entries.values()) {
				const item = button('option',entry.label,()=>{
					const pos = draft.indexOf(entry.id);
					if (pos >= 0) draft.splice(pos,1);
					else if (draft.length < limit) draft.push(entry.id);
					else {
						status.textContent = t('最多选择 8 个，请先取消一项','Remove a shortcut first (limit 8)');
						return;
					}
					update();
				},state.shell.appGlyph(entry.app,'fm-glyph'),el('span','',entry.label,el('small','',entry.category)),el('b'));
				item.dataset.key = entry.id;
				options.append(item);
			}
			update();
			state.showSheet(t('选择快捷功能','Choose shortcuts'),[[t('保存','Save'),()=>save(draft)]],el('div','editor',status,options));
		}

		function actions(entry) {
			const index = selected.indexOf(entry.id);
			const items = [];
			function move(to) {
				const ids = selected.slice();
				ids.splice(index,1);
				ids.splice(to,0,entry.id);
				save(ids);
			}
			if (index >= 0) {
				if (index > 0) items.push([t('移到首位','Move to first'),()=>move(0)],[t('向前移动','Move earlier'),()=>move(index-1)]);
				if (index+1 < selected.length) items.push([t('向后移动','Move later'),()=>move(index+1)]);
				items.push([t('移出快捷功能','Remove shortcut'),()=>save(selected.filter(id=>id!==entry.id))]);
			}
			else if (selected.length < limit)
				items.push([t('添加到快捷功能','Add shortcut'),()=>save([entry.id,...selected])]);
			items.push([t('编辑快捷功能','Edit shortcuts'),edit]);
			state.showSheet(entry.label,items);
		}
		return {node,refresh,actions};
	}
});
