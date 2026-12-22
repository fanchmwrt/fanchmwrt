'use strict';
'require baseclass';
'require fanchmwrt.mobile.shared.panel as panel';
'require fanchmwrt.mobile.statistics.fanchmwrt as fwx';

return baseclass.extend({
	mount(page,state,title) {
		return panel.mount(page,state,title,fwx.sections,true);
	}
});
