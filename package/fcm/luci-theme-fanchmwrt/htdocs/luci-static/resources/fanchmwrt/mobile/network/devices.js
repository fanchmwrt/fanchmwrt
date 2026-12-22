'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.shared.network-data as net';

const {el,t,row} = ui;
const labels = {
	bridge:t('网桥','Bridge'),ethernet:t('以太网','Ethernet'),wireless:t('无线','Wireless'),
	vlan:'VLAN',tunnel:t('隧道','Tunnel'),other:t('其他','Other')
};

function kind(name,d,wifi) {
	const type = String(d.devtype || d.type || '').toLowerCase();
	if (type === 'wireless' || wifi.has(name) || /^(phy\d+-|wlan)/.test(name)) return 'wireless';
	if (/bridge/.test(type) || name.startsWith('br-')) return 'bridge';
	if (/vlan|8021/.test(type) || /\.\d+$/.test(name)) return 'vlan';
	if (/tunnel|wireguard|ppp|tun|gre/.test(type) || /^(wg|tun|ppp|gre)/.test(name)) return 'tunnel';
	if (/ethernet|^ether$/.test(type) || /^(eth|lan|wan|en)/.test(name)) return 'ethernet';
	return 'other';
}

return baseclass.extend({
	read:()=>Promise.all([net.devices(),net.wireless().catch(()=>({}))]),
	render([devices,radios],card) {
		const wifi = new Set(net.ifaces(radios).map(i=>i.ifname));
		const groups = new Map();
		for (const name of Object.keys(devices).sort()) {
			if (name === 'lo') continue;
			const dev = devices[name], type = kind(name,dev,wifi);
			if (!groups.has(type)) groups.set(type,[]);
			groups.get(type).push(card(name,type === 'wireless' ? type : type === 'bridge' ? 'network' : 'ports',
				dev.mac,dev.up ?? dev.carrier ?? false,dev.stats,[
					row(t('类型','Type'),labels[type]),row('MAC',dev.mac),row('MTU',dev.mtu),
					dev.ports?.length ? row(t('桥接端口','Bridge ports'),dev.ports.join(', ')) : null,
					dev.speed > 0 ? row(t('链路速率','Link speed'),dev.speed+' Mbps') : null
				]));
		}
		return Object.keys(labels).filter(k=>groups.has(k)).flatMap(k=>[el('div','caption',labels[k]),...groups.get(k)]);
	}
});
