'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.shared.charts as charts';
'require fanchmwrt.mobile.shared.network-data as net';
'require fanchmwrt.mobile.shared.panel as panel';

const {el,t,heading,bytes,search} = ui;
const trend = net.read('luci','getRealtimeStats',['mode']);
const entries = net.read('luci','getConntrackList');
const count = v => Number.isFinite(v) ? String(Math.round(v)) : '—';
const local = ip => ip === '::1' || /^127\./.test(ip);
const address = (ip,port) => !port ? ip : (ip.includes(':') ? '['+ip+']' : ip)+':'+port;

function create({body}) {
	const graph = el('div'), list = el('div','connections'), total = el('small');
	let term = '', rows;
	const filter = search(t('搜索协议、地址或端口','Search protocol, address or port'),value=>{ term = value; render(); });
	const card = el('section','card',heading(t('活动连接','Active connections'),total),filter,list);
	function render() {
		if (!rows) { total.textContent = ''; list.replaceChildren(panel.unavailable()); return; }
		const matches = rows.filter(r=>!term || r.key.includes(term));
		total.textContent = matches.length > 80 ? '80 / '+matches.length : matches.length;
		list.replaceChildren(...matches.slice(0,80).map(({src,dst,r})=>el('div','connection',
			el('div','heading',el('b','',r.layer4?.toUpperCase(),' · ',r.layer3?.toUpperCase()),
				el('small','',bytes(+r.bytes),' · ',r.packets,t(' 包',' packets'))),
			el('div','',src),el('div','', '→ ',dst))));
		if (!matches.length) list.append(panel.empty());
	}
	return {
		live:true,
		read:()=>Promise.all([trend('conntrack').catch(()=>null),entries().catch(()=>null)]),
		draw([history,data]) {
			if (graph.parentNode !== body) body.replaceChildren(graph,card);
			const points = panel.list(history?.result ?? history).slice(-60);
			const series = [2,1,3].map(i=>points.map(row=>+row[i]));
			const labels = ['TCP','UDP',t('其他','Other')];
			graph.replaceChildren(el('section','card',heading(t('连接趋势','Connection trend')),
				charts.metrics(labels,series.map(v=>v.at(-1)),count),history ? charts.lines(series,count) : panel.unavailable()),
				charts.summary(labels,series,count));
			rows = data && panel.list(data.result ?? data).filter(r=>r.src && r.dst && !(local(r.src) && local(r.dst)))
				.sort((a,b)=>b.bytes-a.bytes).map(r=>{
					const src = address(r.src,r.sport), dst = address(r.dst,r.dport);
					return {src,dst,r,key:[src,dst,r.layer3,r.layer4].join(' ').toLowerCase()};
				});
			render();
		}
	};
}

return baseclass.extend({label:t('连接','Connections'),create});
