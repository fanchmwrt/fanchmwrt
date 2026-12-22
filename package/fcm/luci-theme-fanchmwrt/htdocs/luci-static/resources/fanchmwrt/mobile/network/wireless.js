'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.shared.panel as panel';

const {el,t,heading,icon,row} = ui;

function encryption(e) {
	if (!e) return '—';
	if (typeof e === 'string') return e;
	if (e.enabled === false) return t('未加密','Open');
	const versions = (e.wpa || []).map(n=>'WPA'+n);
	return [...versions,...(e.authentication || []),...(e.ciphers || [])].join(' ').toUpperCase() || '—';
}

function ssid(i) {
	const w = i.iwinfo || {}, cfg = i.config || {};
	return el('div','ssid',el('div','entity',el('span','symbol',icon('wireless')),
		el('span','identity-text',el('b','',w.ssid || cfg.ssid || i.ifname),el('small','',w.bssid || i.ifname)),
		el('small','',w.mode || cfg.mode)),
		row(t('信号','Signal'),w.signal != null ? w.signal+' dBm' : null),
		row(t('速率','Bitrate'),w.bitrate > 0 ? (w.bitrate/1000).toFixed(1)+' Mbps' : null),
		row(t('加密','Encryption'),encryption(w.encryption ?? cfg.encryption)));
}

return baseclass.extend({
	render(data) {
		return Object.entries(data).map(([name,r])=>{
			const w = r.iwinfo || {}, cfg = r.config || {};
			const band = cfg.band || (w.frequency ? (w.frequency/1000).toFixed(1)+' GHz' : '');
			const label = [band,'CH '+(w.channel || cfg.channel || '—'),w.hwmodes_text || w.hwmodes?.join('/')].filter(Boolean).join(' · ');
			return el('section','card',heading(name,panel.badge(label,r.up !== false)),panel.list(r.interfaces).map(ssid));
		});
	}
});
