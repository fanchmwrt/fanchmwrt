'use strict';
'require baseclass';

const MiB = 1024 * 1024;
const t = (cn, en) => /^zh/i.test(document.documentElement.lang) ? cn : _(en);
const maxEdge = 2560;
const types = { jpg: 'image/jpeg', jpeg: 'image/jpeg', png: 'image/png', webp: 'image/webp', avif: 'image/avif' };

function bytes(n) {
	if (!Number.isFinite(n)) return '—';
	const units = ['B', 'KB', 'MB', 'GB', 'TB'];
	let i = 0;
	while (n >= 1024 && i < units.length - 1) {
		n /= 1024;
		i++;
	}
	return +n.toFixed(2) + ' ' + units[i];
}

function info(initial, readStorage) {
	const label = t('背景图片与存储空间', 'Wallpaper and storage');
	const panel = E('div', { id: 'fwt-storage', role: 'region', 'aria-label': label, hidden: 'hidden' });
	const button = E('button', { type: 'button', 'class': 'fwt-info', 'aria-label': label,
		'aria-expanded': 'false', 'aria-controls': panel.id, title: label }, ['?']);
	const heading = E('div', { 'class': 'fwt-background' }, [
		E('h3', {}, [t('页面背景', 'Page background')]), button, panel
	]);
	let version = 0;

	function render(storage, stale) {
		const s = storage || {};
		const row = (name, value) => E('div', { 'class': 'fwt-usage' }, [
			E('span', {}, [name]), E('strong', {}, [value])
		]);
		const items = [
			E('span', {}, [t('保存路径', 'Save path')]),
			E('code', {}, [s.path || '/fwx_data/fanchmwrt/wallpapers/'])
		];
		if (s.image_size > 0) items.push(row(t('图片大小', 'Image size'), bytes(s.image_size)));
		if (s.total > 0) {
			items.push(row(t('分区已用 / 总量', 'Used / total'), bytes(s.used) + ' / ' + bytes(s.total)),
				E('progress', { max: String(s.total), value: String(s.used), 'aria-label': t('分区用量', 'Disk usage') }),
				row(t('剩余空间', 'Available'), bytes(s.available)));
		}
		if (stale || !s.total) items.push(E('small', {}, [
			t('未能获取最新的分区用量。', 'Current disk usage is unavailable.')
		]));
		panel.replaceChildren(...items);
	}

	function outside(event) {
		if (!heading.contains(event.target)) close();
	}
	function escape(event) {
		if (event.key !== 'Escape') return;
		event.preventDefault();
		event.stopPropagation();
		close();
		button.focus();
	}
	function close() {
		version++;
		panel.hidden = true;
		button.setAttribute('aria-expanded', 'false');
		document.removeEventListener('pointerdown', outside, true);
		document.removeEventListener('focusin', outside, true);
		document.removeEventListener('keydown', escape, true);
	}
	button.addEventListener('click', async () => {
		if (!panel.hidden) return close();
		const seq = ++version;
		button.setAttribute('aria-expanded', 'true');
		render(initial, false);
		panel.hidden = false;
		document.addEventListener('pointerdown', outside, true);
		document.addEventListener('focusin', outside, true);
		document.addEventListener('keydown', escape, true);
		try {
			const current = await readStorage();
			if (seq === version) {
				initial = current;
				render(current, false);
			}
		}
		catch (err) {
			if (seq === version) render(initial, true);
		}
	});
	return { heading, close };
}

// Keep the draft in the browser until the entire dialog is saved.
async function prepare(file) {
	const ext = file.name.split('.').pop().toLowerCase();
	if (!Object.prototype.hasOwnProperty.call(types, ext) || !file.size) throw new Error('format');
	if (file.size > 10 * MiB) throw new Error('size');
	const url = URL.createObjectURL(file);
	try {
		const image = new Image();
		image.src = url;
		await image.decode();
		const edge = Math.max(image.naturalWidth, image.naturalHeight);
		if (!edge) throw new Error('format');
		if (edge <= maxEdge && file.size <= MiB) return { file, ext };

		const ratio = Math.min(1, maxEdge / edge);
		const canvas = document.createElement('canvas');
		canvas.width = Math.max(1, Math.round(image.naturalWidth * ratio));
		canvas.height = Math.max(1, Math.round(image.naturalHeight * ratio));
		const ctx = canvas.getContext('2d');
		ctx.imageSmoothingEnabled = true;
		ctx.imageSmoothingQuality = 'high';
		ctx.drawImage(image, 0, 0, canvas.width, canvas.height);
		// Some browsers encode AVIF as PNG. Keep the original extension only
		// when the encoder actually produced that format.
		const output = await new Promise(resolve => canvas.toBlob(resolve, types[ext], .85));
		canvas.width = canvas.height = 0;
		if (output && output.type === types[ext] && output.size <= 10 * MiB &&
				(ratio < 1 || output.size < file.size)) return { file: output, ext };
		return { file, ext };
	}
	catch (err) {
		throw new Error('format');
	}
	finally {
		URL.revokeObjectURL(url);
	}
}

return baseclass.extend({
	info,
	prepare,
	accept: Object.keys(types).map(ext => '.' + ext).join(',')
});
