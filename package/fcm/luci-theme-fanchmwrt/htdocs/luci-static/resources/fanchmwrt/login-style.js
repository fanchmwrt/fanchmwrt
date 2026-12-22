'use strict';
'require baseclass';

// Shared by the login page and the isolated settings preview.
const hex = /^#[0-9a-f]{6}$/i;
const valid = (value, max) => value != null && value !== '' && +value >= 0 && +value <= max;
const rgb = value => [1, 3, 5].map(i => parseInt(value.slice(i, i + 2), 16));
const titleLimit = 16;

function updateTitle(body, value) {
	const heading = body.querySelector('.modal.login > h4');
	if (!heading) return;
	const title = Array.from((value || '').trim()).slice(0, titleLimit).join('') || 'FanchmWrt';
	if (heading.textContent === title) return;

	let text = heading.querySelector('.login-title');
	if (!text) {
		text = body.ownerDocument.createElement('span');
		text.className = 'login-title';
		heading.replaceChildren(text);
	}
	text.textContent = title;
	text.title = title;
	text.style.setProperty('--login-title-length', String(Array.from(title).length));
}

function ink(color) {
	const [r, g, b] = rgb(color).map(n => {
		const c = n / 255;
		return c <= .04045 ? c / 12.92 : ((c + .055) / 1.055) ** 2.4;
	});
	return .2126 * r + .7152 * g + .0722 * b > .22 ? '#101829' : '#ffffff';
}

return baseclass.extend({
	titleLimit,

	autoText(background, dark) {
		return hex.test(background) ? ink(background) : dark ? '#f2f6ff' : '#172444';
	},

	imageURL(name) {
		return /^login_bg_\d+\.(jpg|jpeg|png|webp|avif)$/.test(name)
			? L.url('fanchmwrt_login', 'background') + '?v=' + name : '';
	},

	applyTo(body, prefs, image) {
		updateTitle(body, prefs.loginTitle);
		const dark = body.ownerDocument.documentElement.dataset.darkmode === 'true';
		const set = (key, value) => body.style.setProperty('--login-' + key, value || '');
		const color = hex.test(prefs.backgroundColor) ? prefs.backgroundColor : '';
		const opacity = valid(prefs.opacity, 100) ? +prefs.opacity : null;
		const surface = color || (dark ? '#202939' : '#ffffff');
		set('opacity', opacity == null ? '' : String(opacity / 100));
		set('glass', color || opacity != null ? 'rgba(' + rgb(surface).join(',') + ',var(--login-opacity))' : '');
		set('blur', valid(prefs.blur, 30) ? +prefs.blur + 'px' : '');
		set('solid', color);
		const text = hex.test(prefs.textColor) ? prefs.textColor : color ? ink(color) : '';
		set('heading', text);
		set('label', text);

		const input = hex.test(prefs.inputColor) ? prefs.inputColor : '';
		const autoInk = input ? ink(input) : '';
		const inputText = hex.test(prefs.inputTextColor) ? prefs.inputTextColor : autoInk;
		set('input-rgb', input ? rgb(input).join(',') : '');
		set('input-opacity', valid(prefs.inputOpacity, 100) ? String(+prefs.inputOpacity / 100) : '');
		set('input-text', inputText);
		set('input-icon-active', autoInk);
		set('icon', input ? (autoInk === '#ffffff' ? 'rgba(255,255,255,.78)' : 'rgba(16,24,41,.75)') : '');

		const button = hex.test(prefs.buttonColor) ? prefs.buttonColor : '';
		const gradient = (start, end) => {
			const tone = scale => 'rgb(' + rgb(button).map(v => Math.round(v * scale)).join(',') + ')';
			return 'linear-gradient(105deg,' + tone(start) + ',' + tone(end) + ')';
		};
		set('button', button ? gradient(1, .89) : '');
		set('button-hover', button ? gradient(.94, .83) : '');
		set('button-text', hex.test(prefs.buttonTextColor) ? prefs.buttonTextColor : button ? ink(button) : '');

		if ((body.dataset.image || '') === image) return;
		body.dataset.image = image;
		delete body.dataset.pattern;
		set('wallpaper', '');
		if (!image) return;
		const probe = new Image();
		probe.onload = () => {
			if (body.dataset.image !== image) return;
			set('wallpaper', 'url("' + image + '")');
			body.dataset.pattern = 'off';
		};
		probe.src = image;
	}
});
