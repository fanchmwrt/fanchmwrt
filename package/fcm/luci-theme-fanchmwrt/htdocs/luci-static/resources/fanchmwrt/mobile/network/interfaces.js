'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.shared.network-data as net';

const {t,row} = ui;
const dump = net.read('network.interface','dump');
const addresses = values => (values || []).map(v=>v.address && v.address+(v.mask != null ? '/'+v.mask : '')).filter(Boolean).join(', ');

return baseclass.extend({
	read:()=>Promise.all([dump(),net.devices().catch(()=>({}))]),
	render([data,devices],card) {
		const list = (data.interface || []).slice().sort((a,b)=>+(a.interface === 'loopback')-+(b.interface === 'loopback'));
		return list.map(item=>{
			const name = item.l3_device || item.device;
			const dev = devices[name] || {};
			const ipv4 = addresses(item['ipv4-address']);
			const gateway = (item.route || []).filter(r=>+r.mask === 0 || r.target === 'default').map(r=>r.nexthop || r.gateway).filter(Boolean);
			return card(item.interface,'network',ipv4,item.up,dev.stats,[
				row(t('协议','Protocol'),item.proto),row(t('设备','Device'),name),row('MAC',dev.mac),
				row('IPv4',ipv4),row('IPv6',addresses(item['ipv6-address'])),
				row('IPv6 PD',addresses(item['ipv6-prefix'])),
				row(t('IPv6 前缀分配','IPv6 PD allocation'),addresses(item['ipv6-prefix-assignment'])),
				row(t('网关','Gateway'),gateway.join(', ')),row('DNS',(item['dns-server'] || []).join(', '))
			]);
		});
	}
});
