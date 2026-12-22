'use strict';
'require baseclass';
'require ui';

return baseclass.extend({
	__init__() {
		ui.menu.load().then(L.bind(this.render, this));
	},

	render(tree) {
		if (!document.documentElement.classList.contains('in-frame')) {
			this.renderDesktop(tree);
		}
		this.renderPageTabs(tree);
	},

	renderDesktop(tree) {
		this.renderModeMenu(tree);
		const brand = document.querySelector('#theme-sidebar .sidebar_brand');
		const home = document.querySelector('#topmenu > [data-menu="fwx_dashboard"]')
			? L.url('admin', 'fwx_dashboard') : L.url('admin');
		brand.href = home;
		this.renderTopNav(home);
		this.renderBreadcrumb(tree, home);
		this.setup_mobile_menu();
		this.setup_content_scrollbar();
		this.setupSidebar();
		this.renderSidebarModes();
	},

	renderPageTabs(tree) {
		let node = tree;
		let url = '';
		for (let i = 0; i < 3 && node && L.env.dispatchpath.length >= 3; i++) {
			node = node.children && node.children[L.env.dispatchpath[i]];
			url += (url ? '/' : '') + L.env.dispatchpath[i];
		}
		if (node && L.env.dispatchpath.length >= 3)
			this.renderTabMenu(node, url, 0);
	},

	setup_content_scrollbar() {
		const content = document.getElementById('maincontent');
		if (!content)
			return;
		let hide_timer;
		const show_scrollbar = () => {
			content.classList.add('scrollbar_active');
			clearTimeout(hide_timer);
			hide_timer = setTimeout(() => content.classList.remove('scrollbar_active'), 1000);
		};
		content.addEventListener('scroll', show_scrollbar, { passive: true });
		content.addEventListener('wheel', show_scrollbar, { passive: true });
	},

	setup_mobile_menu() {
		const toggle = document.querySelector('.mobile-menu-toggle');
		const sidebar = document.querySelector('.sidebar-nav');
		const media_query = window.matchMedia('(width < 768px)');
		const set_open = (open) => {
			sidebar.classList.toggle('mobile-open', open);
			toggle.setAttribute('aria-expanded', String(open));
		};
		toggle.addEventListener('click', () => set_open(!sidebar.classList.contains('mobile-open')));
		document.addEventListener('click', (event) => {
			if (!sidebar.contains(event.target) && !toggle.contains(event.target))
				set_open(false);
		});
		document.addEventListener('keydown', (event) => {
			if (event.key === 'Escape' && sidebar.classList.contains('mobile-open')) {
				set_open(false);
				toggle.focus();
			}
		});
		media_query.addEventListener('change', () => set_open(false));
	},

	renderTopNav(home) {
		const titleText = (
			(L && L.env && L.env.hostname) ||
			(document.querySelector('header a.brand') && document.querySelector('header a.brand').textContent || '').trim() ||
			'FanchmWrt'
		);
		const brandElement = E('a', { 'class': 'top-navbar-brand', 'href': home }, [
			E('span', { 'class': 'top-navbar-title' }, [titleText])
		]);
		const userMenu = E('div', { 'class': 'top-user-menu top-profile-menu' }, [
			E('button', {
				'class': 'top-user-button',
				'type': 'button',
				'aria-label': _('User menu')
			}, [
				E('span', { 'class': 'top-user-icon', 'aria-hidden': 'true' })
			]),
			E('ul', { 'class': 'top-user-dropdown top-profile-dropdown' }, [
				E('li', { 'class': 'system-item' }, [
					E('a', { 'href': L.url('admin', 'system', 'reboot') }, [_('Device Reboot')])
				]),
				E('li', { 'class': 'system-item' }, [
					E('a', { 'href': L.url('admin', 'system', 'flash') }, [_('System Upgrade')])
				]),
				E('li', { 'class': 'system-item' }, [
					E('a', { 'href': L.url('admin', 'system', 'admin') }, [_('Change Password')])
				]),
				E('li', { 'class': 'system-item theme-settings-item' }, [
					E('a', { 'href': '#' }, [
						/^zh/i.test(document.documentElement.lang) ? '主题设置' : _('Theme settings')
					])
				]),
				E('li', { 'class': 'logout-item' }, [
					E('a', { 'href': '#' }, [_('Logout')])
				])
			])
		]);

		const userBtn = userMenu.querySelector('.top-user-button');
		const setProfileOpen = open => {
			userMenu.classList.toggle('open', open);
			userBtn.setAttribute('aria-expanded', String(open));
		};
		setProfileOpen(false);
		userBtn.addEventListener('click', () => setProfileOpen(!userMenu.classList.contains('open')));

		userMenu.querySelector('.theme-settings-item a').addEventListener('click', async ev => {
			ev.preventDefault();
			setProfileOpen(false);
			try {
				const settings = await L.require('fanchmwrt.apps.settings.main');
				await settings.open();
			}
			catch (err) {
				ui.addNotification(null, E('p', {}, [err.message]), 'error');
			}
		});

		const logoutLink = userMenu.querySelector('.logout-item a');
		logoutLink.addEventListener('click', function(ev) {
			ev.preventDefault();
			ev.stopPropagation();
			setProfileOpen(false);
			window.dispatchEvent(new CustomEvent('logout', {
				detail: { source: 'top-profile-menu' }
			}));
			window.location.href = L.url('admin', 'logout');
		});

		document.addEventListener('click', ev => {
			if (!userBtn.contains(ev.target)) setProfileOpen(false);
		});
		document.addEventListener('keydown', ev => {
			if (ev.key === 'Escape' && userMenu.classList.contains('open')) {
				setProfileOpen(false);
				userBtn.focus();
			}
		});

		const topNavbarContent = E('div', { 'class': 'top-navbar-content' }, [
			E('button', {
				'class': 'mobile-menu-toggle', 'type': 'button',
				'aria-label': _('Menu'), 'aria-controls': 'theme-sidebar',
				'aria-expanded': 'false'
			}, ['☰']),
			brandElement,
			E('div', { 'class': 'top_navbar_context' }, [document.title]),
			E('div', { 'class': 'top-navbar-right' }, [userMenu])
		]);
		const topNavbar = E('div', { 'class': 'top-navbar' }, [topNavbarContent]);

		const existing_navbar = document.querySelector('.top-navbar');
		if (existing_navbar)
			existing_navbar.remove();
		document.body.insertBefore(topNavbar, document.body.firstChild);
	},
	

	renderBreadcrumb(tree, home) {
		if (!L.env.dispatchpath || L.env.dispatchpath.length === 0) {
			return;
		}

		const breadcrumbItems = [];
		let currentNode = tree;
		let currentPath = '';

		for (let i = 0; i < L.env.dispatchpath.length && currentNode; i++) {
			const pathSegment = L.env.dispatchpath[i];
			currentPath += (currentPath ? '/' : '') + pathSegment;
			
			if (currentNode.children && currentNode.children[pathSegment]) {
				currentNode = currentNode.children[pathSegment];
				
				if (i === 0 && pathSegment === 'admin') {
					const homeItem = E('li', { 'class': 'home-item' }, [
						E('a', { 'href': home, 'title': _('Home'), 'aria-label': _('Home') }, [
							E('span', { 'class': 'home-icon', 'aria-hidden': 'true' }, ['🏠'])
						])
					]);
					breadcrumbItems.push(homeItem);
				} else {
					const breadcrumbItem = E('li', {}, [
						E('span', {}, [_(currentNode.title)])
					]);
					
					breadcrumbItems.push(breadcrumbItem);
				}
			}
		}

		if (breadcrumbItems.length === 0) {
			return;
		}

		const breadcrumbContainer = E('div', { 'class': 'breadcrumb-container' }, [
			E('ol', { 'class': 'breadcrumb' }, breadcrumbItems)
		]);
		const navbar_context = document.querySelector('.top_navbar_context');
		if (navbar_context) {
			const navbar_breadcrumb = breadcrumbContainer.firstElementChild.cloneNode(true);
			navbar_breadcrumb.lastElementChild.setAttribute('aria-current', 'page');
			navbar_context.replaceChildren(navbar_breadcrumb);
		}

		const mainContent = document.querySelector('#maincontent') || document.querySelector('.main');
		if (mainContent) {
			const existingBreadcrumb = mainContent.querySelector('.breadcrumb-container');
			if (existingBreadcrumb) {
				existingBreadcrumb.remove();
			}
			
			mainContent.insertBefore(breadcrumbContainer, mainContent.firstChild);
		}
	},

	setupSidebar() {
		const root = document.documentElement;
		const menu = document.getElementById('topmenu');
		const sidebar = menu.parentElement;
		const zh = /^zh/i.test(root.lang);
		const desktop = matchMedia('(min-width: 768px)');
		const narrow = matchMedia('(max-width: 900px)');
		const items = Array.from(menu.children);
		const toggle = E('button', {
			'type': 'button', 'class': 'sidebar-size', 'aria-controls': 'topmenu'
		});
		sidebar.querySelector('.sidebar_brand').after(toggle);
		const storageKey = 'fanchmwrt-sidebar';
		const readPreference = () => {
			try {
				const value = window.localStorage.getItem(storageKey);
				if (value === 'compact' || value === 'expanded') return value;
			} catch (_) {}
		};
		let preference = readPreference() || root.dataset.sidebar;
		let preview, timer, clicked;
		const hide = () => {
			clearTimeout(timer);
			if (!preview) return;
			preview.classList.remove('rail-preview');
			if (preview.classList.contains('dropdown'))
				preview.firstElementChild.setAttribute('aria-expanded', 'false');
			preview = null;
			clicked = false;
		};
		const show = item => {
			hide();
			if (!this.compact || item.hidden) return;
			preview = item;
			const trigger = item.firstElementChild;
			const rect = trigger.getBoundingClientRect();
			item.classList.add('rail-preview');
			const panel = item.querySelector('.dropdown-menu');
			if (panel) {
				trigger.setAttribute('aria-expanded', 'true');
				panel.scrollTop = 0;
				panel.style.top = Math.max(8, Math.min(rect.top, innerHeight - panel.offsetHeight - 8)) + 'px';
			} else {
				item.style.setProperty('--label-y', (rect.top + rect.height / 2) + 'px');
			}
		};

		const apply = () => {
			hide();
			this.resetSidebarSearch?.();
			this.compact = desktop.matches && (preference ? preference === 'compact' : narrow.matches);
			root.dataset.sidebar = this.compact ? 'compact' : 'expanded';
			const title = this.compact
				? (zh ? '展开菜单' : _('Expand menu')) : (zh ? '精简菜单' : _('Collapse menu'));
			toggle.title = title;
			toggle.setAttribute('aria-label', title);
			toggle.setAttribute('aria-expanded', String(!this.compact));
			for (const item of items) {
				if (item.classList.contains('dropdown'))
					item.firstElementChild.setAttribute('aria-expanded', String(!this.compact && item.classList.contains('open')));
			}
			this.revealActive(menu);
		};
		toggle.addEventListener('click', () => {
			preference = this.compact ? 'expanded' : 'compact';
			try { window.localStorage.setItem(storageKey, preference); } catch (_) {}
			apply();
			// Some LuCI charts only reflow on a window resize.
			window.dispatchEvent(new Event('resize'));
		});
		// Back/forward navigation can restore a page with an older sidebar width.
		window.addEventListener('pageshow', event => {
			if (!event.persisted) return;
			preference = readPreference() || preference;
			const wasCompact = this.compact;
			apply();
			if (wasCompact !== this.compact) window.dispatchEvent(new Event('resize'));
		});
		desktop.addEventListener('change', apply);
		narrow.addEventListener('change', apply);

		for (const item of items) {
			const trigger = item.firstElementChild;
			item.addEventListener('pointerenter', ev => {
				if (!this.compact || ev.pointerType !== 'mouse') return;
				clearTimeout(timer);
				if (preview !== item) timer = setTimeout(() => show(item), 100);
			});
			item.addEventListener('pointerleave', ev => {
				if (!this.compact || ev.pointerType !== 'mouse') return;
				clearTimeout(timer);
				if (preview === item && !item.querySelector('.dropdown-menu:focus-within'))
					timer = setTimeout(hide, 180);
			});
			trigger.addEventListener('focus', () => {
				if (this.compact && trigger.matches(':focus-visible') && !item.classList.contains('dropdown'))
					show(item);
			});
			trigger.addEventListener('keydown', ev => {
				if (!this.compact || ev.key !== 'ArrowRight' || !item.classList.contains('dropdown')) return;
				ev.preventDefault();
				show(item);
				item.querySelector('.dropdown-menu a')?.focus();
			});
		}
		this.openCompactGroup = (item, ev) => {
			if (preview === item && clicked && ev.detail) return hide();
			show(item);
			clicked = true;
			if (!ev.detail) item.querySelector('.dropdown-menu a')?.focus();
		};
		this.closeSidebarPreview = hide;
		document.addEventListener('pointerdown', ev => {
			if (!preview?.contains(ev.target)) hide();
		});
		document.addEventListener('focusin', ev => {
			if (!preview?.contains(ev.target)) hide();
		});
		document.addEventListener('keydown', ev => {
			if (!preview || (ev.key !== 'Escape' && ev.key !== 'ArrowLeft')) return;
			if (preview.contains(document.activeElement)) {
				ev.preventDefault();
				preview.firstElementChild.focus();
			}
			hide();
		});
		menu.addEventListener('pointerover', ev => {
			const label = ev.target.closest('.sidebar-label');
			if (!label) return;
			if (desktop.matches && label.scrollWidth > label.clientWidth)
				label.title = label.textContent;
			else
				label.removeAttribute('title');
		});
		menu.addEventListener('scroll', hide, { passive: true });
		window.addEventListener('resize', hide);
		window.addEventListener('blur', hide);
		apply();
	},

	revealActive(menu) {
		const current = menu.querySelector(':scope > .active:not([hidden]), :scope > .current_group:not([hidden])');
		if (!current) return;
		const target = (!this.compact && current.classList.contains('open') &&
			current.querySelector('a[aria-current="page"]')) || current.firstElementChild;
		const rect = target.getBoundingClientRect();
		const box = menu.getBoundingClientRect();
		if (rect.bottom > box.bottom) menu.scrollTop += rect.bottom - box.bottom + 8;
		else if (rect.top < box.top) menu.scrollTop += rect.top - box.top - 8;
	},

	renderSidebarModes() {
		const menu = document.getElementById('topmenu');
		const hasBasic = !!menu.querySelector(':scope > .menu-item-basic');
		const hasAdvanced = !!menu.querySelector(':scope > .menu-item-advanced:not([data-menu="logout"])');
		const zh = /^zh/i.test(document.documentElement.lang);
		const labels = {
			basic: zh ? '普通模式' : _('Normal mode'),
			advanced: zh ? '高级模式' : _('Advanced mode')
		};
		const mode = E('button', { 'type': 'button', 'class': 'sidebar-mode', 'aria-controls': 'topmenu' });
		const controls = E('div', {
			'class': 'sidebar-modes', 'role': 'group', 'aria-label': zh ? '菜单模式' : _('Mode menu')
		});
		const offsets = { basic: 0, advanced: 0 };
		let current;
		const other = () => current === 'basic' ? 'advanced' : 'basic';
		const select = category => {
			if (category === current) return;
			this.closeSidebarPreview();
			this.resetSidebarSearch?.();
			if (current) offsets[current] = menu.scrollTop;
			current = category;
			mode.dataset.category = current;
			const action = zh ? '切换到' + labels[other()] : _('Switch to %s').format(labels[other()]);
			mode.title = labels[current] + (zh ? '，' : ', ') + action;
			mode.setAttribute('aria-label', mode.title);
			for (const button of controls.children)
				button.setAttribute('aria-pressed', String(button.dataset.category === current));
			for (const item of menu.children)
				item.hidden = !item.classList.contains('menu-item-' + current);
			menu.scrollTop = offsets[current];
			try { localStorage.setItem('luci-menu-category', current); } catch (_) {}
		};
		if (hasBasic && hasAdvanced) {
			mode.addEventListener('click', () => select(other()));
			// The compact rail uses the icon above, the expanded rail shows both choices.
			for (const category of ['basic', 'advanced']) {
				const button = E('button', {
					'type': 'button', 'data-category': category, 'aria-controls': 'topmenu'
				}, [labels[category]]);
				button.addEventListener('click', () => select(category));
				controls.appendChild(button);
			}
			menu.before(mode, controls);
		}
		let initial = 'basic';
		if (L.env.dispatchpath[1]) {
			initial = this.getMenuCategory(L.env.dispatchpath[1]);
		} else {
			try { if (localStorage.getItem('luci-menu-category') === 'advanced') initial = 'advanced'; }
			catch (_) {}
		}
		select(!hasBasic ? 'advanced' : !hasAdvanced ? 'basic' : initial);
		this.setupSidebarSearch(menu, zh);
		this.revealActive(menu);
	},

	setupSidebarSearch(menu, zh) {
		const label = zh ? '查找设置' : _('Find a setting');
		const input = E('input', {
			'type': 'search', 'placeholder': label, 'aria-label': label,
			'autocomplete': 'off', 'aria-controls': 'sidebar-results'
		});
		const results = E('div', { 'id': 'sidebar-results', 'aria-label': zh ? '搜索结果' : _('Search results') });
		const field = E('div', { 'class': 'sidebar-search-field' }, [input]);
		const panel = E('div', { 'id': 'sidebar-search-panel' }, [field, results]);
		const toggle = E('button', {
			'type': 'button', 'class': 'sidebar-search-toggle', 'title': label, 'aria-label': label,
			'aria-expanded': 'false', 'aria-controls': panel.id
		});
		const search = E('div', { 'class': 'sidebar-search', 'role': 'search' }, [toggle, panel]);
		menu.before(search);

		// Index the permitted navigation links once. Search never modifies open menu groups.
		const entries = [];
		for (const group of menu.children) {
			if (group.dataset.menu === 'logout') continue;
			for (const link of group.querySelectorAll('a:not(.menu)')) {
				const title = link.textContent.trim();
				const parents = [];
				for (let item = link.closest('li'); item !== group; ) {
					item = item.parentElement.closest('li');
					parents.unshift(item.firstElementChild.textContent.trim());
				}
				const context = parents.join(' › ');
				const words = [title, ...parents, link.pathname.split('/').pop()].join(' ').toLowerCase();
				entries.push({ group, link, title, context, words });
			}
		}
		function clear() {
			input.value = '';
			results.replaceChildren();
			search.classList.remove('has-query', 'is-open');
			toggle.setAttribute('aria-expanded', 'false');
		}
		this.resetSidebarSearch = clear;
		input.addEventListener('input', () => {
			const query = input.value.trim().toLowerCase();
			search.classList.toggle('has-query', !!query);
			results.replaceChildren();
			if (!query) return;
			const terms = query.split(/\s+/);
			for (const { group, link, title, context, words } of entries) {
				if (group.hidden || !terms.every(term => words.includes(term))) continue;
				const row = E('a', { 'href': link.href }, [E('span', {}, [title])]);
				if (context) row.append(E('small', {}, [context]));
				results.append(row);
			}
			if (!results.childElementCount)
				results.append(E('div', { 'role': 'status' }, [zh ? '没有匹配的设置' : _('No matching settings')]));
			results.scrollTop = 0;
		});
		search.addEventListener('keydown', ev => {
			if (ev.isComposing || ev.target === toggle) return;
			if (ev.key === 'Escape') {
				ev.preventDefault();
				clear();
				(this.compact ? toggle : input).focus();
			} else if (ev.key === 'Enter' && ev.target === input) {
				ev.preventDefault();
				results.querySelector('a')?.click();
			} else if (ev.key === 'ArrowDown' || ev.key === 'ArrowUp') {
				const next = ev.key === 'ArrowDown'
					? (ev.target === input ? results.querySelector('a') : ev.target.nextElementSibling)
					: (ev.target === input ? null : ev.target.previousElementSibling || input);
				if (next) { ev.preventDefault(); next.focus(); }
			}
		});
		toggle.addEventListener('click', () => {
			if (search.classList.contains('is-open')) return clear();
			this.closeSidebarPreview();
			panel.style.setProperty('--search-top', Math.max(8, Math.min(toggle.getBoundingClientRect().top - 10, innerHeight - 240)) + 'px');
			search.classList.add('is-open');
			toggle.setAttribute('aria-expanded', 'true');
			input.focus();
		});
		const dismiss = ev => {
			if (search.classList.contains('is-open') && !search.contains(ev.target)) clear();
		};
		document.addEventListener('pointerdown', dismiss);
		document.addEventListener('focusin', dismiss);
	},

	getMenuCategory(menuName) {
		return /^fwx/i.test(menuName) ? 'basic' : 'advanced';
	},

	renderTabMenu(tree, url, level) {
		level = level || 0;
		
		const container = document.querySelector('#tabmenu');
		const ul = E('ul', { 'class': 'tabs' });
		const children = ui.menu.getChildren(tree);
		let activeNode = null;

		children.forEach(child => {
			const isActive = (L.env.dispatchpath[3 + level] == child.name);
			const activeClass = isActive ? ' active' : '';
			const className = 'tabmenu-item-%s %s'.format(child.name, activeClass);

			ul.appendChild(E('li', { 'class': className }, [
				E('a', { 'href': L.url(url, child.name) }, [ _(child.title) ] )]));

			if (isActive)
				activeNode = child;
		});

		if (ul.children.length == 0)
			return E([]);

		container.appendChild(ul);
		container.style.display = '';

		if (activeNode)
			this.renderTabMenu(activeNode, url + '/' + activeNode.name, level + 1);

		return ul;
	},

	menuLabel(title) {
		return E('span', { 'class': 'sidebar-label' }, [title]);
	},

	renderMainMenu(tree, url, level) {
		level = level || 0;
		const ul = level === 0 ? document.querySelector('#topmenu') : E('ul', { 'class': 'dropdown-menu' });
		if (level > 1)
			return ul;
		ui.menu.getChildren(tree).forEach((child) => {
			if (!child.title || (!level && child.name === 'fanchmwrt_mobile')) return;
			const submenu = this.renderMainMenu(child, url + '/' + child.name, level + 1);
			const has_submenu = level === 0 && submenu.children.length > 0;
			if (!level && !has_submenu && child.action?.type === 'firstchild') return;
			const is_active = L.env.dispatchpath[level + 1] === child.name && L.env.dispatchpath[level] === tree.name;
			const classes = level === 0 ? ['menu-item-' + this.getMenuCategory(child.name)] : [];
			if (has_submenu) classes.push('dropdown');
			if (is_active) {
				classes.push(has_submenu ? 'current_group' : 'active');
				if (has_submenu) classes.push('open');
			}
			const title = _(child.title);
			// Only CSS maps route names to local SVGs. Unmapped routes use the default mask.
			const icon = level === 0 && /^[a-z0-9_-]+$/i.test(child.name) ? child.name.toLowerCase() : 'default';
			const link = E('a', {
				'class': (has_submenu ? 'menu ' : '') + (level === 0 ? 'menu-icon-' + icon : ''),
				'href': has_submenu ? '#' : L.url(url, child.name)
			}, [this.menuLabel(title)]);
			const li = E('li', { 'class': classes.join(' ') }, has_submenu ? [link, submenu] : [link]);
			if (!level) {
				li.dataset.menu = child.name;
				link.setAttribute('aria-label', title);
			} else {
				// Include third-level links in the compact rail flyout.
				const pages = ui.menu.getChildren(child).filter(page => page.title);
				if (pages.length > 1 || (pages.length === 1 && _(pages[0].title) !== title)) {
					const list = E('ul', { 'class': 'sidebar-subpages' });
					for (const page of pages) {
						const sub = E('a', { 'href': L.url(url, child.name, page.name) }, [this.menuLabel(_(page.title))]);
						if (is_active && page.name === L.env.dispatchpath[3]) sub.setAttribute('aria-current', 'page');
						list.appendChild(E('li', {}, [sub]));
					}
					li.appendChild(list);
				}
			}
			if (has_submenu) {
				submenu.id = 'sidebar-group-' + child.name;
				submenu.setAttribute('aria-label', title);
				link.setAttribute('aria-controls', submenu.id);
				link.setAttribute('aria-expanded', String(is_active));
				link.addEventListener('click', (event) => {
					event.preventDefault();
					if (this.compact) return this.openCompactGroup(li, event);
					const open = !li.classList.contains('open');
					ul.querySelectorAll(':scope > .dropdown.open:not([hidden])').forEach((item) => {
						item.classList.remove('open');
						item.querySelector('a.menu').setAttribute('aria-expanded', 'false');
					});
					li.classList.toggle('open', open);
					link.setAttribute('aria-expanded', String(open));
				});
			} else if (is_active) {
				link.setAttribute('aria-current', 'page');
			}
			ul.appendChild(li);
		});
		if (level === 0) ul.style.display = '';
		return ul;
	},

	renderModeMenu(tree) {
		const ul = document.querySelector('#modemenu');
		const menu = document.querySelector('#topmenu');
		ul.replaceChildren();
		menu.replaceChildren();
		ui.menu.getChildren(tree).forEach((child, index) => {
			const is_active = L.env.requestpath.length ? child.name === L.env.requestpath[0] : index === 0;
			ul.appendChild(E('li', { 'class': is_active ? 'active' : '' }, [
				E('a', { 'href': L.url(child.name) }, [_(child.title)])
			]));
			if (is_active) this.renderMainMenu(child, child.name);
		});
		ul.style.display = ul.children.length > 1 ? '' : 'none';
	}
});
