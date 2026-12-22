'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.shared.panel as panel';
'require fanchmwrt.mobile.shared.fwx as fwx';
'require fanchmwrt.mobile.terminal.details as details';

const {el,t,button,heading,icon,svg} = ui;
const {list,flag,empty,segments} = panel;
const {elapsed} = details;
const {formatBytes} = fwx;
const trafficColors = ['var(--traffic-up)','var(--traffic-down)'];
const palette = [trafficColors[1],trafficColors[0],'#926fe8','#19abc4','#ed718c','#6097b9','#d79bcd','#d3ab43'];
const upload = t('上行流量','Upload'), download = t('下行流量','Download');
const positive = n=>Number.isFinite(+n) && n > 0 ? +n : 0;
const sum = numbers=>numbers.reduce((n,v)=>n+v,0);

function totals(sent,received,basic = false) {
	function box(label,value,color) {
		const item = el('div','',el('small','',label),el('b','',formatBytes(value)));
		item.style.setProperty('--tone',color);
		return item;
	}
	return el('div','client-totals',
		box(basic ? upload : t('今日总上行','Total upload'),sent,basic ? '#00c4cc' : trafficColors[0]),
		box(basic ? download : t('今日总下行','Total download'),received,basic ? '#4facfe' : trafficColors[1]));
}

// Clip one continuous stack so only the two outer ends are rounded.
function track(values,maximum,colors) {
	const bar = el('div','client-track');
	const total = sum(values);
	if (!total) return bar;
	const fill = el('span');
	fill.style.width = 100*total/maximum+'%';
	for (const [index,value] of values.entries()) {
		if (!value) continue;
		const piece = el('i');
		piece.style.flex = String(value/total);
		piece.style.background = colors[index % colors.length];
		fill.append(piece);
	}
	bar.append(fill);
	return bar;
}

function hourly(rows) {
	if (!rows.length) return empty(t('暂无流量数据','No traffic data'));
	const sent = rows.map(r=>positive(r.traffic?.up_bytes));
	const received = rows.map(r=>positive(r.traffic?.down_bytes));
	const maximum = Math.max(1,...sent,...received);
	return el('div','',el('section','card',totals(sum(sent),sum(received))),
		el('section','card',heading(t('今日流量（按小时）','Hourly traffic')),
			rows.map((r,i)=>{
				const bars = el('div','client-pair',track([sent[i]],maximum,[trafficColors[0]]),
					track([received[i]],maximum,[trafficColors[1]]));
				const value = upload+' '+formatBytes(sent[i])+' · '+download+' '+formatBytes(received[i]);
				bars.setAttribute('role','img');
				bars.setAttribute('aria-label',value);
				bars.title = value;
				return el('div','client-hour',el('span','',r.hour+':00'),bars,el('small','',formatBytes(received[i])));
			})));
}

function appStats(entries) {
	const apps = list(entries).filter(a=>a.name).map(a=>({name:String(a.name),time:positive(a.t ?? a.time ?? a.seconds)}))
		.sort((a,b)=>b.time-a.time || a.name.localeCompare(b.name));
	if (!apps.length) return empty();
	const total = sum(apps.map(a=>a.time));
	const multiple = apps.filter(a=>a.time).length > 1;
	const ring = svg('svg',{viewBox:'0 0 100 100','aria-hidden':'true'});
	const center = el('div','ring-center');
	center.setAttribute('aria-live','polite');
	const choices = el('div','app-shares');
	function choose(index) {
		const app = apps[index];
		center.replaceChildren(el('b','',app.name),el('strong','',app.share),el('small','',elapsed(app.time)));
		for (const [i,item] of Array.from(choices.children).entries())
			item.setAttribute('aria-pressed',String(index === i));
	}
	let offset = 0;
	if (!total) ring.append(svg('circle',{cx:50,cy:50,r:41,stroke:'var(--edge)'}));
	apps.forEach((app,i)=>{
		const color = details.palette[i] || 'hsl('+(i*137.508%360)+' 48% 56%)';
		const fraction = total ? app.time/total : 0;
		app.share = fraction > 0 && fraction < 0.01 ? '<1%' : Math.round(fraction*100)+'%';
		if (fraction) {
			const gap = multiple ? Math.min(0.065/(2*Math.PI),fraction*0.2) : 0;
			const arc = svg('circle',{cx:50,cy:50,r:41,stroke:color,pathLength:1,
				'stroke-dasharray':(fraction-gap)+' 1','stroke-dashoffset':-(offset+gap/2)});
			arc.onclick = ()=>choose(i);
			ring.append(arc);
			offset += fraction;
		}
		const choice = button('app-share',[app.name,elapsed(app.time),app.share].join(' · '),()=>choose(i),
			el('i'),el('span','',el('b','',app.name),el('small','',elapsed(app.time))),el('b','',app.share));
		choice.style.setProperty('--tone',color);
		choices.append(choice);
	});
	choose(0);
	return el('section','card',heading(t('App 统计','App statistics')),el('div','usage-ring',ring,center),choices);
}

