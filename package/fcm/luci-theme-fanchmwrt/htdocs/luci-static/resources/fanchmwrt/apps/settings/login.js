'use strict';
'require baseclass';
'require fanchmwrt.login-style as style';
'require fanchmwrt.apps.settings.background as background';

const t = (cn, en) => /^zh/i.test(document.documentElement.lang) ? cn : _(en);
const defaults = {
	loginTitle: '',
	backgroundColor: '', textColor: '', inputColor: '', inputTextColor: '',
	buttonColor: '', buttonTextColor: '', opacity: '', inputOpacity: '51', blur: ''
};

// Render the real login styles at desktop scale, isolated from the current LuCI page.
// The sample has no form, named inputs, credentials or scripts.
function preview() {
	const frame = E('iframe', { 'title': t('登录预览', 'Login preview'), 'tabindex': '-1',
		'sandbox': 'allow-same-origin', 'aria-hidden': 'true' });
	const box = E('div', { 'class': 'fwt-screen' }, [frame]);
	let body, current, url;
	const resize = new ResizeObserver(([entry]) => {
		const { width, height } = entry.contentRect;
		if (!width || !height) return;
		const scale = Math.min(width / 880, height / 620);
		frame.style.width = Math.ceil(width / scale) + 'px';
		frame.style.height = Math.ceil(height / scale) + 'px';
		frame.style.transform = 'scale(' + scale + ')';
	});
	resize.observe(box);

	frame.addEventListener('load', () => {
		const doc = frame.contentDocument;
		if (!doc || !doc.body) return;
		doc.documentElement.dataset.darkmode = document.documentElement.dataset.darkmode;
		body = doc.body;
		body.className = 'login_page modal-overlay-active';
		const base = document.getElementById('fw-theme-css').href;
		for (const file of ['cascade.css', 'login.css'])
			doc.head.append(E('link', { rel: 'stylesheet', href: new URL(file, base).href }));

		function field(label, password) {
			const content = E('div', { 'class': 'cbi-value-field' }, [
				E('input', { type: 'text', readonly: 'readonly', tabindex: '-1', value: password ? '••••••••' : 'root' }),
				E('span', { 'class': 'login_field_icon ' + (password ? 'login_password_icon' : 'login_user_icon') })
			]);
			if (password) content.append(E('span', { 'class': 'login-password-toggle' }));
			return E('div', { 'class': 'cbi-value' }, [
				E('span', { 'class': 'cbi-value-title' }, [label]), content
			]);
		}
		body.append(E('div', { id: 'modal_overlay' }, [
			E('div', { 'class': 'modal login' }, [
				E('h4', {}, ['FanchmWrt']),
				E('div', { 'class': 'cbi-map' }, [field(_('Username'), false), field(_('Password'), true)]),
				E('button', { 'class': 'btn cbi-button-positive important', type: 'button' }, [_('Log in')])
			])
		]));
		if (current) style.applyTo(body, current, url);
	}, { once: true });
	frame.srcdoc = '<!doctype html><html><head></head><body></body></html>';

	return {
		box,
		update(prefs, image) {
			current = prefs;
			url = image;
			if (body) style.applyTo(body, prefs, image);
		},
		close() { resize.disconnect(); }
	};
}

