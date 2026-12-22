'use strict';
'require baseclass';
'require rpc';

function read(object,method,params = []) {
	return rpc.declare({object,method,params,reject:true});
}

const network = read('luci-rpc','getNetworkDevices');
const status = read('network.device','status');
const radios = read('luci-rpc','getWirelessDevices');
const iwDevices = read('iwinfo','devices');
const info = read('iwinfo','info',['device']);

async function devices() {
	const raw = await network().catch(()=>null);
	if (raw && Object.keys(raw).length) return raw;
	const result = await status();
	if (!result) throw new Error('Device status unavailable');
	return Object.fromEntries(Object.entries(Array.isArray(result.device) ? result.device : result).map(([key,d]) => [d.name || key,{
		...d,mac:d.macaddr || d.mac,stats:d.statistics || d.stats,ports:d['bridge-members'] || d.ports
	}]));
}

async function wireless() {
	const data = await radios().catch(()=>null);
	if (data && Object.keys(data).length) return data;
	const names = await iwDevices().catch(()=>null);
	if (!names && !data) throw new Error('Wireless status unavailable');
	const entries = await Promise.all((names?.devices || []).map(async ifname => {
		const iwinfo = await info(ifname).catch(()=>({}));
		return [ifname,{iwinfo,interfaces:[{ifname,iwinfo}]}];
	}));
	return Object.fromEntries(entries);
}

function ifaces(radios) {
	return Object.values(radios).flatMap(r=>(r.interfaces || []).map(i=>({
		...i,ifname:i.ifname || i.iwinfo?.ifname || i.config?.ifname,
		band:r.config?.band,frequency:i.iwinfo?.frequency || r.iwinfo?.frequency
	})));
}

return baseclass.extend({devices,wireless,ifaces,read});
