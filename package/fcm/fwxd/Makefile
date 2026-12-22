
include $(TOPDIR)/rules.mk

PKG_NAME:=fwxd
PKG_VERSION:=1.1.1
PKG_RELEASE:=1

PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)
include $(INCLUDE_DIR)/package.mk

TARGET_CFLAGS +=-Werror=implicit-function-declaration
define Package/fwxd
  SECTION:=Base system
  CATEGORY:=Base system
  DEPENDS:=+libubox +libubus  +libuci +libpthread +libjson-c +libblobmsg-json +libuci-lua +libfwx_common +libsqlite3 +libmosquitto +libcurl +libopenssl +rpcd +PACKAGE_rpcd:rpcd-mod-iwinfo +TARGET_x86:lm-sensors
  TITLE:=Fanchm fwx application
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	cp -rf ./src/* $(PKG_BUILD_DIR)
endef

define Build/Compile
	$(MAKE) -C $(PKG_BUILD_DIR)/ \
	CC="$(TARGET_CROSS)gcc" \
	CFLAGS="$(TARGET_CFLAGS)" \
	LIBS="$(TARGET_LDFLAGS) -lm -lpthread -lubox -luci -lubus -ljson-c -lblobmsg_json -lfwx_common -lsqlite3 -lcurl -lcrypto" \
	all
endef	


define Build/Compile/Default

endef

define Package/fwxd/description
  fwxd app
endef

define Package/fwxd/conffiles
/etc/fwxd/custom_feature.cfg
/etc/config/fwx
endef


define Package/fwxd/install
	$(INSTALL_DIR) $(1)/usr/bin $(1)/etc/init.d
	$(INSTALL_DIR) $(1)/etc/fwxd
	$(INSTALL_DIR) $(1)/etc/config
	$(INSTALL_DIR) $(1)/etc/uci-defaults
	$(INSTALL_DIR) $(1)/fwx_data
	$(INSTALL_DIR) $(1)/fwx_root
	$(INSTALL_DIR) $(1)/usr/share/rpcd/acl.d/
	$(INSTALL_DIR) $(1)/www/luci-static/resources/brand_icons
	$(INSTALL_DATA) ./files/brand_icons/*.png $(1)/www/luci-static/resources/brand_icons/
	$(INSTALL_DATA) ./files/feature.bin $(1)/etc/fwxd/feature.bin
	$(INSTALL_DATA) ./files/custom_feature.cfg $(1)/etc/fwxd/custom_feature.cfg
	$(INSTALL_BIN) ./files/uci-defaults/* $(1)/etc/uci-defaults/
	$(INSTALL_BIN) ./files/fwx.init $(1)/etc/init.d/fwx
	$(INSTALL_BIN) ./files/fwx_cli.sh $(1)/usr/bin
	$(INSTALL_BIN) ./files/fwx_app_init.sh $(1)/usr/bin/fwx_app_init
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/fwxd $(1)/usr/bin
	$(INSTALL_BIN) ./files/fwx-dump.sh $(1)/usr/bin/fwx-dump
	$(INSTALL_BIN) ./files/rule_manager.lua $(1)/usr/bin/rule_manager
	$(INSTALL_DATA) ./files/appfilter.config $(1)/etc/config/appfilter
	$(INSTALL_DATA) ./files/macfilter.config $(1)/etc/config/macfilter
	$(INSTALL_DATA) ./files/user_info.config $(1)/etc/config/user_info
	$(INSTALL_DATA) ./files/fwx.config $(1)/etc/config/fwx
	$(INSTALL_DATA) ./files/macfilter_whitelist.config $(1)/etc/config/macfilter_whitelist
	$(INSTALL_DATA) ./files/appfilter_whitelist.config $(1)/etc/config/appfilter_whitelist
	$(INSTALL_DATA) ./files/fwx_record.config $(1)/etc/config/fwx_record
	$(INSTALL_DATA) ./files/mac_blacklist.config $(1)/etc/config/mac_blacklist
	$(INSTALL_DATA) ./files/fwx.version $(1)/etc/fwx_version
	$(INSTALL_DATA) ./files/fwx_release $(1)/etc/fwx_release
	$(INSTALL_DATA) ./files/fwx_init_status $(1)/etc/fwx_init_status
	$(INSTALL_DATA) ./files/luci-app-fwx.json $(1)/usr/share/rpcd/acl.d/
endef


$(eval $(call BuildPackage,fwxd))
