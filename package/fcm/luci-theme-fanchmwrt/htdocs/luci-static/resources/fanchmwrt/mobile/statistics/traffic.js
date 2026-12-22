'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.shared.fwx as fwx';
'require fanchmwrt.mobile.shared.panel as panel';

const {el,t,button,heading,row} = ui;
const up = t('上行流量','Upload'), down = t('下行流量','Download'), total = t('总流量','Total');
const amount = value => Number.isFinite(+value) && +value > 0 ? +value : 0;

const format = fwx.formatBytes;

function point(label,data) {
	const sent = amount(data?.up_bytes), received = amount(data?.down_bytes);
	return {label,sent,received,sum:sent+received};
}

function totals(points,data) {
	const sent = amount(data?.total_up_bytes) || points.reduce((n,p)=>n+p.sent,0);
	const received = amount(data?.total_down_bytes) || points.reduce((n,p)=>n+p.received,0);
	return {sent,received,sum:sent+received};
}

function summary(values) {
	const item = (label,value) => el('div','',el('b','',format(value)),el('small','',label));
	return el('div','traffic-totals',item(up,values.sent),item(down,values.received),item(total,values.sum));
}

function chart(state,points) {
	const peak = Math.max(...points.map(p=>p.sum));
	const divisions = peak > 0 && peak < 4 ? Math.ceil(peak) : 4;
	// Round the scale upward in binary increments so byte labels stay compact.
	const raw = Math.max(1,peak/divisions);
	const increment = 2 ** Math.max(0,Math.floor(Math.log2(raw))-3);
	const step = Math.ceil(raw/increment)*increment;
	const maximum = step*divisions;
	const scale = el('div','traffic-scale'), grid = el('div','traffic-grid');
	for (let i=divisions; i>=0; i--) {
		scale.append(el('span','',format(i*step)));
		grid.append(el('i'));
	}
	const plot = el('div','traffic-plot',grid), ticks = el('div','traffic-ticks');
	const stride = Math.max(1,Math.ceil((points.length-1)/4));
	points.forEach((p,i)=>{
		// Keep the whole time slot clickable even for a zero-height bar.
		const track = el('span','traffic-track');
		if (p.sum) {
			const fill = el('i');
			fill.style.setProperty('--ratio',p.sum/maximum);
			fill.style.setProperty('--split',100*p.sent/p.sum+'%');
			track.append(fill);
		}
		const label = [p.label,up+' '+format(p.sent),down+' '+format(p.received)].join(' · ');
		plot.append(button('traffic-slot',label,()=>{
			const detail = state.detail(p.label);
			detail.content.append(el('section','card',row(up,format(p.sent)),row(down,format(p.received)),row(total,format(p.sum))));
		},track));
		if (i % stride === 0 || i === points.length-1) {
			const tick = el('span','',p.label);
			tick.style.setProperty('--center',100*(i+0.5)/points.length+'%');
			ticks.append(tick);
		}
	});
	return el('div','traffic-chart',scale,plot,ticks);
}

function card(state,title,points,history) {
	const box = el('section','traffic-card',heading(title));
	if (!points.length) {
		box.append(panel.empty());
		return box;
	}
	if (history) {
		const stats = totals(points,history);
		box.append(el('div','traffic-history',el('span','',up+' '+format(stats.sent)),el('span','',down+' '+format(stats.received))));
	}
	box.append(el('div','traffic-legend',el('span','',up),el('span','',down)),chart(state,points));
	return box;
}

function create({body,state}) {
	return {
		read:()=>Promise.all([fwx.request('get_global_traffic_stats').catch(()=>null),
			fwx.request('get_history_traffic_stats',{days:30}).catch(()=>null)]),
		draw([today,history]) {
			const hours = new Map(panel.list(today?.hourly_traffic).filter(p=>+p.hour >= 0 && +p.hour < 24).map(p=>[+p.hour,p.traffic]));
			const hourly = hours.size ? Array.from({length:24},(_,i)=>point(i+':00',hours.get(i))) : [];
			const daily = panel.list(history?.list).map(p=>point(String(p.date_str || '—').slice(-5),p));
			body.replaceChildren(el('div','traffic-panel',
				hourly.length ? summary(totals(hourly)) : null,
				today ? card(state,t('今日流量统计','Today’s traffic'),hourly) : panel.unavailable(),
				history ? card(state,t('历史流量统计','Traffic history'),daily,history) : panel.unavailable()));
		}
	};
}

return baseclass.extend({create});