const categories = {game:t('游戏','Games'),video:t('视频','Video'),chat:t('聊天','Chat'),shopping:t('购物','Shopping'),music:t('音乐','Music')};
function series(key,days) {
	if (key === 'traffic') return {
		labels:[upload,download],colors:trafficColors,format:formatBytes,
		values:days.map(day=>[positive(day.up_bytes),positive(day.down_bytes)])
	};
	if (key === 'time') return {
		labels:[t('上网时长','Active time'),t('在线时长','Online time')],colors:trafficColors,format:elapsed,
		values:days.map(day=>{
			const active = positive(day.active_seconds);
			// Active time is included in online time.
			return [active,Math.max(0,positive(day.online_seconds)-active)];
		})
	};
	if (key === 'categories') return {
		labels:Object.values(categories),colors:palette,format:elapsed,
		values:days.map(day=>Object.keys(categories).map(k=>positive(day.category_seconds?.[k])))
	};
	const apps = new Map();
	const byDay = days.map(day=>{
		const times = new Map();
		for (const app of list(day.top_apps)) {
			const id = String(app.appid ?? app.id ?? '') || app.name;
			const seconds = positive(app.seconds ?? app.time ?? app.t);
			if (!id || !seconds) continue;
			if (!apps.has(id)) apps.set(id,{label:app.name || id,total:0});
			apps.get(id).total += seconds;
			times.set(id,(times.get(id) || 0)+seconds);
		}
		return times;
	});
	const keys = [...apps.keys()].sort((a,b)=>apps.get(b).total-apps.get(a).total);
	return {labels:keys.map(id=>apps.get(id).label),colors:palette,format:elapsed,
		values:byDay.map(times=>keys.map(id=>times.get(id) || 0))};
}

function historyChart(key,days) {
	const {labels,colors,format,values} = series(key,days);
	const sums = values.map(sum);
	const maximum = Math.max(0,...sums);
	if (!maximum) return empty(t('暂无历史数据','No history'));
	const legend = el('div','client-legend',labels.map((label,i)=>{
		const chip = el('span','',label);
		chip.style.setProperty('--tone',colors[i%colors.length]);
		return chip;
	}));
	const rows = el('div','client-days');
	for (const [i,day] of days.entries()) {
		if (!sums[i]) continue;
		const date = String(day.date || '—');
		const graph = track(values[i],maximum,colors);
		const text = labels.map((label,j)=>values[i][j] ? label+' '+format(values[i][j]) : '').filter(Boolean).join(' · ');
		graph.setAttribute('role','img');
		graph.setAttribute('aria-label',text);
		graph.title = text;
		rows.append(el('div','client-day',el('span','',date.length >= 10 ? date.slice(5,10) : date),graph,el('span','',format(sums[i]))));
	}
	return el('div','',legend,rows);
}

async function history(mac) {
	const load = async()=>list((await fwx.request('get_user_daily_summary',{mac,days:30})).list)
		.filter(d=>d.available == null || flag(d.available));
	let days = await load(), selected = 'traffic';
	const tabs = [['traffic',t('每日流量','Daily traffic')],['time',t('上网与在线时长','Active and online time')],
		['categories',t('应用分类时长','App categories')],['apps',t('每日 Top 3 App','Daily top 3 apps')]];
	const title = el('strong'), plot = el('div'), message = el('small','feedback');
	function display(key) {
		selected = key;
		title.textContent = tabs.find(([id])=>id === selected)[1];
		plot.replaceChildren(historyChart(key,days));
	}
	const refresh = button('client-refresh',t('刷新','Refresh'),async()=>{
		refresh.disabled = true;
		message.textContent = '';
		try {
			days = await load();
			display(selected);
		}
		catch (_) { message.textContent = t('刷新失败，请重试','Refresh failed. Try again.'); }
		finally { refresh.disabled = false; }
	},icon('refresh'));
	display(selected);
	return el('div','',el('div','subrange',segments(tabs,selected,display)),
		el('section','card',el('div','heading',title,refresh),message,plot));
}

return baseclass.extend({totals,track,hourly,appStats,history});
