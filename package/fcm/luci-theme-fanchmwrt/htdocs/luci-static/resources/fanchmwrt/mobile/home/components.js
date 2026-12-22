'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';

const {el,t,heading,row,icon,duration,bytes,percent,svg} = ui;
const memory = t('内存','Memory');
const connections = t('连接数','Connections');
const capacity = (used,total) => used == null || !total ? '—' : bytes(used)+' / '+bytes(total);
const temperature = temp => temp == null ? null : Math.round(temp)+' °C';
const version = d => [d.version,d.kernel && '('+d.kernel+')'].filter(Boolean).join(' ');
const level = (value,normal) => value >= 85 ? 'var(--hot)' : value >= 70 ? 'var(--warm)' : normal;

function card(id) {
	const node = el('section','card');
	node.dataset.section = id;
	return node;
}

function header(label,key,tool) {
	return heading([icon(key),label],tool);
}

function deviceCard(state,modern) {
	const node = card(modern ? 'hero' : 'system');
	node.classList.add(modern ? 'fm-hero' : 'fm-system');
	const entry = state.catalog.groups.flatMap(g=>g.apps).find(e=>e.id==='admin/status/overview');
	if (entry) {
		node.setAttribute('role','button');
		node.tabIndex = 0;
		node.onclick = () => state.open(entry);
		node.onkeydown = ev => {
			if (ev.key === 'Enter' || ev.key === ' ') {
				ev.preventDefault();
				node.click();
			}
		};
	}
	return node;
}

function speed(value) {
	const [number,unit] = (Number.isFinite(value) ? bytes(value) + '/s' : '—').split(' ');
	return el('b','rate',number,unit && el('small','',unit));
}

function hero(node,d) {
	const last = d.points.at(-1);
	const uptime = duration(d.uptime).split(' ').slice(0,/^zh/i.test(document.documentElement.lang) ? 4 : 2).join(' ');
	const stat = (key,title,value) => el('div','quick-stat',el('span','',icon(key),title),value);
	node.replaceChildren(el('div','identity',
		el('div','',el('strong','',d.hostname || '—'),el('span','',d.model || '—'),el('span','',d.version)),icon('system')),
		el('div','quick-stats',
			stat('download',t('下载','Download'),speed(last?.down)),
			stat('upload',t('上传','Upload'),speed(last?.up)),
			stat('health',t('运行','Uptime'),el('b','',uptime))));
}

function bar(pct,color) {
	const node = ui.meter(pct);
	node.firstChild.style.background = color;
	return node;
}

function usage(label,pct,detail,color) {
	return el('div','usage-line',el('div','usage-text',el('span','',label),
		el('small','',detail),el('b','',percent(pct))),bar(pct,color));
}

function metric(key,label,value,detail,color,pct) {
	const node = el('div','indicator',
		el('div','indicator-top',icon(key),label),el('b','',value ?? '—'),
		detail ? el('small','',detail) : null,pct == null ? null : bar(pct,color));
	node.style.setProperty('--tone',color);
	return node;
}

function resources(d) {
	return [
		metric('cpu','CPU',percent(d.cpu),temperature(d.temp),level(d.cpu,'var(--down)'),d.cpu),
		metric('memory',memory,percent(d.mem),capacity(d.used,d.total),level(d.mem,'var(--up)'),d.mem)
	];
}

function network(node,net) {
	const labels = [t('已联网','Connected'),t('未联网','Offline'),t('网线未连接','No cable'),t('PPPoE 失败','PPPoE failed')];
	const badge = net.internet == null ? null : el('span','badge',labels[net.internet]);
	if (badge && net.internet !== 0) badge.classList.add('fm-warning');
	node.replaceChildren(header(t('网络状态','Network status'),'internet',badge));
	if (net.wan != null) node.append(row('WAN',net.wan));
	node.append(row('LAN',net.lan),row(t('网关','Gateway'),net.gateway),row('DNS',net.dns));
}

function traffic(node,points) {
	const title = t('网络流量','Network traffic');
	const last = points.at(-1);
	const rate = (key,label,value) => el('span','speed',icon(key),label,speed(value));
	const graph = svg('svg',{viewBox:'0 0 320 86',preserveAspectRatio:'none','aria-hidden':'true'});
	const peak = Math.max(1024,...points.map(p => Math.max(p.down,p.up)));
	for (const y of [6,32,58,84])
		graph.append(svg('path',{d:'M0 '+y+'h320',stroke:'var(--edge)','stroke-dasharray':'3 3'}));
	if (points.length > 1) {
		for (const key of ['down','up']) {
			const color = 'var(--'+key+')';
			const line = 'M'+points.map((p,i)=>(320*i/(points.length-1)).toFixed(1)+' '+(84-76*p[key]/peak).toFixed(1)).join('L');
			graph.append(svg('path',{d:line+'V85H0Z',fill:color,opacity:'.10'}),
				svg('path',{d:line,fill:'none',stroke:color,'stroke-width':2,'stroke-linejoin':'round'}));
		}
	}
	node.replaceChildren(header(title,'traffic'),el('div','speeds',
		rate('download',t('下载','Down'),last?.down),rate('upload',t('上传','Up'),last?.up)),graph);
}

return baseclass.extend({memory,connections,capacity,temperature,version,level,card,header,
	deviceCard,hero,metric,usage,resources,network,traffic});
