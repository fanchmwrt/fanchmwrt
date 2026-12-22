'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.shared.fwx as fwx';
'require fanchmwrt.mobile.shared.panel as panel';
'require fanchmwrt.mobile.shared.charts as charts';
'require fanchmwrt.mobile.statistics.connections as connections';
'require fanchmwrt.mobile.statistics.traffic as traffic';

const {el,t,button,heading,bytes,duration,row} = ui;
const {request} = fwx;
const {list,segments,badge} = panel;

function sessions({body,reload}) {
	let range = '5min';
	const options = [['5min',t('5 分钟','5 min')],['hour',t('1 小时','1 hour')],['day',t('24 小时','24 hours')]];
	const picker = segments(options,range,value=>{ range = value; body.replaceChildren(); reload(); });
	const count = n=>n == null ? '—' : String(Math.round(n));
	return {
		live:true,controls:[el('div','subrange',picker)],read:()=>request('get_history_session',{range}),
		draw(data) {
			const size = range === 'day' ? 24 : 60;
			const values = list(data.list).slice(-size).map(v=>+(v?.value ?? v));
			const label = options.find(o=>o[0] === range)[1];
			body.replaceChildren(el('section','card',heading(t('会话趋势','Session trend')),
				charts.metrics([t('当前会话','Current'),t('平均会话','Average'),t('峰值会话','Peak')],[data.current,data.avg,data.peak],count),
				charts.lines([Array(size-values.length).fill(null).concat(values)],count,['−'+label,t('现在','Now')])));
		}
	};
}

function eventCard(r) {
	const online = +r.action === 0;
	const apps = list(r.recent_apps).slice(0,5).map(a=>a.name).filter(Boolean);
	return el('section','card',heading(r.nickname || r.hostname || r.mac,badge(online?t('上线','Online'):t('下线','Offline'),online)),
		el('small','',r.mac,' · ',r.time_str),online ? null : [
			row(t('在线 / 活跃','Online / Active'),duration(+r.online_duration)+' / '+duration(+r.active_duration)),
			row(t('下载 / 上传','Download / Upload'),bytes(+r.down_bytes)+' / '+bytes(+r.up_bytes)),
			apps.length ? row(t('最近应用','Recent apps'),apps.join(' · ')) : null
		]);
}

function records({body,reload}) {
	let filter = 'all', mac = '', page = 1, records = [], range;
	const input = el('input','field');
	input.placeholder = t('按 MAC 地址筛选','Filter by MAC');
	input.setAttribute('aria-label',input.placeholder);
	function submit() {
		mac = input.value.trim();
		page = 1;
		body.replaceChildren();
		reload();
	}
	const choices = [['all',t('全部','All')],['today',t('今天','Today')],['3days',t('近 3 天','3 days')]];
	const picker = segments(choices,filter,value=>{ filter = value; submit(); });
	const form = el('form','filter',input,button('link',t('搜索','Search'),submit),
		button('link',t('重置','Reset'),()=>{
			input.value = '';
			if (filter === 'all') submit();
			else picker.firstChild.click();
		}));
	form.onsubmit = ev=>{ ev.preventDefault(); submit(); };
	const more = button('more',t('加载更多','Load more'),()=>{ more.disabled = true; page++; reload(); });
	return {
		controls:[el('section','card',picker,form)],
		read() {
			if (page === 1) {
				const now = Math.floor(Date.now()/1000);
				range = filter === 'all' ? [0,0] : [filter === 'today' ? new Date().setHours(0,0,0,0)/1000 : now-259200,now];
			}
			return request('get_user_records',{mac,start_time:range[0],end_time:range[1],page,page_size:15});
		},
		draw(data) {
			const batch = list(data.list);
			records = records.slice(0,(page-1)*15).concat(batch);
			const total = data.total_num ?? data.total ?? records.length;
			more.disabled = false;
			body.replaceChildren(el('div','caption',t('终端记录','Records')+' · '+total),...records.map(eventCard));
			if (!records.length) body.append(panel.empty());
			if (batch.length && (page < data.total_page || records.length < total)) body.append(more);
		}
	};
}

function sections(state,history) {
	return {
		...(history ? {traffic:{label:t('流量统计','Traffic'),create:traffic.create}} : {}),
		sessions:{label:t('会话统计','Sessions'),create:sessions},
		records:{label:t('终端记录','Records'),create:records},
		connections
	};
}

return baseclass.extend({sections});
