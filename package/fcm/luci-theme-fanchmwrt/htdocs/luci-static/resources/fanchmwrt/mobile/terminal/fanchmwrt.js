'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.shared.fwx as fwx';
'require fanchmwrt.mobile.shared.panel as panel';
'require fanchmwrt.mobile.terminal.cards as cards';
'require fanchmwrt.mobile.terminal.details as details';
'require fanchmwrt.mobile.terminal.activity as activity';
'require fanchmwrt.mobile.terminal.charts as clientCharts';

const {el,t,row,heading,button,icon} = ui;
const {flag,list,badge} = panel;
const {request} = fwx;
const {elapsed} = details;
const nickname = t('昵称','Nickname');

const systems = new Map([
	['android','Android'], ['ios','iOS'], ['windows','Windows'],
	['macos','macOS'], ['chromeos','ChromeOS'], ['linux','Linux']
]);

function identity_value(value) {
	const text = typeof value === 'string' ? value.trim() : '';
	return /^(unknown|--|-)$/i.test(text) ? '' : text;
}

async function read() {
	const [data,blocked] = await Promise.all([request('get_all_users',{flag:3}),request('get_mac_blacklist').catch(()=>null)]);
	const blacklist = Array.isArray(blocked?.list) ? new Set(blocked.list.map(v=>String(v.mac || v).toUpperCase())) : null;
	return list(data.list).filter(v=>v.mac).map(v=>{
		const mac = v.mac.toUpperCase();
		const online = flag(v.online), active = flag(v.active), wifi = flag(v.is_wireless);
		const status = ()=>{
			const node = badge(active ? t('活跃','Active') : online ? t('在线','Online') : t('离线','Offline'),online || active);
			node.dataset.state = active ? 'active' : online ? 'online' : 'offline';
			return node;
		};
		const key = v.pc_status_key || v.pc_status;
		const policy = key === 'mac_blocked' || key === 'app_limited' ? key : 'unlimited';
		const applist = list(v.applist).filter(a=>a?.name).map(a=>({...a,name:String(a.name).trim()})).filter(a=>a.name);
		const appIds = new Map();
		for (const app of applist) {
			const id = fwx.appId(app);
			if (id && !appIds.has(app.name)) appIds.set(app.name,id);
		}
		const name = String(v.nickname || '').trim() || String(v.hostname || '').trim() || mac;
		const brand = identity_value(v.brand), model = identity_value(v.model), system = identity_value(v.os);
		const os = systems.get(system.toLowerCase()) || system;
		return {...v,mac,brand,model,os,wifi,online,active,policy,status,applist,appIds,blocked:blacklist?.has(mac),name};
	});
}

function summary(users) {
	return [t('共 '+users.length+' 台终端',users.length+' clients'),t('在线','Online')+' '+users.filter(u=>u.online).length,
		t('活跃','Active')+' '+users.filter(u=>u.active).length].join(' · ');
}

function edit(view,u,reload,draw) {
	const input = el('input','field');
	input.value = u.nickname || '';
	input.setAttribute('aria-label',nickname);
	const hint = el('small','');
	const cancel = button('link',t('取消','Cancel'),draw);
	const save = button('link',t('保存','Save'),async()=>{
		const value = input.value.trim();
		if (/[\s'"]/.test(value) || value.length > 32) {
			hint.textContent = t('昵称最多 32 个字符，不能包含空格或引号','Use up to 32 characters without spaces or quotes');
			return;
		}
		save.disabled = cancel.disabled = true;
		try {
			await request('set_nickname',{mac:u.mac,nickname:value});
			u.nickname = value;
			u.name = value || u.hostname || u.mac;
			view.rename(u.name);
			reload();
			if (view.box.open && input.isConnected) draw();
		}
		catch (_) {
			hint.textContent = t('保存失败，请检查权限','Save failed. Check permissions.');
			save.disabled = cancel.disabled = false;
		}
	});
	view.content.replaceChildren(el('section','card',heading(t('修改昵称','Edit nickname')),el('div','filter',input,cancel,save),hint));
	input.focus();
}

function basic(view,u,write,reload) {
	const draw = ()=>basic(view,u,write,reload);
	const editBtn = write ? button('link',t('修改昵称','Edit nickname'),()=>edit(view,u,reload,draw),
		el('span','',u.nickname || '—'),icon('edit')) : u.nickname;
	const info = el('section','card',heading(t('基本信息','Information')),row(nickname,editBtn),
		u.hostname ? row(t('主机名','Host name'),u.hostname) : null,
		u.os ? row(t('系统类型','Operating system'),u.os) : null,
		u.model ? row(t('型号','Device model'),u.model) : null,
		row('MAC',u.mac),row('IP',u.ip),
		u.ipv6 ? row('IPv6',u.ipv6) : null,row(t('接入方式','Connection'),u.wifi ? t('无线','Wireless') : t('有线','Wired')),
		u.band ? row(t('频段','Band'),String(u.band).toUpperCase()) : null,
		u.rssi != null ? row(t('信号','Signal'),u.rssi+' dBm') : null,
		row(t('管控权限','Access'),activity.permission(u.policy)));
	view.content.replaceChildren(info);
	if (u.today_up_bytes > 0 || u.today_down_bytes > 0 || u.today_active_time > 0)
		view.content.append(el('section','card',heading(t('今日数据','Today')),
			clientCharts.totals(+u.today_up_bytes,+u.today_down_bytes,true),
			u.today_active_time > 0 ? row(t('活跃时间','Active time'),elapsed(u.today_active_time)) : null));
}

async function show(state,u,reload,history) {
	const view = details.open(state,u);
	const {box,content} = view;
	const items = [['basic',t('基本信息','Info')],['rules',t('管控规则','Rules')],['apps',t('App 统计','Apps')],
		['traffic',t('今日流量','Today')],['top',t('常用 App','Top apps')],
		...(history ? [['history',t('历史统计','History')]] : []),['records',t('应用记录','Records')]];
	const load = activity.create(u,state);
	let selected = 'basic', write = false, serial = 0;
	async function choose(key) {
		selected = key;
		const token = ++serial;
		content.scrollTop = 0;
		if (key === 'basic') return basic(view,u,write,reload);
		content.replaceChildren(panel.empty(t('加载中…','Loading…')));
		try {
			const result = await load(key);
			if (token === serial && box.open) content.replaceChildren(result);
		}
		catch (_) {
			if (token === serial && box.open)
				content.replaceChildren(panel.unavailable(),button('more',t('重试','Retry'),()=>choose(key)));
		}
	}
	box.insertBefore(panel.segments(items,selected,choose),content);
	choose(selected);
	write = details.validMac(u.mac) && await details.allowed('fwx','common');
	if (!write || !box.open) return;
	if (selected === 'basic') basic(view,u,write,reload);
	if (u.blocked == null) return;
	const label = u.blocked ? t('移出黑名单','Remove from blacklist') : t('加入黑名单','Add to blacklist');
	details.action(view,state,label,u,()=>u.blocked ? request('del_mac_blacklist',{mac:u.mac}) :
		request('add_mac_blacklist',{mac_list:[u.mac]}),reload);
}

function sections(state,history) {
	return {clients:{create({body,reload}) {
		return {live:true,read,draw:details.clients(body,u=>show(state,u,reload,history),summary,cards.render.bind(null,state))};
	}}};
}

return baseclass.extend({sections});