function create(data, state) {
	const prefs = {
		loginTitle: data.title || '',
		backgroundColor: data.background_color, textColor: data.text_color || '',
		inputColor: data.input_color || '', inputTextColor: data.input_text_color || '',
		buttonColor: data.button_color, buttonTextColor: data.button_text_color || '',
		opacity: data.opacity, blur: data.blur,
		// Snapshot the previously shared value once, before the sliders can change.
		inputOpacity: data.input_opacity || data.opacity || defaults.inputOpacity
	};
	const screen = preview();
	let image = style.imageURL(data.wallpaper), upload = null, closed = false;
	const sync = [];
	const dark = document.documentElement.dataset.darkmode === 'true';
	const info = background.info(data.storage, state.storage);
	const file = E('input', { type: 'file', accept: background.accept, hidden: 'hidden' });
	const choose = E('button', { type: 'button', 'class': 'fwt-choose' });
	const remove = E('button', { type: 'button', 'class': 'fwt-remove' }, [t('移除', 'Remove')]);

	function refresh() {
		for (const fn of sync) fn();
		remove.hidden = !image;
		choose.textContent = image ? t('更换图片', 'Replace image') : t('选择图片', 'Choose image');
		screen.update(prefs, image);
	}
	function changeImage(next) {
		if (upload) URL.revokeObjectURL(image);
		upload = next;
		image = next ? URL.createObjectURL(next.file) : '';
		refresh();
	}
	choose.addEventListener('click', () => file.click());
	remove.addEventListener('click', () => changeImage(null));
	file.addEventListener('change', async () => {
		const source = file.files[0];
		file.value = '';
		if (!source) return;
		state.busy('preparing');
		try {
			const next = await background.prepare(source);
			if (!closed) changeImage(next);
		}
		catch (err) { state.error(err.message); }
		finally { state.busy(''); }
	});

	function titleField() {
		const count = E('span', { 'class': 'fwt-count' });
		const input = E('input', { type: 'text', placeholder: 'FanchmWrt', autocomplete: 'off',
			'aria-label': t('登录标题', 'Login title'), 'aria-describedby': 'fwt-title-limit' });
		count.id = 'fwt-title-limit';
		function edit() {
			prefs.loginTitle = Array.from(input.value.replace(/[\u0000-\u001f\u007f]/g, ''))
				.slice(0, style.titleLimit).join('');
			refresh();
		}
		input.addEventListener('input', event => { if (!event.isComposing) edit(); });
		input.addEventListener('compositionend', edit);
		sync.push(() => {
			if (input.value !== prefs.loginTitle) input.value = prefs.loginTitle;
			count.textContent = Array.from(prefs.loginTitle).length + ' / ' + style.titleLimit;
		});
		return E('label', { 'class': 'fwt-title-field' }, [
			E('span', { 'class': 'fwt-row' }, [E('span', {}, [t('登录标题', 'Login title')]), count]),
			input
		]);
	}

	function color(label, key, fallback) {
		const input = E('input', { type: 'color', id: 'fwt-' + key, 'aria-label': label });
		const automatic = typeof fallback === 'function';
		const value = automatic ? E('button', {
			type: 'button', 'class': 'fwt-auto', 'aria-label': label + ' · ' + t('恢复自动配色', 'Reset to automatic')
		}) : E('span');
		if (automatic) value.addEventListener('click', () => {
			prefs[key] = '';
			refresh();
		});
		sync.push(() => {
			input.value = prefs[key] || (automatic ? fallback() : fallback);
			input.title = input.value.toUpperCase();
			if (automatic) {
				value.disabled = !prefs[key];
				value.textContent = prefs[key] ? t('恢复自动', 'Reset auto') : t('自动', 'Auto');
			}
			else value.textContent = prefs[key] ? input.title : t('默认', 'Default');
		});
		input.addEventListener('input', () => {
			prefs[key] = input.value;
			refresh();
		});
		return E('div', { 'class': 'fwt-row' }, [
			E('label', { 'for': input.id }, [label]), E('span', { 'class': 'fwt-color' }, [value, input])
		]);
	}

	function slider(label, key, max, step, fallback) {
		const input = E('input', { type: 'range', min: '0', max: String(max), step: String(step), 'aria-label': label });
		const value = E('span');
		const transparency = key === 'opacity' || key === 'inputOpacity';
		sync.push(() => {
			const n = prefs[key] === '' ? fallback : +prefs[key];
			input.value = String(transparency ? 100 - n : n);
			value.textContent = input.value + (transparency ? '%' : ' px');
		});
		input.addEventListener('input', () => {
			prefs[key] = transparency ? String(100 - +input.value) : input.value;
			refresh();
		});
		return E('label', { 'class': 'fwt-slider' }, [
			E('span', { 'class': 'fwt-row' }, [E('span', {}, [label]), value]), input
		]);
	}

	const controls = E('div', { 'class': 'fwt-controls' }, [
		E('h3', {}, [t('登录框', 'Login panel')]),
		titleField(),
		color(t('背景颜色', 'Panel color'), 'backgroundColor', dark ? '#202939' : '#ffffff'),
		color(t('字体颜色', 'Text color'), 'textColor', () => style.autoText(prefs.backgroundColor, dark)),
		color(t('输入框颜色', 'Input color'), 'inputColor', dark ? '#0c121f' : '#ffffff'),
		color(t('输入框字体颜色', 'Input text color'), 'inputTextColor', () => style.autoText(prefs.inputColor, dark)),
		color(t('按钮颜色', 'Button color'), 'buttonColor', '#296ce0'),
		color(t('按钮字体颜色', 'Button text color'), 'buttonTextColor',
			() => prefs.buttonColor ? style.autoText(prefs.buttonColor, dark) : '#ffffff'),
		slider(t('登录框透明度', 'Panel transparency'), 'opacity', 100, 1, 51),
		slider(t('输入框透明度', 'Input transparency'), 'inputOpacity', 100, 1, 51),
		slider(t('背景模糊', 'Backdrop blur'), 'blur', 30, .25, 1.25),
		info.heading,
		E('div', { 'class': 'fwt-row' }, [choose, remove, file])
	]);
	refresh();
	return {
		content: E('div', { 'class': 'fwt-content' }, [controls, E('div', { 'class': 'fwt-preview' }, [
			E('h3', {}, [t('实时预览', 'Live preview')]), screen.box
		])]),
		reset() {
			Object.assign(prefs, defaults);
			changeImage(null);
		},
		form() {
			const form = new FormData();
			form.append('token', L.env.token);
			form.append('title', prefs.loginTitle.trim());
			form.append('background_color', prefs.backgroundColor);
			form.append('text_color', prefs.textColor);
			form.append('input_color', prefs.inputColor);
			form.append('input_text_color', prefs.inputTextColor);
			form.append('button_color', prefs.buttonColor);
			form.append('button_text_color', prefs.buttonTextColor);
			form.append('opacity', prefs.opacity);
			form.append('input_opacity', prefs.inputOpacity);
			form.append('blur', prefs.blur);
			form.append('action', upload ? 'replace' : image ? 'keep' : 'remove');
			if (upload) {
				form.append('size', String(upload.file.size));
				form.append('ext', upload.ext);
				form.append('file', upload.file, 'login_bg.bin');
			}
			return form;
		},
		close() {
			closed = true;
			info.close();
			if (upload) URL.revokeObjectURL(image);
			screen.close();
		}
	};
}

return baseclass.extend({ create });
