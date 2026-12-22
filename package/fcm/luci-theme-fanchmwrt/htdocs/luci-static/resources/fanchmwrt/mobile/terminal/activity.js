'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.shared.panel as panel';
'require fanchmwrt.mobile.shared.fwx as fwx';
'require fanchmwrt.mobile.terminal.details as details';
'require fanchmwrt.mobile.terminal.charts as charts';

const {el,t,heading,button,row,meter} = ui;
const {list,flag,empty} = panel;
const {elapsed,palette} = details;
const {request} = fwx;
const permission = key=>key === 'mac_blocked' ? t('禁止联网','Blocked') : key === 'app_limited' ?
	t('应用受限','App restrictions') : t('畅通','Unrestricted');

function rules(data) {
	const group = el('div');
	if (flag(data.af_whitelist)) group.append(el('div','client-hint',t('该终端已加入应用过滤白名单','This device is exempt from app filtering')));
	if (flag(data.mf_whitelist)) group.append(el('div','client-hint',t('该终端已加入 MAC 白名单','This device is on the MAC allowlist')));
	const card = el('section','card');
	for (const rule of list(data.list)) {
		const status = rule.today_status || {};
		const conditions = [rule.match_type,...list(rule.categories).map(c=>c.name)].filter(Boolean).join(' · ');
		const policy = el('span','client-policy',permission(rule.permission_key));
		policy.dataset.policy = rule.permission_key || 'unlimited';
		const progress = status.progress == null ? null : meter(+status.progress*100);
		if (progress) progress.dataset.exceeded = flag(status.exceeded);
		card.append(el('div','client-rule',el('div','rule-title',el('b','',rule.module),
			el('small','',rule.rule_name || rule.rule_id),policy),
			row(t('匹配条件','Condition'),conditions),row(t('今日状态','Today'),status.text || rule.status_text),progress));
	}
	if (card.childElementCount) group.append(card);
	return group.childElementCount ? group : empty(t('暂无管控规则','No rules'));
}

function topApps(appIcon,rows) {
	const card = el('section','card',heading(t('常用 App','Top apps')));
	for (const hour of rows) {
		const apps = list(hour.apps ?? hour.top_apps).filter(a=>a.name);
		if (!apps.length) continue;
		const times = apps.map(a=>Math.max(0,+(a.t ?? a.time ?? a.seconds) || 0));
		const peak = Math.max(1,...times);
		card.append(el('div','app-hour',el('small','',hour.hour+':00'),apps.map((app,i)=>
			el('div','app-rank',appIcon(app),el('span','',app.name),
				charts.track([times[i]],peak,[palette[i%palette.length]]),el('small','',elapsed(times[i]))))));
	}
	return card.childElementCount > 1 ? card : empty(t('暂无常用应用','No top apps'));
}

function timestamp(seconds) {
	if (!(seconds > 0)) return '—';
	const date = new Date(seconds*1000);
	const pad = n=>String(n).padStart(2,'0');
	return pad(date.getMonth()+1)+'-'+pad(date.getDate())+' '+pad(date.getHours())+':'+pad(date.getMinutes());
}

async function records(mac,appIcon) {
	const items = el('section','card');
	let page = 0;
	const more = button('more',t('加载更多','Load more'),async()=>{
		more.disabled = true;
		try { await next(); }
		catch (_) { more.textContent = t('重试','Retry'); }
		more.disabled = false;
	});
	async function next() {
		const data = await request('dev_visit_list',{mac,page:page+1,page_size:20});
		const batch = list(data.list);
		page++;
		for (const r of batch) {
			const dot = flag(r.online) ? el('i','active-dot') : null;
			if (dot) {
				dot.setAttribute('role','img');
				dot.setAttribute('aria-label',t('在线','Online'));
			}
			items.append(el('div','app-record',appIcon(r),el('div','',el('b','',r.name || '—'),
				el('small','',timestamp(r.ft ?? r.first_time),' · ',elapsed(r.tt ?? r.time))),dot));
		}
		more.textContent = t('加载更多','Load more');
		more.hidden = batch.length < 20 || page*20 >= (data.total_num ?? data.total ?? Infinity);
	}
	await next();
	if (!items.childElementCount) return empty(t('暂无应用记录','No app records'));
	items.prepend(heading(t('应用记录','App records')));
	return el('div','',items,more);
}

function create(user,state) {
	const {mac,appIds} = user;
	function appIcon(app) {
		const name = String(app.name || '?').trim();
		const id = fwx.appId(app) || appIds.get(name);
		return fwx.glyph(state.shell,{id,name},state.oaf);
	}
	let hours;
	return async key=>{
		if (key === 'rules') return rules(await request('get_user_parental_control_rules',{mac}));
		if (key === 'apps') return charts.appStats((await request('dev_visit_time',{mac})).list);
		if (key === 'history') return charts.history(mac);
		if (key === 'records') return records(mac,appIcon);
		if (!hours) hours = list((await request('get_hourly_top_apps',{mac})).hourly_stats);
		return key === 'traffic' ? charts.hourly(hours) : topApps(appIcon,hours);
	};
}

return baseclass.extend({permission,create});
