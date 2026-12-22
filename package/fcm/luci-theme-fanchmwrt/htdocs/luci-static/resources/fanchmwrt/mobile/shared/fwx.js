'use strict';
'require baseclass';
'require rpc';
'require fanchmwrt.mobile.components as ui';

// The theme does not grant fwx.common. Reuse the current authenticated LuCI session.
const common = rpc.declare({object:'fwx',method:'common',params:['api','CopyRight','data'],reject:true});

async function request(api,params = {}) {
	const result = await common(api,'www.fanchmwrt.com',params);
	if (!result || typeof result !== 'object' || (result.code != null && ![0,2000].includes(+result.code)))
		throw new Error('FWX unavailable');
	return result.data ?? result;
}

async function historyAvailable(version) {
	if (!version) {
		const data = await request('get_dashboard_common');
		version = data.system_status?.fwx_version || data.fwx_version;
	}
	const [major,minor,patch] = String(version).match(/\d+/g)?.map(Number) || [];
	return major > 1 || (major === 1 && (minor > 0 || (minor === 0 && patch >= 4)));
}

function formatBytes(value) {
	if (!Number.isFinite(value) || value < 0) return '—';
	const unit = Math.min(4,Math.floor(Math.log2(Math.max(1,value))/10));
	const scaled = value / 1024 ** unit;
	return scaled.toFixed(unit && scaled <= 10 ? 1 : 0)+' '+['B','KB','MB','GB','TB'][unit];
}

function appId(app) {
	for (const value of [app.id,app.appid,app.app_id]) {
		const id = String(value ?? '').trim();
		if (/^[\w.-]+$/.test(id)) return id;
	}
	return '';
}

function glyph(shell,app,oaf) {
	const fallback = () => {
		const tile = shell.letterTile(app.name || '?');
		tile.classList.add('fm-glyph');
		return tile;
	};
	const id = appId(app);
	if (!id) return fallback();
	const img = ui.el('img','glyph');
	img.alt = '';
	const path = prefix=>L.resource((prefix ? 'oaf/' : '')+'app_icons/'+id+'.png');
	// The terminal list can open before the home screen has identified OAF.
	img.onerror = () => {
		img.onerror = () => img.replaceWith(fallback());
		img.src = path(!oaf);
	};
	img.src = path(oaf);
	return img;
}

return baseclass.extend({request,historyAvailable,formatBytes,appId,glyph});
