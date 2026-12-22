'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.shared.fwx as fwx';
'require fanchmwrt.mobile.home.components as home';

const {el,t,icon,row,button,duration,bytes} = ui;
const {card,header,capacity,level} = home;

function details(state,app) {
	const list = el('div','detail');
	for (const c of app.connections) {
		const dest = String(c.dst_ip || '');
		const host = c.dst_port && dest.includes(':') ? '['+dest+']' : dest;
		const fields = [
			[t('用户','Client'),c.nickname || c.hostname || c.src_ip || c.mac || '—'],
			[t('时间','Time'),c.timestamp > 0 ? new Date(c.timestamp*1000).toLocaleString() : null],
			[t('源 IP','Source IP'),c.src_ip],
			[t('目标 IP','Destination'),host && (c.dst_port ? host+':'+c.dst_port : host)],
			[t('协议','Protocol'),c.protocol],[t('源端口','Source port'),c.src_port],[t('域名','Domain'),c.domain]
		];
		list.append(el('div','connection',fields.filter(([,value])=>value).map(([label,value])=>row(label,value))));
	}
	state.showSheet(app.name,[],list);
}

function activeApps(state,modern) {
	const node = card('active');
	const label = t('活跃应用','Active apps');
	const count = el('small');
	const strip = el('div','favorites');
	node.append(header(label,'apps',modern ? null : count),strip);
	let apps, signature;
	function update(d) {
		apps = modern ? d.apps.slice(0,8) : d.apps;
		node.hidden = !apps.length;
		count.textContent = apps.length+t(' 个',' apps');
		const key = JSON.stringify([d.oaf,apps.map(a=>[a.id,a.name])]);
		if (signature === key) return;
		signature = key;
		const left = strip.scrollLeft;
		strip.replaceChildren(...apps.map((app,i) => button('tile',app.name,()=>details(state,apps[i]),
			fwx.glyph(state.shell,app,d.oaf),el('span','',app.name))));
		strip.scrollLeft = left;
	}
	return {node,update};
}

function recentUrls(modern) {
	const node = card('urls');
	const rows = el('div','url-list');
	node.append(header(t('活跃网址','Active websites'),'internet'),rows);
	const history = [], queue = [];
	let timer, initialized = false;
	function paint(animate) {
		const visible = history.slice(modern ? -6 : -10);
		const entries = visible.map(item=>row(item.user,item.url));
		if (animate) entries.at(-1)?.classList.add('fm-arrival');
		rows.replaceChildren(...entries);
		if (!entries.length) rows.append(el('div','empty',t('暂无活跃网址','No active websites')));
	}
	function append() {
		history.push(queue.shift());
		if (history.length > 10) history.shift();
		paint(true);
		timer = queue.length ? setTimeout(append,500) : null;
	}
	function update(items) {
		const seen = new Set([...history,...queue].map(u=>u.key));
		for (const item of items) {
			if (seen.has(item.key)) continue;
			seen.add(item.key);
			(initialized ? queue : history).push(item);
		}
		if (!initialized) {
			initialized = true;
			paint(false);
		}
		if (queue.length > 10) queue.splice(0,queue.length-10);
		if (queue.length && !timer) append();
	}
	function pause() {
		clearTimeout(timer);
		timer = null;
		queue.length = 0;
	}
	return {node,update,pause};
}

return baseclass.extend({
	mount(root,state,modern,shortcuts) {
		const device = home.deviceCard(state,modern);
		const metrics = el('div','indicators');
		const active = activeApps(state,modern), urls = recentUrls(modern);
		const network = card('network'), traffic = card('traffic');
		root.append(device,...(modern ? [metrics,active.node,shortcuts] : [active.node,traffic]),network,urls.node);
		function update(d,today) {
			if (modern) {
				home.hero(device,d);
				metrics.replaceChildren(...home.resources(d),
					home.metric('clients',t('在线终端','Online clients'),d.clients,null,'var(--cyan)'),
					home.metric('traffic',t('今日流量','Today’s traffic'),bytes(today),null,'var(--violet)'));
			}
			else {
				device.replaceChildren(header(t('系统概览','System overview'),'system',el('span','badge',duration(d.uptime))),
					row(t('主机名','Hostname'),d.hostname),row(t('版本信息','Version'),home.version(d)),
					row(home.connections,String(d.count ?? '—')));
				if (d.temp != null) device.append(row(t('CPU 温度','CPU temperature'),home.temperature(d.temp)));
				device.append(home.usage('CPU',d.cpu,'',level(d.cpu,'var(--down)')),
					home.usage(home.memory,d.mem,capacity(d.used,d.total),level(d.mem,'var(--up)')));
				home.traffic(traffic,d.points);
			}
			active.update(d);
			home.network(network,d.net);
			urls.update(d.urls);
		}
		return {update,pause:urls.pause};
	}
});
