'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.shared.fwx as fwx';
'require fanchmwrt.mobile.terminal.details as details';
'require fanchmwrt.mobile.terminal.activity as activity';

const {el,t,button} = ui;
const bands = new Map([['2','2.4G'],['2.4','2.4G'],['5','5G'],['6','6G'],['60','60G']]);

function policy(state,user) {
	if (user.policy === 'unlimited') return null;
	const title = t('权限详情','Permission details');
	const text = activity.permission(user.policy);
	const badge = button('client-policy',title+' · '+text,()=>{
		const view = state.detail(title);
		const label = el('span','client-policy',text);
		label.dataset.policy = user.policy;
		view.content.append(el('div','policy-detail',label,el('small','',user.mac)));
	},text);
	badge.dataset.policy = user.policy;
	return badge;
}

function header(state,user,open) {
	const band = bands.get(String(user.band || '').trim().toLowerCase().replace(/\s*g(hz)?$/,''));
	const name = button('terminal',user.name,()=>open(user),el('b','',user.name),
		band ? el('span','band',band) : null);
	return el('div','fwx-identity',details.avatar(user),
		el('div','fwx-name',el('div','fwx-title',name,policy(state,user),user.status()),
			el('small','',user.ip || '--')));
}

function rates(user) {
	const rate = (arrow,value)=>el('span','',el('b','',arrow),fwx.formatBytes(+value || 0)+'/s');
	return el('div','fwx-rates',rate('↑',user.up_rate),rate('↓',user.down_rate));
}

function today(user) {
	const bytes = (+user.today_up_bytes || 0)+(+user.today_down_bytes || 0);
	if (!bytes && !(user.today_active_time > 0)) return null;
	return el('div','fwx-usage',el('span','',fwx.formatBytes(bytes)),
		user.today_active_time > 0 ? el('span','',details.elapsed(user.today_active_time,true)) : null);
}

function icons(state,user,previous) {
	const current = String(user.app || '').trim();
	const apps = user.applist.filter(a=>a.name !== current).slice(0,current ? 4 : 5);
	if (current) apps.unshift({name:current,id:user.appIds.get(current) || fwx.appId({appid:user.appid,app_id:user.app_id})});
	if (!apps.length) return null;

	// Keep loaded images and their fallbacks between live updates.
	const key = JSON.stringify([state.oaf,current,apps.map(a=>[a.name,fwx.appId(a) || user.appIds.get(a.name)])]);
	const strip = previous?.querySelector('.fm-client-apps');
	if (strip?.dataset.icons === key) return strip;
	const result = el('div','client-apps');
	result.dataset.icons = key;
	for (const app of apps) {
		const id = fwx.appId(app) || user.appIds.get(app.name);
		const node = el('span','client-app',fwx.glyph(state.shell,{name:app.name,id},state.oaf));
		const active = app.name === current;
		node.dataset.active = active;
		node.title = active ? t('当前应用 · ','Current app · ')+app.name : app.name;
		node.setAttribute('role','img');
		node.setAttribute('aria-label',node.title);
		result.append(node);
	}
	return result;
}

function render(state,user,open,previous) {
	const card = el('article','fwx-card',header(state,user,open));
	const usage = today(user);
	if (user.online) card.append(el('div','fwx-line',rates(user),usage));

	const strip = icons(state,user,previous);
	if (strip) {
		const url = user.url ? el('small','client-url',user.url) : null;
		if (!user.online && usage) {
			card.append(el('div','fwx-line',strip,usage));
			if (url) card.append(url);
		}
		else card.append(el('div','fwx-line',strip,url));
	}
	return card;
}

return baseclass.extend({render});
