'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.shared.panel as panel';

const {el,t,svg,heading,bytes} = ui;
const colors = ['var(--down)','var(--up)','#a07bed','#f29855','#e4789a'];
const directions = [t('下载','Download'),t('上传','Upload')];
const rate = n => Number.isFinite(n) ? bytes(n)+'/s' : '—';

function metrics(labels,values,format) {
	return el('div','metrics',labels.map((label,i) => {
		const node = el('div','metric',el('small','',label),el('b','',format(values[i])));
		node.style.setProperty('--series',colors[i % colors.length]);
		return node;
	}));
}

function grid(max,format,plot,labels) {
	const axis = el('div','scale',Array.from({length:5},(_,i)=>el('span','',format(max*(4-i)/4))));
	return el('div','chart',el('div','graph',axis,plot),el('div','ticks',labels.map(v=>el('span','',v))));
}

function lines(series,format,labels = [t('约 60 秒前','~60s ago'),t('现在','Now')]) {
	if (!series.some(values => values.some(Number.isFinite))) return panel.empty();
	const max = Math.max(1,...series.flat().filter(Number.isFinite))*1.08;
	const chart = svg('svg',{viewBox:'0 0 320 140',preserveAspectRatio:'none','aria-hidden':true});
	for (const [i,values] of series.entries()) {
		let path = '', start = true;
		for (const [n,value] of values.entries()) {
			if (!Number.isFinite(value)) { start = true; continue; }
			const x = 320*n/Math.max(1,values.length-1), y = 139-137*value/max;
			path += (start?'M':'L')+x.toFixed(2)+' '+y.toFixed(2);
			start = false;
		}
		const color = colors[i % colors.length];
		if (path && !values.includes(null))
			chart.append(svg('path',{d:path+'L320 140H0Z',fill:color,opacity:0.07}));
		chart.append(svg('path',{d:path,fill:'none',stroke:color,'stroke-width':2,'stroke-linejoin':'round','vector-effect':'non-scaling-stroke'}));
	}
	return grid(max,format,el('div','plot',chart),labels);
}

function summary(labels,series,format) {
	const rows = [t('当前','Current'),t('平均','Average'),t('峰值','Peak')];
	const values = series.map(items => items.length ? [items.at(-1),items.reduce((x,y)=>x+y,0)/items.length,Math.max(...items)] : []);
	return el('section','card',heading(t('统计摘要','Summary')),el('div','summary',
		el('div','',el('span'),labels.map(label => el('small','',label))),
		rows.map((label,n) => el('div','',el('span','',label),values.map(v => el('b','',format(v[n])))))));
}

return baseclass.extend({lines,summary,metrics,directions,rate});
