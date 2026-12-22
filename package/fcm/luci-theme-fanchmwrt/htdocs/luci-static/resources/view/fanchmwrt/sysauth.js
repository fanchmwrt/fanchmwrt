'use strict';
'require ui';
'require view';

return view.extend({
	render: function() {
		document.body.classList.add('login_page');
		const prefs = document.getElementById('fw-login-content')?.dataset;
		if (prefs && (prefs.loginTitle || prefs.backgroundColor || prefs.textColor || prefs.inputColor || prefs.inputTextColor ||
				prefs.buttonColor || prefs.buttonTextColor || prefs.opacity || prefs.inputOpacity || prefs.blur || prefs.wallpaper)) {
			// An optional appearance module must never block the login form.
			L.require('fanchmwrt.login-style').then(style => {
				style.applyTo(document.body, prefs, style.imageURL(prefs.wallpaper));
			}).catch(err => console.warn('FanchmWrt login appearance', err));
		}

		const dlg = ui.showModal(
			'FanchmWrt',
			[].slice.call(document.querySelectorAll('section > *')),
			'login'
		);

		const form = dlg.querySelector('form');
		const btn = dlg.querySelector('button.important');
		const password = form.querySelector('#luci_password');
		const zh = /^zh/i.test(document.documentElement.lang);
		const toggle = E('button', {
			'type': 'button',
			'class': 'login-password-toggle',
			'aria-controls': password.id
		});

		function reveal(visible) {
			password.type = visible ? 'text' : 'password';
			toggle.title = visible
				? (zh ? '隐藏密码' : _('Hide password'))
				: (zh ? '显示密码' : _('Show password'));
			toggle.setAttribute('aria-label', toggle.title);
		}

		reveal(false);
		toggle.addEventListener('click', () => reveal(password.type === 'password'));
		password.parentElement.appendChild(toggle);

		// Associate the modal's separate action button with the native POST form.
		form.id = 'fanchmwrt-login';
		btn.type = 'submit';
		btn.setAttribute('form', form.id);
		const label = btn.textContent;
		form.addEventListener('submit', event => {
			if (btn.disabled) {
				event.preventDefault();
				return;
			}
			reveal(false);
			btn.disabled = true;
			btn.setAttribute('aria-busy', 'true');
			btn.textContent = _('Logging in…');
		});
		window.addEventListener('pageshow', event => {
			if (!event.persisted) return;
			btn.disabled = false;
			btn.removeAttribute('aria-busy');
			btn.textContent = label;
		});

		return '';
	},

	addFooter: function() {}
});
