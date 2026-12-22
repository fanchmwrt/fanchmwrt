'use strict';
'require baseclass';
'require fanchmwrt.mobile.common.ui as ui';

const paths = {
	home:'M3 10 12 2l9 8v10a1 1 0 0 1-1 1h-5v-7H9v7H4a1 1 0 0 1-1-1Z',
	statistics:'M4 20V10h3v10zm7 0V4h3v16zm7 0v-7h3v7z',
	terminal:'M3 4h14v5M9 16H3V4m4 16h3m-1-4v4m4-9h8v10h-8zm4 7h.1',
	refresh:'M20 10a8 8 0 1 0-1.6 7M20 4v6h-6',
	close:'m6 6 12 12M6 18 18 6',
	network:'M8 3h8v6H8zm-6 13h7v5H2zm13 0h7v5h-7zM12 9v4m-7 3v-3h14v3',
	apps:'M3 3h7v7H3zM14 3h7v7h-7zM3 14h7v7H3zm11 0h7v7h-7z',
	search:'M17 10a7 7 0 1 1-14 0 7 7 0 0 1 14 0Zm-2 5 6 6',
	next:'m9 5 7 7-7 7', back:'m15 5-7 7 7 7',
	settings:'M3 7h4m4 0h10M3 17h10m4 0h4M7 5h4v4H7zm6 10h4v4h-4z',
	download:'M12 3v17m-7-7 7 7 7-7', upload:'M12 21V4m7 7-7-7-7 7',
	check:'m4 12 5 5L20 6', logout:'M10 4H4v16h6m-1-8h12m-5-5 5 5-5 5'
};

function icon(key) {
	if (!paths[key]) return ui.icon(key);
	const svg = ui.svg('svg',{viewBox:'0 0 24 24',class:'fm-icon','aria-hidden':true});
	svg.append(ui.svg('path',{d:paths[key]}));
	return svg;
}

function el(tag,cls,...children) {
	const node = document.createElement(tag);
	if (cls) node.className = 'fm-' + cls;
	node.append(...children.flat().filter(x => x != null));
	return node;
}

function button(cls,label,fn,...children) {
	const b = el('button',cls,...(children.length ? children : [label]));
	b.type = 'button';
	b.setAttribute('aria-label',label);
	b.addEventListener('click',fn);
	return b;
}

function search(label, onInput) {
	const input = el('input');
	input.type = 'search';
	input.autocomplete = 'off';
	input.placeholder = label;
	input.setAttribute('aria-label',label);
	input.oninput = () => onInput(input.value.trim().toLocaleLowerCase());
	return el('label','search',icon('search'),input);
}

function heading(text,tool) {
	return el('div','heading',el('strong','',text),tool);
}

function row(label,value) {
	return el('div','row',el('span','',label),el('b','',value || '—'));
}

function meter(pct) {
	const bar = el('div','bar',el('i'));
	bar.firstChild.style.width = Math.max(0,Math.min(100,pct || 0)) + '%';
	return bar;
}

function percent(pct) {
	return Number.isFinite(pct) ? Math.round(pct) + '%' : '—';
}

return baseclass.extend({ el, icon, button, search, heading, row, meter, percent,
	t:ui.t, svg:ui.svg, bytes:ui.bytes, duration:ui.duration });
