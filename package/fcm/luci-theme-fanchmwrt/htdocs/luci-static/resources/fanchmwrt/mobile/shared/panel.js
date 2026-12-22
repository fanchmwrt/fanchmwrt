'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.shared.fwx as fwx';

const {el,t,button,icon} = ui;
const empty = (label = t('暂无数据','No data')) => el('div','empty',label);
const unavailable = () => empty(t('暂时无法获取数据，请刷新重试','Data unavailable. Refresh to retry.'));
const flag = value => value === true || value === 1 || value === '1' || value === 'true';
const list = value => Array.isArray(value) ? value : [];
const badge = (label,up) => {
	const node = el('span','badge',label);
	node.dataset.up = !!up;
	return node;
};

function segments(items,current,choose) {
	const bar = el('div','segments');
	for (const [id,title] of items) {
		const tab = button('segment',title,() => {
			if (tab.getAttribute('aria-pressed') === 'true') return;
			for (const other of bar.children) other.setAttribute('aria-pressed',String(other === tab));
			tab.scrollIntoView({inline:'nearest',block:'nearest'});
			choose(id);
		});
		tab.dataset.section = id;
		tab.setAttribute('aria-pressed',String(id === current));
		bar.append(tab);
	}
	return bar;
}

function mount(page,state,title,buildSections,checkHistory = false) {
	let active = false, sections, selected, section, timer, generation = 0;
	const refresh = button('reload',t('刷新','Refresh'),reload,icon('refresh'));
	const tabs = el('div'), controls = el('div'), message = el('div','feedback'), body = el('div','content');
	message.setAttribute('role','status');
	page.append(el('div','pagehead',el('strong','',title),refresh),tabs,controls,message,body);

	function stop() {
		clearTimeout(timer);
		generation++;
	}

	async function reload() {
		if (!active) return;
		stop();
		const token = generation;
		refresh.disabled = true;
		if (!body.childElementCount) message.textContent = t('加载中…','Loading…');
		try {
			if (!sections) {
				const history = checkHistory && await fwx.historyAvailable(state.fwxVersion).catch(()=>false);
				if (token !== generation) return;
				sections = buildSections(state,history);
				const items = Object.entries(sections).map(([id,s]) => [id,s.label]);
				selected = items[0][0];
				tabs.replaceChildren(...(items.length > 1 ? [segments(items,selected,choose)] : []));
			}
			if (!section) {
				section = sections[selected].create({state,body,reload});
				controls.replaceChildren(...(section.controls || []));
			}
			const result = await section.read();
			if (token !== generation) return;
			message.textContent = '';
			section.draw(result);
		}
		catch (e) {
			if (token !== generation) return;
			if (!body.childElementCount || !section?.live) body.replaceChildren(unavailable());
			message.textContent = section?.live ? t('刷新失败，正在重试','Refresh failed. Retrying…') : '';
		}
		if (token !== generation) return;
		refresh.disabled = false;
		if (section?.live) timer = setTimeout(reload,3000);
	}

	function choose(id) {
		selected = id;
		section = null;
		page.scrollTop = 0;
		body.replaceChildren();
		controls.replaceChildren();
		reload();
	}

	return {
		activate(value) {
			if (active === value) return;
			stop();
			active = value;
			if (active) reload();
		}
	};
}

return baseclass.extend({mount,segments,empty,unavailable,badge,flag,list});
