'use strict';
'require baseclass';
'require fanchmwrt.mobile.shared.fwx as fwx';

const fetchData = fwx.request;
const list = value => Array.isArray(value) ? value : Array.isArray(value?.list) ? value.list : [];
const text = value => String(value ?? '').trim();
const missing = value => !text(value) || value === '--';

function num(value) {
	return value != null && String(value).trim() !== '' && Number.isFinite(+value) ? +value : null;
}

function prefix(mask) {
	const raw = String(mask ?? '').replace(/^\//,'');
	if (/^\d+$/.test(raw) && +raw <= 32) return +raw;
	const parts = raw.split('.');
	if (parts.length !== 4 || !parts.every(p => /^\d+$/.test(p) && +p <= 255)) return null;
	const bits = parts.map(p => (+p).toString(2).padStart(8,'0')).join('');
	return /^1*0*$/.test(bits) ? bits.replace(/0+$/,'').length : null;
}

function address(ip,mask) {
	const bits = prefix(mask);
	if (!ip || ip === '--') return '—';
	return bits == null || ip.includes('/') ? ip : ip + '/' + bits;
}

function dns(value) {
	return (Array.isArray(value) ? value.filter(Boolean).slice(0,2).join(', ') : value) || '—';
}

function version(s) {
	const base = s.openwrt_version === 'SNAPSHOT' && s.release_date ? 's'+s.release_date : s.openwrt_version;
	const name = [base,s.fwx_version].filter(Boolean).join('-');
	return name && name + ({1:'_alpha',2:'_beta'}[s.release_type] || '');
}

function aggregate(rows) {
	const groups = new Map();
	for (const item of rows) {
		const name = text(item.name), id = text(item.id);
		if (!name) continue;
		if (!groups.has(id || name)) groups.set(id || name,{id,name,connections:[]});
		groups.get(id || name).connections.push(item);
	}
	return Array.from(groups.values());
}

function recent(raw,apps) {
	const feed = Object.hasOwn(raw,'active_host');
	const entries = [];
	const seen = new Set();
	for (const item of feed ? list(raw.active_host) : apps) {
		// Show only the host, never paths or query strings from browsing activity.
		const rawUrl = text(feed ? item.url || item.host : item.domain || item.uri);
		const url = rawUrl.match(/^(?:https?:\/\/)?[^/?#]+/i)?.[0] || '';
		if (!url || (!feed && seen.has(url))) continue;
		seen.add(url);
		const mac = text(item.mac);
		const user = text(item.nickname || item.hostname || (feed && item.name) || mac) || '—';
		entries.push({key:JSON.stringify([mac,url,item.timestamp]),url,
			user:/^([\da-f]{2}[:-]){5}[\da-f]{2}$/i.test(user) ? user.slice(-8).replaceAll('-',':') : user});
		if (entries.length === 8) break;
	}
	return entries;
}

async function today() {
	const result = await fetchData('get_global_traffic_stats');
	if (!Array.isArray(result.hourly_traffic)) return null;
	const hours = new Map();
	for (const {hour,traffic} of result.hourly_traffic) {
		if (+hour >= 0 && +hour < 24 && traffic)
			hours.set(+hour,(num(traffic.up_bytes) || 0)+(num(traffic.down_bytes) || 0));
	}
	return Array.from(hours.values()).reduce((a,b) => a+b,0);
}

function create() {
	let cachedMode, cachedLan, next = 0;
	async function network(raw,oaf) {
		const net = raw.network_status || {};
		const wan = net.wan || {}, lan = net.lan || {};
		const refresh = Date.now() >= next;
		if (refresh) {
			next = Date.now()+30000;
			cachedMode = null;
			cachedLan = null;
		}
		if (net.work_mode == null && raw.work_mode == null && cachedMode == null)
			cachedMode = await fetchData('get_work_mode').then(v => v.work_mode).catch(() => -1);
		const bypass = +(net.work_mode ?? raw.work_mode ?? cachedMode) === 1;
		if (bypass && !cachedLan && [lan.ip,lan.mask ?? lan.netmask,lan.gateway,lan.dns].some(missing))
			cachedLan = await fetchData('get_lan_info').catch(() => ({}));
		const cfg = bypass ? cachedLan || {} : {};
		const upstream = bypass ? lan : wan;
		const internet = num(net.internet);
		return {
			wan:bypass ? null : address(wan.ip,wan.mask ?? wan.netmask),
			lan:address(missing(lan.ip) ? cfg.ipaddr : lan.ip, missing(lan.mask ?? lan.netmask) ? cfg.netmask : lan.mask ?? lan.netmask),
			gateway:missing(upstream.gateway) ? cfg.gateway : upstream.gateway,
			dns:dns(missing(upstream.dns) ? [cfg.dns1,cfg.dns2] : upstream.dns),
			internet:!bypass && !oaf && [0,1,2,3].includes(internet) ? internet : null
		};
	}
	return {
		async read() {
			const raw = await fetchData('get_dashboard_common');
			const s = raw.system_status;
			if (!s || !Object.keys(s).length) throw new Error('Missing FWX system data');
			const oaf = ['1','true'].includes(text(s.oaf ?? raw.oaf));
			const iface = Array.isArray(raw.interface_traffic) ? raw.interface_traffic[0] : raw.interface_traffic;
			const apps = list(raw.active_app);
			const total = num(s.total_mem), used = num(s.used_mem);
			return {
				hostname:s.hostname, model:/^x86[-_]64$/i.test(s.arch) && !missing(s.cpu_model_name) ? s.cpu_model_name : s.model,
				fwxVersion:s.fwx_version || raw.fwx_version,version:version(s),kernel:s.kernel_version,uptime:num(s.uptime),cpu:num(s.cpu) == null ? null : Math.max(0,Math.min(+s.cpu,100)),temp:num(s.cpu_temp),
				used:used == null ? null : used*1024,total:total ? total*1024 : null,
				mem:total > 0 && used != null ? Math.max(0,Math.min(100,Math.round(100*used/total))) : null,count:num(s.connections),clients:num(s.client_num),
				net:await network(raw,oaf),oaf,apps:aggregate(apps),urls:recent(raw,apps),
				points:list(iface?.traffic).slice(-60).map(p => ({down:num(p.down) || 0,up:num(p.up) || 0}))
			};
		}
	};
}

return baseclass.extend({create,today});
