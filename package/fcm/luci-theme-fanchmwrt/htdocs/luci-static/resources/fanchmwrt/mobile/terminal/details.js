'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';
'require fanchmwrt.mobile.shared.panel as panel';
'require fanchmwrt.mobile.shared.network-data as net';

const {el,t,search,button} = ui;
const access = net.read('session','access',['scope','object','function']);
const validMac = mac => /^([0-9A-F]{2}:){5}[0-9A-F]{2}$/i.test(mac);

async function allowed(object,method) {
	if (L.hasViewPermission?.() === false) return false;
	return (await access('ubus',object,method).catch(()=>null))?.access === true;
}

const graphemes = typeof Intl.Segmenter === 'function' ? new Intl.Segmenter() : null;

function initial(name) {
	const text = String(name || '').trim() || '?';
	const first = graphemes ? graphemes.segment(text)[Symbol.iterator]().next().value.segment : Array.from(text)[0];
	return first.toUpperCase();
}

const wordmarks = new Set([
	'changhong','dahua','edifier','haier','hikvision','hisense','imou','iqoo',
	'konka','lenovo','oneplus','oppo','realme','samsung','skyworth',
	'sony','tmall','tmallgenie','ugreen','vivo'
]);
const client_icons = new Set([
	...wordmarks, 'android','apple','ezviz','google','huawei','iflytek',
	'tcl','windows','xiaodu','xiaomi','yi'
]);

const iconAliases = new Map([['honor','huawei'], ['redmi','xiaomi']]);

function show_icon(node,user) {
	const icon = (user.brand || user.os || '').toLowerCase();
	const key = iconAliases.get(icon) || icon;
	if (!client_icons.has(key)) return;
	const image = el('img','brand-logo');
	image.alt = '';
	image.dataset.brand = key;
	image.classList.toggle('is-wordmark', wordmarks.has(key));
	image.onload = ()=>{
		node.style.removeProperty('background');
		node.replaceChildren(image);
	};
	image.onerror = ()=>client_icons.delete(key);
	image.src = L.resource('brand_icons/'+key+'.png');
}

function avatar(user) {
	const node = el('span','client-avatar',initial(user.name));
	const seed = user.mac || user.name || '?';
	let hash = 0;
	for (let i=0;i<seed.length;i++) hash = (hash*31+seed.charCodeAt(i)) & 0x7fffffff;
	node.style.background = palette[hash % palette.length];
	show_icon(node,user);
	node.setAttribute('aria-hidden','true');
	return node;
}

function clients(body,open,summary,card) {
	const list = el('div','clients');
	const caption = el('div','caption');
	let entries = [], term = '';
	const filter = search(t('搜索名称、IP 或 MAC','Search name, IP or MAC'),value=>{ term = value; draw(); });
	function draw() {
		const nodes = [];
		const previous = new Map(Array.from(list.children,node=>[node.dataset.mac,node]));
		for (const user of entries) {
			if (term && ![user.name,user.hostname,user.mac,user.ip,user.ipv6].join(' ').toLowerCase().includes(term)) continue;
			const item = card(user,open,previous.get(user.mac));
			if (user.mac) item.dataset.mac = user.mac;
			nodes.push(item);
		}
		list.replaceChildren(...(nodes.length ? nodes : [panel.empty(t('暂无终端','No clients'))]));
	}
	return result=>{
		entries = result;
		if (list.parentNode !== body) body.replaceChildren(filter,caption,list);
		caption.textContent = summary(entries);
		draw();
	};
}

// Keep the confirmation and target identity in the same modal as the details.
function action(view,state,label,user,perform,reload) {
	const {footer,box} = view;
	const start = button('danger',label,()=>{
		const cancel = button('cancel',t('取消','Cancel'),()=>footer.replaceChildren(start));
		const confirm = button('danger',t('确认','Confirm'),async()=>{
			cancel.disabled = confirm.disabled = true;
			try {
				await perform();
				box.close();
				state.notice(t('操作成功','Done'));
				reload();
			}
			catch (_) {
				if (box.open) footer.replaceChildren(el('div','feedback',t('操作失败，请检查权限和设备状态','Action failed. Check permissions and device status.')),start);
			}
		});
		footer.replaceChildren(el('div','confirm',label+' · '+user.name,el('small','',user.mac)),el('div','actions',cancel,confirm));
	});
	footer.replaceChildren(start);
}

const palette = ['#3b82f6','#10b981','#f59e0b','#ef4444','#8b5cf6','#06b6d4','#f97316','#ec4899'];

function open(state,user) {
	const view = state.detail(user.name);
	const {box,label} = view;
	box.classList.add('fm-client-detail');
	const portrait = avatar(user);
	view.rename = name=>{
		label.textContent = name;
		if (!portrait.querySelector('img')) portrait.textContent = initial(name);
		box.setAttribute('aria-label',name);
	};
	view.rename(user.name);
	label.before(portrait);
	label.after(user.status());
	box.dataset.blocked = !!user.blocked;
	return view;
}

function elapsed(seconds,compact = false) {
	if (seconds == null || !Number.isFinite(+seconds) || seconds <= 0) return '—';
	const days = Math.floor(seconds/86400), hours = Math.floor(seconds%86400/3600);
	const minutes = Math.floor(seconds%3600/60), secs = Math.floor(seconds%60);
	if (compact && days) return days+'d '+hours+'h';
	if (compact && hours) return hours+'h '+minutes+'m';
	return [days ? days+'d' : '',days || hours ? hours+'h' : '',days || hours || minutes ? minutes+'m' : '',secs+'s']
		.filter(Boolean).join(' ');
}

return baseclass.extend({clients,allowed,action,elapsed,validMac,open,palette,avatar});
