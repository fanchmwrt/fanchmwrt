'use strict';
'require baseclass';
'require ui';
'require fanchmwrt.apps.settings.login as login';

const t = (cn, en) => /^zh/i.test(document.documentElement.lang) ? cn : _(en);
const messages = {
	space: t('空间不足，保存后需至少保留 1 MB。', 'Not enough space. At least 1 MB must remain free.'),
	size: t('单张图片不能超过 10 MB。', 'The image cannot exceed 10 MB.'),
	format: t('请选择有效的 JPG、PNG、WebP 或 AVIF 图片。', 'Choose a valid JPG, PNG, WebP or AVIF image.'),
	storage: t('无法写入图片，请检查存储空间及权限。', 'Cannot write the image. Check storage and permissions.'),
	config: t('主题配置读写失败，请检查 UCI 配置。', 'Cannot access theme settings. Check the UCI configuration.'),
	busy: t('另一项设置正在保存，请稍后重试。', 'Another save is in progress. Try again shortly.'),
	invalid: t('设置参数无效，请重新打开设置。', 'Invalid settings. Reopen the dialog.'),
	permission: t('当前账号没有修改主题的权限。', 'You do not have permission to change theme settings.'),
	request: t('请求失败，请检查网络和登录状态。', 'Request failed. Check your connection and login session.')
};

let stylesheet, active = false;
function loadStyle() {
	if (!stylesheet) stylesheet = new Promise((resolve, reject) => {
		const link = E('link', { rel: 'stylesheet', href: L.resource('fanchmwrt/apps/settings/style.css') });
		link.onload = resolve;
		link.onerror = () => {
			link.remove();
			stylesheet = null;
			reject(new Error('request'));
		};
		document.head.append(link);
	});
	return stylesheet;
}

async function request(body) {
	const url = L.url('admin', 'fanchmwrt_theme', body ? 'prefs_save' : 'prefs');
	const result = await fetch(url, { method: body ? 'POST' : 'GET', body, cache: 'no-store' });
	if (!result.ok) throw new Error(result.status === 403 ? 'permission' : 'request');
	const response = await result.json();
	if (response.code !== 0) throw new Error(response.reason || 'request');
	return response.data;
}

function show(data) {
	const dialog = E('dialog', { 'class': 'fwt-settings', 'aria-labelledby': 'fwt-title' });
	const title = E('h2', { id: 'fwt-title' }, [t('主题设置', 'Theme settings')]);
	const close = E('button', { 'class': 'fwt-close', type: 'button', 'aria-label': _('Close') }, ['×']);
	const reset = E('button', { type: 'button', 'class': 'fwt-reset' }, [t('恢复默认', 'Reset to defaults')]);
	const cancel = E('button', { type: 'button' }, [_('Cancel')]);
	const save = E('button', { type: 'button', 'class': 'fwt-save' }, [_('Save')]);
	const status = E('span', { 'class': 'fwt-status', role: 'status' });
	let saving = false;
	const state = {
		async storage() { return (await request()).storage; },
		busy(mode) {
			saving = mode === 'saving';
			dialog.querySelector('.fwt-controls').inert = !!mode;
			reset.disabled = save.disabled = !!mode;
			cancel.disabled = close.disabled = saving;
			if (mode) {
				status.classList.remove('error');
				status.textContent = saving ? t('正在保存…', 'Saving…') : t('正在处理图片…', 'Preparing image…');
			}
			else if (!status.classList.contains('error')) status.textContent = '';
		},
		error(reason) {
			status.classList.add('error');
			status.textContent = messages[reason] || messages.request;
		}
	};
	const editor = login.create(data, state);
	dialog.append(
		E('div', { 'class': 'fwt-heading' }, [title, E('span', {}, [t('登录界面', 'Login appearance')]), close]),
		editor.content,
		E('div', { 'class': 'fwt-actions' }, [reset, status, cancel, save])
	);
	close.onclick = cancel.onclick = () => dialog.close();
	reset.onclick = () => {
		editor.reset();
		status.classList.remove('error');
		status.textContent = t('保存后将恢复默认并移除背景图。', 'Save to restore defaults and remove the image.');
	};
	save.onclick = async () => {
		state.busy('saving');
		try {
			await request(editor.form());
			dialog.close();
			ui.addNotification(null, E('p', {}, [t('登录界面样式已保存。', 'Login appearance saved.')]), 'info');
		}
		catch (err) { state.error(err.message); }
		finally { state.busy(''); }
	};
	dialog.addEventListener('cancel', event => { if (saving) event.preventDefault(); });
	dialog.addEventListener('close', () => {
		editor.close();
		dialog.remove();
		active = false;
	}, { once: true });
	document.body.append(dialog);
	dialog.showModal();
}

return baseclass.extend({
	async open() {
		if (active || window.innerWidth < 768) return;
		active = true;
		try {
			const [data] = await Promise.all([request(), loadStyle()]);
			show(data);
		}
		catch (err) {
			active = false;
			throw new Error(messages[err.message] || messages.request);
		}
	}
});
