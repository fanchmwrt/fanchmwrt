'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.shared.panel as panel';
'require fanchmwrt.mobile.shared.network-data as net';
'require fanchmwrt.mobile.network.interfaces as interfaces';
'require fanchmwrt.mobile.network.devices as devices';
'require fanchmwrt.mobile.network.wireless as wireless';

const {el,t,heading,icon,button,bytes,row} = ui;

function card(state,title,key,summary,up,stats,details) {
	const status = up ? t('已连接','Up') : t('未连接','Down');
	const {rx_bytes,tx_bytes,rx_packets,tx_packets} = stats || {};
	const open = () => {
		const view = state.detail(title,true);
		view.content.append(el('section','card',heading(t('运行状态','Status'),panel.badge(status,up)),details),
			el('section','card',heading(t('流量统计','Traffic')),
				row(t('接收流量','Received'),bytes(+rx_bytes)),row(t('发送流量','Sent'),bytes(+tx_bytes)),
				row(t('接收数据包','RX packets'),String(rx_packets ?? '—')),row(t('发送数据包','TX packets'),String(tx_packets ?? '—'))));
	};
	return button('card',title,open,el('div','entity',el('span','symbol',icon(key)),
		el('span','identity-text',el('b','',title),el('small','',summary || '—')),
		panel.badge(status,up),icon('next')),
		el('div','counters',el('span','',icon('download'),bytes(+rx_bytes)),el('span','',icon('upload'),bytes(+tx_bytes))));
}

function sections(state) {
	const draw = (label,read,render) => ({label,create({body}) {
		return {read,draw(data) {
			const items = render(data,card.bind(null,state));
			body.replaceChildren(...items);
			if (!items.length) body.append(panel.empty(t('暂无可显示的数据','Nothing to display')));
		}};
	}});
	return {
		interfaces:draw(t('接口','Interfaces'),interfaces.read,interfaces.render),
		devices:draw(t('设备','Devices'),devices.read,devices.render),
		wireless:draw(t('无线','Wireless'),net.wireless,wireless.render)
	};
}

return baseclass.extend({
	mount(page,state,title) { return panel.mount(page,state,title,sections); }
});
