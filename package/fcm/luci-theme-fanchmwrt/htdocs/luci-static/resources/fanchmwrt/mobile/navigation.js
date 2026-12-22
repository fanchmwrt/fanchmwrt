'use strict';
'require baseclass';
'require fanchmwrt.mobile.components as ui';

const { t, button, icon, el } = ui;

return baseclass.extend({
	create(shell, root, sync) {
		let plugin;
		const sheet = el('dialog','sheet');
		document.body.append(sheet);
		sheet.onclick = ev => {
			if (ev.target === sheet && ev.clientY < sheet.getBoundingClientRect().top) sheet.close();
		};
		function showSheet(title,items,content = null) {
			const cancel = t('取消','Cancel');
			sheet.setAttribute('aria-label',title);
			sheet.replaceChildren(el('strong','',title),
				...(content ? [content] : []),
				...items.map(([label,fn]) => button('action',label,() => { sheet.close(); fn(); })),
				button('cancel',cancel,() => sheet.close()));
			sheet.showModal();
		}
		let currentDetail;
		function detail(title,full = false) {
			const box = el('dialog','detail');
			box.dataset.full = full;
			box.setAttribute('aria-label',title);
			const label = el('strong','',title);
			const back = button('dismiss',t('返回','Back'),() => box.close(),icon(full ? 'back' : 'close'));
			const content = el('div','detail-content');
			const footer = el('div','detail-footer');
			box.append(el('div','detail-head',full ? back : null,label,full ? null : back),content,footer);
			root.append(box);
			currentDetail = box;
			const id = 'mobile-' + Date.now();
			history.pushState({fanchmwrtPanel:id},'');
			box.onclose = () => {
				box.remove();
				if (currentDetail === box) currentDetail = null;
				if (history.state?.fanchmwrtPanel === id) history.back();
			};
			box.onclick = ev => {
				if (ev.target === box && ev.clientY < box.getBoundingClientRect().top) box.close();
			};
			box.showModal();
			return {box,label,content,footer};
		}

		function home() {
			plugin?.remove();
			plugin = null;
			root.hidden = false;
			sync();
		}

		function open({title,url},push = true) {
			sheet.close();
			root.hidden = true;
			sync();
			plugin?.remove();
			const back = button('back',t('返回','Back'),() => {
				home();
				if (history.state?.fanchmwrtDetail) history.back();
			},icon('back'));
			const frame = el('iframe','plugin-frame');
			frame.title = title;
			frame.addEventListener('load',() => {
				// A login form after session expiry belongs at the top level.
				if (frame.contentDocument?.querySelector('body:not(.theme_layout) form input#luci_password[name="luci_password"]'))
					location.replace(url);
			});
			if (push) history.pushState({fanchmwrtDetail:true},'',url);
			frame.src = url;
			plugin = el('section','plugin',el('div','plugin-head',back,el('strong','',title)),frame);
			document.body.append(plugin);
		}

		window.addEventListener('popstate',ev => {
			if (currentDetail?.open) { currentDetail.close(); return; }
			if (sheet.open) sheet.close();
			const target = ev.state?.fanchmwrtDetail && shell.destination(location.href);
			if (target) open(target,false);
			else home();
		});

		return { open, home, detail, showSheet };
	}
});
